/*
 * Codelab mini-lab: QNX message passing from scratch - the CLIENT.
 *
 * Finds the server by name and sends it a number; MsgSend() blocks until the
 * server replies with the running total.
 *
 * Build:  qcc -Vgcc_ntox86_64 -o mp_client mp_client.c
 * Run:    ./mp_client 5
 */
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <sys/dispatch.h>
#include <sys/neutrino.h>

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

int main(int argc, char **argv)
{
    /* 1. Find the server by name: returns a connection id (coid) */
    int coid = name_open("codelab_counter", 0);
    if (coid == -1) {
        perror("name_open (is mp_server running?)");
        return 1;
    }

    /* 2. Send and wait: we stay blocked until the server calls MsgReply() */
    add_msg_t msg = { MSG_ADD, 0, argc > 1 ? atoi(argv[1]) : 1 };
    add_reply_t rep;
    if (MsgSend(coid, &msg, sizeof msg, &rep, sizeof rep) == -1) {
        perror("MsgSend");
        return 1;
    }
    printf("client: total is now %d (the server saw my uid as %d)\n", (int)rep.total,
           (int)rep.sender_uid);
    name_close(coid);
    return 0;
}
