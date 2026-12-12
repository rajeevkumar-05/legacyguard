#include "lg_link.h"

#include "lg_common.h"
#include "modbus.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <termios.h>
#include <unistd.h>

int lg_tty_raw(int fd)
{
    struct termios t;
    if (tcgetattr(fd, &t) != 0) {
        return -1;
    }
    /* Equivalent of cfmakeraw(), spelled out for portability. */
    t.c_iflag &= (tcflag_t) ~(IGNBRK | BRKINT | PARMRK | ISTRIP | INLCR | IGNCR | ICRNL | IXON);
    t.c_oflag &= (tcflag_t) ~OPOST;
    t.c_lflag &= (tcflag_t) ~(ECHO | ECHONL | ICANON | ISIG | IEXTEN);
    t.c_cflag &= (tcflag_t) ~(CSIZE | PARENB);
    t.c_cflag |= CS8;
    t.c_cc[VMIN] = 1;
    t.c_cc[VTIME] = 0;
    return tcsetattr(fd, TCSANOW, &t);
}

int lg_link_open(lg_link *l, const char *spec)
{
    memset(l, 0, sizeof *l);
    l->rd_fd = l->wr_fd = -1;
    snprintf(l->spec, sizeof l->spec, "%s", spec);

    if (strncmp(spec, "pty:", 4) == 0) {
        int fd = open(spec + 4, O_RDWR | O_NOCTTY);
        if (fd < 0) {
            return -errno;
        }
        (void)lg_tty_raw(fd);
        l->rd_fd = l->wr_fd = fd;
        return 0;
    }
    if (strncmp(spec, "fifo:", 5) == 0) {
        char rx[300], tx[300];
        snprintf(rx, sizeof rx, "%s.rx", spec + 5);
        snprintf(tx, sizeof tx, "%s.tx", spec + 5);
        /* O_RDWR so open() never blocks waiting for the other end. */
        l->wr_fd = open(rx, O_RDWR);
        if (l->wr_fd < 0) {
            return -errno;
        }
        l->rd_fd = open(tx, O_RDWR);
        if (l->rd_fd < 0) {
            int e = errno;
            close(l->wr_fd);
            l->wr_fd = -1;
            return -e;
        }
        return 0;
    }
    return -EINVAL;
}

void lg_link_close(lg_link *l)
{
    if (l->rd_fd >= 0) {
        close(l->rd_fd);
    }
    if (l->wr_fd >= 0 && l->wr_fd != l->rd_fd) {
        close(l->wr_fd);
    }
    l->rd_fd = l->wr_fd = -1;
}

static void drain(lg_link *l)
{
    uint8_t junk[64];
    struct pollfd p = { l->rd_fd, POLLIN, 0 };
    while (poll(&p, 1, 0) > 0 && (p.revents & POLLIN)) {
        if (read(l->rd_fd, junk, sizeof junk) <= 0) {
            break;
        }
    }
}

static int write_all(int fd, const uint8_t *b, size_t n)
{
    while (n > 0) {
        ssize_t w = write(fd, b, n);
        if (w < 0) {
            if (errno == EINTR) {
                continue;
            }
            return -1;
        }
        b += w;
        n -= (size_t)w;
    }
    return 0;
}

/* Send a request and read one complete response frame. */
static int transact(lg_link *l, const uint8_t *req, size_t reqlen,
                    uint8_t *resp, unsigned timeout_ms)
{
    drain(l);
    if (write_all(l->wr_fd, req, reqlen) != 0) {
        return -1;
    }
    size_t got = 0, need = 5; /* the shortest frame is an exception reply */
    uint64_t deadline = lg_now_ms() + timeout_ms;
    while (got < need) {
        int64_t left = (int64_t)(deadline - lg_now_ms());
        if (left <= 0) {
            return -1;
        }
        struct pollfd p = { l->rd_fd, POLLIN, 0 };
        int pr = poll(&p, 1, (int)left);
        if (pr < 0 && errno == EINTR) {
            continue;
        }
        if (pr <= 0) {
            return -1;
        }
        ssize_t r = read(l->rd_fd, resp + got, MB_MAX_FRAME - got);
        if (r <= 0) {
            return -1;
        }
        got += (size_t)r;
        if (got >= 3) {
            if (resp[1] & 0x80) {
                need = 5;
            } else if (resp[1] == MB_FC_READ_HOLDING) {
                need = 3u + resp[2] + 2u;
            } else {
                need = 8;
            }
            if (need > MB_MAX_FRAME) {
                return -1;
            }
        }
    }
    if (!mb_crc_ok(resp, need) || (resp[1] & 0x80)) {
        return -1;
    }
    return (int)need;
}

int lg_mb_read(lg_link *l, uint8_t slave, uint16_t start, uint16_t count,
               uint16_t *out, unsigned timeout_ms)
{
    uint8_t req[8], resp[MB_MAX_FRAME];
    size_t n = mb_build_read(req, slave, start, count);
    int r = transact(l, req, n, resp, timeout_ms);
    if (r < 0 || resp[1] != MB_FC_READ_HOLDING || resp[2] != count * 2) {
        return -1;
    }
    for (uint16_t i = 0; i < count; i++) {
        out[i] = (uint16_t)((resp[3 + 2 * i] << 8) | resp[4 + 2 * i]);
    }
    return 0;
}

int lg_mb_write(lg_link *l, uint8_t slave, uint16_t reg, uint16_t value, unsigned timeout_ms)
{
    uint8_t req[8], resp[MB_MAX_FRAME];
    size_t n = mb_build_write(req, slave, reg, value);
    int r = transact(l, req, n, resp, timeout_ms);
    if (r != 8 || memcmp(req, resp, 8) != 0) {
        return -1;
    }
    return 0;
}
