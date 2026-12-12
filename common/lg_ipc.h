/*
 * Request/reply IPC between the agent and the guard.
 *
 * On QNX this is native synchronous message passing:
 *   server: name_attach() + MsgReceive() + MsgReply()
 *   client: name_open()   + MsgSend()
 * so a request from the agent is delivered straight to the guard's thread,
 * which inherits the sender's priority while it handles it.
 *
 * On Linux (development/test builds only) the same API is emulated with a
 * SOCK_SEQPACKET Unix-domain socket.
 */
#ifndef LG_IPC_H
#define LG_IPC_H

#include <stddef.h>

typedef struct lg_ipc_server lg_ipc_server;

/* Server side. */
lg_ipc_server *lg_ipc_server_create(const char *name);
/*
 * Block until a request arrives. Copies at most cap bytes into buf.
 * *client_uid is set to the sender's effective uid as reported by the OS
 * (QNX: ConnectClientInfo(); Linux shim: SO_PEERCRED), or -1 if unknown.
 * Returns a handle >0 to pass to lg_ipc_reply(), or -1 on error.
 * Returns 0 for "nothing to do" (e.g. a QNX connect/disconnect pulse).
 */
long long lg_ipc_receive(lg_ipc_server *s, void *buf, size_t cap, size_t *len,
                         int *client_uid);
int  lg_ipc_reply(lg_ipc_server *s, long long handle, const void *buf, size_t len);

/* Client side: one synchronous call. Returns 0 on success. */
int  lg_ipc_call(const char *name, const void *req, size_t reqlen,
                 void *rep, size_t replen);

#endif /* LG_IPC_H */
