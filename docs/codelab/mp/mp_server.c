/*
 * Codelab mini-lab: QNX message passing from scratch - the SERVER.
 *
 * Registers the name "codelab_counter", then answers each message with a
 * running total. It also asks the kernel who sent each message.
 *
 * Build:  qcc -Vgcc_ntox86_64 -o mp_server mp_server.c
 * Run:    ./mp_server &        (then run mp_client)
 */
#include <errno.h>
#include <stdio.h>
#include <stdint.h>
#include <sys/dispatch.h>
#include <sys/iomsg.h>
#include <sys/neutrino.h>

/* Our message. The first 16 bits are a type, kept outside QNX's system range
 * (_IO_BASE.._IO_MAX) so we can tell our messages from system messages. */
#define MSG_ADD 0x4100
typedef struct {
    uint16_t type;
    uint16_t pad;
    int32_t  amount;
} add_msg_t;

typedef struct {
    int32_t total;
    int32_t sender_uid;
} add_reply_t;

int main(void)
{
    /* 1. Register a name: it appears as /dev/name/local/codelab_counter */
    name_attach_t *att = name_attach(NULL, "codelab_counter", 0);
    if (att == NULL) {
        perror("name_attach");
        return 1;
    }
    printf("server: listening as 'codelab_counter' (channel %d)\n", att->chid);
    fflush(stdout);

    int32_t total = 0;
    for (;;) {
        union {
            struct _pulse pulse;
            uint16_t type;
            add_msg_t add;
        } msg;
        struct _msg_info info;

        /* 2. Wait for a message. rcvid identifies the blocked sender. */
        int rcvid = MsgReceive(att->chid, &msg, sizeof msg, &info);
        if (rcvid == -1) {
            perror("MsgReceive");
            continue;
        }
        if (rcvid == 0) { /* a pulse: e.g. a client disconnected */
            if (msg.pulse.code == _PULSE_CODE_DISCONNECT) {
                ConnectDetach(msg.pulse.scoid);
            }
            continue;
        }
        if (msg.type == _IO_CONNECT) { /* name_open() sends this first */
            MsgReply(rcvid, EOK, NULL, 0);
            continue;
        }
        if (msg.type != MSG_ADD) { /* anything else: not supported */
            MsgError(rcvid, ENOSYS);
            continue;
        }

        /* 3. Ask the KERNEL who sent it (the client cannot lie about this). */
        struct _client_info ci;
        int uid = -1;
        if (ConnectClientInfo(info.scoid, &ci, 0) != -1) {
            uid = (int)ci.cred.euid;
        }

        /* 4. Do the work and reply: this unblocks the client. */
        total += msg.add.amount;
        add_reply_t rep = { total, uid };
        printf("server: +%d from pid %d (uid %d) -> total %d\n", (int)msg.add.amount,
               (int)info.pid, uid, (int)total);
        fflush(stdout);
        MsgReply(rcvid, EOK, &rep, sizeof rep);
    }
}
