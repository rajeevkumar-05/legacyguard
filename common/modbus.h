/*
 * Minimal Modbus RTU framing: just what a legacy freezer controller needs.
 *   FC 0x03  Read Holding Registers
 *   FC 0x06  Write Single Register
 * Modbus has no authentication: any party that can reach the link can
 * read and write registers. That is exactly the weakness LegacyGuard covers.
 */
#ifndef LG_MODBUS_H
#define LG_MODBUS_H

#include <stddef.h>
#include <stdint.h>

#define MB_FC_READ_HOLDING   0x03
#define MB_FC_WRITE_SINGLE   0x06
#define MB_EX_ILLEGAL_FUNC   0x01
#define MB_EX_ILLEGAL_ADDR   0x02
#define MB_EX_ILLEGAL_VALUE  0x03

#define MB_MAX_FRAME 256

uint16_t mb_crc16(const uint8_t *buf, size_t len);

/* Append CRC to frame of length len; returns new length. */
size_t mb_append_crc(uint8_t *frame, size_t len);

/* 1 if the trailing CRC of frame[0..len) is valid. */
int mb_crc_ok(const uint8_t *frame, size_t len);

/* Request builders (master side). Return frame length (always 8). */
size_t mb_build_read(uint8_t *out, uint8_t slave, uint16_t start, uint16_t count);
size_t mb_build_write(uint8_t *out, uint8_t slave, uint16_t reg, uint16_t value);

/*
 * Slave side: given a complete 8-byte request, produce the response.
 * regs/nregs is the register file; writable[i] says whether reg i may be
 * written. on_write (may be NULL) is called after a successful write.
 * Returns response length, or 0 if the frame is not for us / bad CRC.
 */
typedef void (*mb_write_cb)(uint16_t reg, uint16_t value, void *ctx);
size_t mb_slave_handle(const uint8_t *req, size_t len, uint8_t slave,
                       uint16_t *regs, size_t nregs, const uint8_t *writable,
                       mb_write_cb on_write, void *ctx, uint8_t *resp);

#endif /* LG_MODBUS_H */
