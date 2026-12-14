/* Unit tests for the Modbus RTU framing used on the device link. */
#include "../common/modbus.h"
#include "../common/lg_link.h"

#include <stdio.h>
#include <string.h>

static int fails = 0;
#define CHECK(cond, msg) do { if (!(cond)) { printf("FAIL: %s\n", msg); fails++; } \
                              else { printf("ok:   %s\n", msg); } } while (0)

int main(void)
{
    /* Well-known reference frame: read 2 holding registers from 0x006B on slave 0x11
       is "11 03 00 6B 00 03 76 87" for 3 registers. */
    uint8_t ref[] = { 0x11, 0x03, 0x00, 0x6B, 0x00, 0x03 };
    uint16_t crc = mb_crc16(ref, sizeof ref);
    CHECK((crc & 0xFF) == 0x76 && (crc >> 8) == 0x87, "CRC16 matches the Modbus reference frame");

    uint16_t regs[4] = { (uint16_t)(int16_t)-300, 1, (uint16_t)(int16_t)-301, 0 };
    const uint8_t wr[4] = { 1, 1, 0, 0 };
    uint8_t req[8], resp[256];

    size_t n = mb_build_read(req, 1, 0, 4);
    CHECK(n == 8 && mb_crc_ok(req, n), "read request is 8 bytes with a valid CRC");
    size_t r = mb_slave_handle(req, n, 1, regs, 4, wr, NULL, NULL, resp);
    CHECK(r == 3 + 8 + 2 && resp[2] == 8 && mb_crc_ok(resp, r), "read response carries 4 registers");
    CHECK((int16_t)((resp[3] << 8) | resp[4]) == -300, "setpoint -30.0 C round-trips as signed");

    n = mb_build_write(req, 1, 0, (uint16_t)(int16_t)1100);
    r = mb_slave_handle(req, n, 1, regs, 4, wr, NULL, NULL, resp);
    CHECK(r == 8 && memcmp(req, resp, 8) == 0 && (int16_t)regs[0] == 1100,
          "legacy device accepts 110.0 C with no authentication (the weakness)");

    n = mb_build_write(req, 1, 2, 5);
    r = mb_slave_handle(req, n, 1, regs, 4, wr, NULL, NULL, resp);
    CHECK(r == 5 && resp[1] == (0x06 | 0x80), "writing the read-only temperature gives an exception");

    req[3] ^= 0xFF;
    CHECK(mb_slave_handle(req, n, 1, regs, 4, wr, NULL, NULL, resp) == 0,
          "a frame with a bad CRC is ignored");

    n = mb_build_read(req, 7, 0, 1);
    CHECK(mb_slave_handle(req, n, 1, regs, 4, wr, NULL, NULL, resp) == 0,
          "a frame for another slave id is ignored");

    /* real serial ports: "serial:<path>[:<baud>[:<format>]]" */
    char path[64], fmt[4];
    long baud = 0;
    CHECK(lg_link_parse_serial("serial:/dev/ser1", path, sizeof path, &baud, fmt) == 0 &&
              strcmp(path, "/dev/ser1") == 0 && baud == 19200 && strcmp(fmt, "8E1") == 0,
          "serial:/dev/ser1 uses the Modbus defaults 19200 baud, 8E1");
    CHECK(lg_link_parse_serial("serial:/dev/ser2:9600:8N1", path, sizeof path, &baud, fmt) == 0 &&
              strcmp(path, "/dev/ser2") == 0 && baud == 9600 && strcmp(fmt, "8N1") == 0,
          "serial:/dev/ser2:9600:8N1 is parsed");
    CHECK(lg_link_parse_serial("serial:/dev/ser1:9601", path, sizeof path, &baud, fmt) != 0,
          "an unsupported baud rate is an error");
    CHECK(lg_link_parse_serial("serial:/dev/ser1:9600:8X1", path, sizeof path, &baud, fmt) != 0,
          "an unknown parity is an error");
    CHECK(lg_link_parse_serial("serial:dev/ser1", path, sizeof path, &baud, fmt) != 0,
          "a relative port path is an error");

    printf("\n%s (%d failure%s)\n", fails ? "FAILED" : "ALL PASSED", fails, fails == 1 ? "" : "s");
    return fails ? 1 : 0;
}
