#include "modbus.h"

uint16_t mb_crc16(const uint8_t *buf, size_t len)
{
    uint16_t crc = 0xFFFF;
    for (size_t i = 0; i < len; i++) {
        crc ^= buf[i];
        for (int b = 0; b < 8; b++) {
            crc = (crc & 1u) ? (uint16_t)((crc >> 1) ^ 0xA001u) : (uint16_t)(crc >> 1);
        }
    }
    return crc;
}

size_t mb_append_crc(uint8_t *frame, size_t len)
{
    uint16_t crc = mb_crc16(frame, len);
    frame[len] = (uint8_t)(crc & 0xFF);       /* Modbus RTU: CRC low byte first */
    frame[len + 1] = (uint8_t)(crc >> 8);
    return len + 2;
}

int mb_crc_ok(const uint8_t *frame, size_t len)
{
    if (len < 4) {
        return 0;
    }
    uint16_t crc = mb_crc16(frame, len - 2);
    return frame[len - 2] == (uint8_t)(crc & 0xFF) && frame[len - 1] == (uint8_t)(crc >> 8);
}

static size_t build4(uint8_t *out, uint8_t slave, uint8_t fc, uint16_t a, uint16_t b)
{
    out[0] = slave;
    out[1] = fc;
    out[2] = (uint8_t)(a >> 8);
    out[3] = (uint8_t)(a & 0xFF);
    out[4] = (uint8_t)(b >> 8);
    out[5] = (uint8_t)(b & 0xFF);
    return mb_append_crc(out, 6);
}

size_t mb_build_read(uint8_t *out, uint8_t slave, uint16_t start, uint16_t count)
{
    return build4(out, slave, MB_FC_READ_HOLDING, start, count);
}

size_t mb_build_write(uint8_t *out, uint8_t slave, uint16_t reg, uint16_t value)
{
    return build4(out, slave, MB_FC_WRITE_SINGLE, reg, value);
}

static size_t exception(uint8_t *resp, uint8_t slave, uint8_t fc, uint8_t code)
{
    resp[0] = slave;
    resp[1] = (uint8_t)(fc | 0x80);
    resp[2] = code;
    return mb_append_crc(resp, 3);
}

size_t mb_slave_handle(const uint8_t *req, size_t len, uint8_t slave,
                       uint16_t *regs, size_t nregs, const uint8_t *writable,
                       mb_write_cb on_write, void *ctx, uint8_t *resp)
{
    if (len != 8 || !mb_crc_ok(req, len) || req[0] != slave) {
        return 0;
    }
    uint8_t fc = req[1];
    uint16_t a = (uint16_t)((req[2] << 8) | req[3]);
    uint16_t b = (uint16_t)((req[4] << 8) | req[5]);

    if (fc == MB_FC_READ_HOLDING) {
        if (b == 0 || b > 100 || (size_t)a + b > nregs) {
            return exception(resp, slave, fc, MB_EX_ILLEGAL_ADDR);
        }
        resp[0] = slave;
        resp[1] = fc;
        resp[2] = (uint8_t)(b * 2);
        for (uint16_t i = 0; i < b; i++) {
            resp[3 + 2 * i] = (uint8_t)(regs[a + i] >> 8);
            resp[4 + 2 * i] = (uint8_t)(regs[a + i] & 0xFF);
        }
        return mb_append_crc(resp, 3u + 2u * b);
    }
    if (fc == MB_FC_WRITE_SINGLE) {
        if (a >= nregs || !writable[a]) {
            return exception(resp, slave, fc, MB_EX_ILLEGAL_ADDR);
        }
        regs[a] = b;
        if (on_write != NULL) {
            on_write(a, b, ctx);
        }
        for (int i = 0; i < 8; i++) { /* normal response echoes the request */
            resp[i] = req[i];
        }
        return 8;
    }
    return exception(resp, slave, fc, MB_EX_ILLEGAL_FUNC);
}
