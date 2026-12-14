/*
 * The "serial cable" between the guard and the legacy device.
 *
 *   pty:<path>      a pseudo-terminal slave (behaves like a serial port)
 *   fifo:<prefix>   two named pipes, <prefix>.rx (to device) / <prefix>.tx (from device)
 *   serial:<path>[:<baud>[:<format>]]
 *                   a real serial port, e.g. serial:/dev/ser1:9600:8N1 (a USB or RS-485
 *                   adapter wired to the old device). Defaults 19200 and 8E1, the defaults
 *                   of the Modbus serial-line specification. <format> is data bits (7/8),
 *                   parity (N/E/O) and stop bits (1/2).
 *
 * Access control is plain file permissions: the device node is mode 0600 and
 * owned by the guard's uid, so no other unprivileged process can open it.
 */
#ifndef LG_LINK_H
#define LG_LINK_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
    int rd_fd;
    int wr_fd;
    char spec[256];
} lg_link;

/* Open the master side. Returns 0, or -errno on failure. */
int  lg_link_open(lg_link *l, const char *spec);
void lg_link_close(lg_link *l);

/* Modbus master operations. Return 0 on success, -1 on timeout/CRC/exception. */
int lg_mb_read(lg_link *l, uint8_t slave, uint16_t start, uint16_t count,
               uint16_t *out, unsigned timeout_ms);
int lg_mb_write(lg_link *l, uint8_t slave, uint16_t reg, uint16_t value,
                unsigned timeout_ms);

/* Parse "serial:<path>[:<baud>[:<format>]]". Returns 0, or -EINVAL for anything else
 * (unsupported baud rate, bad format). fmt receives e.g. "8E1". */
int lg_link_parse_serial(const char *spec, char *path, size_t path_n, long *baud, char fmt[4]);

/* Put a tty fd into raw 8N1 mode. */
int lg_tty_raw(int fd);

#endif /* LG_LINK_H */
