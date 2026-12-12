#define _GNU_SOURCE
#include "lg_ipc.h"

#include "lg_common.h"

#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#ifdef __QNX__
/* ------------------------------------------------------------------------
 * QNX native message passing
 * ---------------------------------------------------------------------- */
#include <pthread.h>
#include <sys/dispatch.h>
#include <sys/iomsg.h>
#include <sys/neutrino.h>

struct lg_ipc_server {
    name_attach_t *att;
};

lg_ipc_server *lg_ipc_server_create(const char *name)
{
    lg_ipc_server *s = calloc(1, sizeof *s);
    if (s == NULL) {
        return NULL;
    }
    /* Registers /dev/name/local/<name>; clients find us with name_open(). */
    s->att = name_attach(NULL, name, 0);
    if (s->att == NULL) {
        free(s);
        return NULL;
    }
    return s;
}

long long lg_ipc_receive(lg_ipc_server *s, void *buf, size_t cap, size_t *len,
                         int *client_uid)
{
    *client_uid = -1;
    union {
        struct _pulse pulse;
        uint16_t type;
        uint8_t raw[1024];
    } msg;
    struct _msg_info info;

    long long rcvid = MsgReceive(s->att->chid, &msg, sizeof msg, &info);
    if (rcvid == -1) {
        return -1;
    }
    if (rcvid == 0) { /* a pulse */
        if (msg.pulse.code == _PULSE_CODE_DISCONNECT) {
            ConnectDetach(msg.pulse.scoid);
        }
        return 0;
    }
    if (msg.type == _IO_CONNECT) { /* sent by name_open() */
        MsgReply(rcvid, EOK, NULL, 0);
        return 0;
    }
    if (msg.type > _IO_BASE && msg.type <= _IO_MAX) { /* other system msgs */
        MsgError(rcvid, ENOSYS);
        return 0;
    }
    size_t n = info.msglen < 0 ? 0 : (size_t)info.msglen;
    if (n > sizeof msg) {
        n = sizeof msg;
    }
    if (n > cap) {
        n = cap;
    }
    memcpy(buf, &msg, n);
    *len = n;
    /* Who sent this? Ask the kernel, never the message: the uid comes from the
     * sender's process credentials, so a client cannot claim to be someone else. */
    struct _client_info ci;
    if (ConnectClientInfo(info.scoid, &ci, 0) != -1) {
        *client_uid = (int)ci.cred.euid;
    }
    return rcvid;
}

int lg_ipc_reply(lg_ipc_server *s, long long handle, const void *buf, size_t len)
{
    (void)s;
    return MsgReply(handle, EOK, buf, len) == -1 ? -1 : 0;
}

int lg_ipc_call(const char *name, const void *req, size_t reqlen, void *rep, size_t replen)
{
    static int coid = -1;
    static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
    int rc = -1;

    pthread_mutex_lock(&mu);
    for (int attempt = 0; attempt < 2 && rc != 0; attempt++) {
        if (coid == -1) {
            coid = name_open(name, 0);
            if (coid == -1) {
                break;
            }
        }
        if (MsgSend(coid, req, reqlen, rep, replen) != -1) {
            rc = 0;
        } else {
            name_close(coid); /* guard restarted? reconnect once */
            coid = -1;
        }
    }
    pthread_mutex_unlock(&mu);
    return rc;
}

#else
/* ------------------------------------------------------------------------
 * Linux test shim: SOCK_SEQPACKET Unix-domain socket, one call per connection
 * ---------------------------------------------------------------------- */
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>

struct lg_ipc_server {
    int listen_fd;
};

static void sock_path(char *out, size_t n, const char *name)
{
    snprintf(out, n, "%s/%s.sock", LG_RUN_DIR, name);
}

lg_ipc_server *lg_ipc_server_create(const char *name)
{
    struct sockaddr_un a;
    memset(&a, 0, sizeof a);
    a.sun_family = AF_UNIX;
    sock_path(a.sun_path, sizeof a.sun_path, name);
    unlink(a.sun_path);

    int fd = socket(AF_UNIX, SOCK_SEQPACKET, 0);
    if (fd < 0) {
        return NULL;
    }
    if (bind(fd, (struct sockaddr *)&a, sizeof a) != 0 || listen(fd, 16) != 0) {
        close(fd);
        return NULL;
    }
    chmod(a.sun_path, 0666); /* like /dev/name/local: any local process may ask */
    lg_ipc_server *s = calloc(1, sizeof *s);
    if (s == NULL) {
        close(fd);
        return NULL;
    }
    s->listen_fd = fd;
    return s;
}

long long lg_ipc_receive(lg_ipc_server *s, void *buf, size_t cap, size_t *len,
                         int *client_uid)
{
    *client_uid = -1;
    int c = accept(s->listen_fd, NULL, NULL);
    if (c < 0) {
        return errno == EINTR ? 0 : -1;
    }
    struct ucred cr;
    socklen_t crl = sizeof cr;
    if (getsockopt(c, SOL_SOCKET, SO_PEERCRED, &cr, &crl) == 0) {
        *client_uid = (int)cr.uid;
    }
    ssize_t n = recv(c, buf, cap, 0);
    if (n <= 0) {
        close(c);
        return 0;
    }
    *len = (size_t)n;
    return c;
}

int lg_ipc_reply(lg_ipc_server *s, long long handle, const void *buf, size_t len)
{
    (void)s;
    int fd = (int)handle;
    ssize_t n = send(fd, buf, len, MSG_NOSIGNAL);
    close(fd);
    return n == (ssize_t)len ? 0 : -1;
}

int lg_ipc_call(const char *name, const void *req, size_t reqlen, void *rep, size_t replen)
{
    struct sockaddr_un a;
    memset(&a, 0, sizeof a);
    a.sun_family = AF_UNIX;
    sock_path(a.sun_path, sizeof a.sun_path, name);
    int fd = socket(AF_UNIX, SOCK_SEQPACKET, 0);
    if (fd < 0) {
        return -1;
    }
    int rc = -1;
    if (connect(fd, (struct sockaddr *)&a, sizeof a) == 0 &&
        send(fd, req, reqlen, MSG_NOSIGNAL) == (ssize_t)reqlen &&
        recv(fd, rep, replen, 0) == (ssize_t)replen) {
        rc = 0;
    }
    close(fd);
    return rc;
}
#endif
