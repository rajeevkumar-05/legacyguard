/*
 * lg_legacy - a SIMULATED legacy controller (the device we protect).
 *
 *   --kind freezer   plasma freezer: on/off compressor thermostat (default)
 *   --kind platelet  platelet incubator/agitator: temperature held near 22 C,
 *                    agitator motor that must keep running
 *   --kind pump      pump controller: the measured value (pressure, flow...)
 *                    follows the setpoint while the pump runs, and falls when it
 *                    stops (a fictional example of a non-temperature device)
 *   --unit U         unit shown in the simulator's own log (default C, bar for pump)
 *   --reg-base N     put its four registers at N..N+3 (default 0), so a device
 *                    profile's register map is really exercised
 *
 * It behaves like typical old equipment, on purpose:
 *   - a serial Modbus RTU interface with NO authentication: whoever can reach
 *     the link can write any value, including a 110 C setpoint;
 *   - its own simple on/off thermostat, which keeps cooling even if the
 *     guard is gone (the guard never sits in the cooling loop);
 *   - a forgotten vendor "maintenance port" (HTTP) that also has no
 *     authentication, used in the demo to show the guard catching a bypass.
 *
 * A time-accelerated thermal model makes the demo visible within seconds.
 * The cabinet's "true" state is written to /tmp/lg/plant.json so the
 * dashboard can show physical reality independently of the guard.
 */
#define _GNU_SOURCE
#include "../common/lg_common.h"
#include "../common/lg_link.h"
#include "../common/modbus.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#define WHO "legacy"

#define AMBIENT_C      22.0
#define EVAPORATOR_C  -45.0
#define K_COOL         0.08   /* 1/s, compressor running  */
#define K_WARM         0.015  /* 1/s, compressor stopped  */
#define HYSTERESIS_C   1.0

#define SIM_REGS 16
static uint16_t g_regs[SIM_REGS];
static uint8_t g_writable[SIM_REGS];
static int R_SP, R_EN, R_T, R_RUN;   /* register addresses: base + 0..3 */
static int g_platelet;               /* 0 = freezer, 1 = platelet incubator/agitator */
static int g_pump;                   /* 1 = water booster pump (value in bar)          */
static const char *g_unit = "C";
#define K_PUMP 0.3                   /* 1/s, pressure toward setpoint (pump running)   */
#define K_DRAIN 0.2                  /* 1/s, pressure toward static head (pump off)    */
#define STATIC_HEAD_BAR 0.5
#define K_CTRL 0.05                  /* 1/s, incubator heating/cooling toward setpoint */
static double g_temp;
static double g_speed = 1.0;
static uint32_t g_writes;

static void on_write(uint16_t reg, uint16_t value, void *ctx)
{
    const char *via = ctx;
    char v[16];
    g_writes++;
    if (reg == R_SP) {
        lg_fmt_c10(v, sizeof v, (int16_t)value);
        lg_log(WHO, "setpoint register written = %s %s via %s (no authentication, accepted)", v, g_unit,
               via);
    } else {
        lg_log(WHO, "register %u written = %u via %s (no authentication, accepted)", reg, value, via);
    }
}

static void step_model(double dt)
{
    double sp = (int16_t)g_regs[R_SP] / 10.0;
    int enabled = g_regs[R_EN] != 0;
    int running = g_regs[R_RUN] != 0;

    if (g_pump) {
        /* booster pump: its own controller drives line pressure toward the
         * setpoint while the pump runs; stopped, pressure falls to the static head */
        dt *= g_speed;
        double k = (enabled ? K_PUMP : K_DRAIN) * dt;
        double target = enabled ? sp : STATIC_HEAD_BAR;
        g_temp += (target - g_temp) * (k > 1.0 ? 1.0 : k);
        g_regs[R_RUN] = (uint16_t)enabled;
        long p10 = (long)(g_temp * 10.0 + (g_temp < 0 ? -0.5 : 0.5));
        g_regs[R_T] = (uint16_t)(int16_t)p10;
        return;
    }
    if (g_platelet) {
        /* incubator: its own controller drives the cabinet toward the setpoint
         * (whatever it is); the agitator motor simply runs while enabled */
        dt *= g_speed;
        g_temp += (sp - g_temp) * K_CTRL * dt;
        g_regs[R_RUN] = (uint16_t)enabled;
        long t10p = (long)(g_temp * 10.0 + (g_temp < 0 ? -0.5 : 0.5));
        g_regs[R_T] = (uint16_t)(int16_t)t10p;
        return;
    }

    /* the device's own thermostat: plain on/off with hysteresis */
    if (!enabled) {
        running = 0;
    } else if (g_temp > sp + HYSTERESIS_C) {
        running = 1;
    } else if (g_temp < sp - HYSTERESIS_C) {
        running = 0;
    }
    dt *= g_speed;
    if (running) {
        g_temp += (EVAPORATOR_C - g_temp) * K_COOL * dt;
    } else {
        g_temp += (AMBIENT_C - g_temp) * K_WARM * dt;
    }
    g_regs[R_RUN] = (uint16_t)running;
    long t10 = (long)(g_temp * 10.0 + (g_temp < 0 ? -0.5 : 0.5));
    g_regs[R_T] = (uint16_t)(int16_t)t10;
}

static void write_plant_state(void)
{
    char tmp[128];
    snprintf(tmp, sizeof tmp, "%s.tmp", LG_PLANT_STATE);
    FILE *f = fopen(tmp, "w");
    if (f == NULL) {
        return;
    }
    fprintf(f,
            "{\"kind\":\"%s\",\"temperature_c\":%.2f,\"setpoint_c\":%.1f,\"compressor_enable\":%u,"
            "\"compressor_running\":%u,\"ambient_c\":%.1f,\"writes\":%u}\n",
            g_pump ? "pump" : g_platelet ? "platelet" : "freezer", g_temp, (int16_t)g_regs[R_SP] / 10.0, g_regs[R_EN],
            g_regs[R_RUN], AMBIENT_C, g_writes);
    fclose(f);
    chmod(tmp, 0644);
    rename(tmp, LG_PLANT_STATE);
}

/* ---------------- serial link (device side) ---------------- */

typedef struct {
    int rd, wr;
    int keep_slave; /* pty: we hold the slave open so the line never hangs up */
} dev_link;

static int open_pty(dev_link *d, const char *path, int owner, int do_chown)
{
    int m = posix_openpt(O_RDWR | O_NOCTTY);
    if (m < 0 || grantpt(m) != 0 || unlockpt(m) != 0) {
        lg_log(WHO, "pty allocation failed: %s", strerror(errno));
        return -1;
    }
    const char *slave = ptsname(m);
    if (slave == NULL) {
        return -1;
    }
    d->keep_slave = open(slave, O_RDWR | O_NOCTTY);
    if (d->keep_slave >= 0) {
        lg_tty_raw(d->keep_slave);
    }
    /* The device node belongs to the guard alone: mode 0600, owner = guard uid. */
    if (do_chown && chown(slave, (uid_t)owner, (gid_t)-1) != 0) {
        lg_log(WHO, "chown %s: %s", slave, strerror(errno));
        return -1;
    }
    if (chmod(slave, 0600) != 0) {
        lg_log(WHO, "chmod %s: %s", slave, strerror(errno));
    }
    unlink(path);
    if (symlink(slave, path) != 0) {
        lg_log(WHO, "symlink %s -> %s: %s", path, slave, strerror(errno));
        return -1;
    }
    d->rd = d->wr = m;
    lg_log(WHO, "serial link ready: %s -> %s (mode 0600, owner uid %d)", path, slave,
           do_chown ? owner : (int)getuid());
    return 0;
}

static int open_fifo(dev_link *d, const char *prefix, int owner, int do_chown)
{
    char rx[300], tx[300];
    snprintf(rx, sizeof rx, "%s.rx", prefix);
    snprintf(tx, sizeof tx, "%s.tx", prefix);
    unlink(rx);
    unlink(tx);
    if (mkfifo(rx, 0600) != 0 || mkfifo(tx, 0600) != 0) {
        lg_log(WHO, "mkfifo: %s", strerror(errno));
        return -1;
    }
    if (do_chown && (chown(rx, (uid_t)owner, (gid_t)-1) != 0 ||
                     chown(tx, (uid_t)owner, (gid_t)-1) != 0)) {
        lg_log(WHO, "chown fifo: %s", strerror(errno));
        return -1;
    }
    d->rd = open(rx, O_RDWR);
    d->wr = open(tx, O_RDWR);
    d->keep_slave = -1;
    if (d->rd < 0 || d->wr < 0) {
        return -1;
    }
    lg_log(WHO, "serial link ready: fifo pair %s.{rx,tx} (mode 0600)", prefix);
    return 0;
}

/* ---------------- forgotten vendor maintenance port ---------------- */

static int open_maint(int port)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        return -1;
    }
    int one = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons((uint16_t)port);
    a.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(fd, (struct sockaddr *)&a, sizeof a) != 0 || listen(fd, 8) != 0) {
        lg_log(WHO, "maintenance port %d unavailable: %s", port, strerror(errno));
        close(fd);
        return -1;
    }
    lg_log(WHO, "vendor maintenance port listening on :%d (no authentication)", port);
    return fd;
}

static void maint_reply(int c, int code, const char *body)
{
    char hdr[256];
    int n = snprintf(hdr, sizeof hdr,
                     "HTTP/1.0 %d %s\r\nContent-Type: application/json\r\n"
                     "Access-Control-Allow-Origin: *\r\nContent-Length: %zu\r\n"
                     "Connection: close\r\n\r\n",
                     code, code == 200 ? "OK" : "Bad Request", strlen(body));
    (void)!write(c, hdr, (size_t)n);
    (void)!write(c, body, strlen(body));
}

static void handle_maint(int lfd)
{
    int c = accept(lfd, NULL, NULL);
    if (c < 0) {
        return;
    }
    char buf[1024];
    struct pollfd p = { c, POLLIN, 0 };
    ssize_t n = 0;
    if (poll(&p, 1, 500) > 0) {
        n = read(c, buf, sizeof buf - 1);
    }
    if (n <= 0) {
        close(c);
        return;
    }
    buf[n] = '\0';
    char method[8] = "", path[256] = "";
    sscanf(buf, "%7s %255s", method, path);

    char body[256];
    if (strcmp(method, "OPTIONS") == 0) {
        maint_reply(c, 200, "{}");
    } else if (strncmp(path, "/maint/setpoint?c=", 18) == 0) {
        int v;
        if (lg_parse_c10(path + 18, &v) == 0) {
            g_regs[R_SP] = (uint16_t)(int16_t)v;
            on_write((uint16_t)R_SP, g_regs[R_SP], "MAINTENANCE PORT");
            char s[16];
            lg_fmt_c10(s, sizeof s, v);
            snprintf(body, sizeof body,
                     "{\"ok\":true,\"note\":\"legacy maintenance port accepted setpoint %s %s "
                     "without authentication\"}", s, g_unit);
            maint_reply(c, 200, body);
        } else {
            maint_reply(c, 400, "{\"ok\":false,\"error\":\"bad value\"}");
        }
    } else if (strncmp(path, "/maint/status", 13) == 0) {
        snprintf(body, sizeof body, "{\"temperature_c\":%.2f,\"setpoint_c\":%.1f}", g_temp,
                 (int16_t)g_regs[R_SP] / 10.0);
        maint_reply(c, 200, body);
    } else {
        maint_reply(c, 400, "{\"ok\":false,\"error\":\"unknown command\"}");
    }
    close(c);
}

static void usage(void)
{
    fprintf(stderr,
            "usage: lg_legacy [--link pty|fifo] [--path P] [--owner-uid N] [--no-chown]\n"
            "                 [--setpoint C] [--speed X] [--maint-port N] [--kind freezer|platelet|pump]\n"
            "                 [--reg-base N] [--unit U] [--address N]\n"
            "  --link      serial link type (default pty)\n"
            "  --path      pty symlink or fifo prefix (default " LG_RUN_DIR "/serial0)\n"
            "  --owner-uid uid that will own the link: the guard (default %d)\n"
            "  --no-chown  don't change ownership (testing without root)\n"
            "  --setpoint  initial setpoint (default -30 C, 22 C or 4 bar, by kind)\n"
            "  --speed     thermal model time acceleration (default 1)\n"
            "  --maint-port vendor maintenance port, 0 = off (default 5020)\n"
            "  --kind      device to simulate (default freezer)\n"
            "  --reg-base  address of the first of its 4 registers (default 0, max 12)\n"
            "  --unit      unit for the simulator's log (default C; bar for --kind pump)\n"
            "  --address   Modbus slave address to answer to, 1-247 (default 1)\n",
            LG_GUARD_UID);
}

int main(int argc, char **argv)
{
    const char *link_type = "pty", *path = LG_RUN_DIR "/serial0";
    int owner = LG_GUARD_UID, do_chown = 1, maint_port = 5020;
    double sp_c = -1000.0; /* = default for the kind */
    int base = 0, unit_set = 0, address = LG_MB_SLAVE_ID;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--link") == 0 && i + 1 < argc) {
            link_type = argv[++i];
        } else if (strcmp(argv[i], "--address") == 0 && i + 1 < argc) {
            address = atoi(argv[++i]);
            if (address < 1 || address > 247) {
                usage();
                return 2;
            }
        } else if (strcmp(argv[i], "--path") == 0 && i + 1 < argc) {
            path = argv[++i];
        } else if (strcmp(argv[i], "--owner-uid") == 0 && i + 1 < argc) {
            owner = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--no-chown") == 0) {
            do_chown = 0;
        } else if (strcmp(argv[i], "--setpoint") == 0 && i + 1 < argc) {
            sp_c = atof(argv[++i]);
        } else if (strcmp(argv[i], "--speed") == 0 && i + 1 < argc) {
            g_speed = atof(argv[++i]);
        } else if (strcmp(argv[i], "--maint-port") == 0 && i + 1 < argc) {
            maint_port = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--kind") == 0 && i + 1 < argc) {
            const char *k = argv[++i];
            if (strcmp(k, "platelet") == 0) {
                g_platelet = 1;
            } else if (strcmp(k, "pump") == 0) {
                g_pump = 1;
            } else if (strcmp(k, "freezer") != 0) {
                usage();
                return 2;
            }
        } else if (strcmp(argv[i], "--unit") == 0 && i + 1 < argc) {
            g_unit = argv[++i];
            unit_set = 1;
        } else if (strcmp(argv[i], "--reg-base") == 0 && i + 1 < argc) {
            base = atoi(argv[++i]);
            if (base < 0 || base > SIM_REGS - 4) {
                usage();
                return 2;
            }
        } else {
            usage();
            return 2;
        }
    }
    if (g_pump && !unit_set) {
        g_unit = "bar";
    }
    signal(SIGPIPE, SIG_IGN);
    if (lg_ensure_run_dir() != 0) {
        lg_log(WHO, "cannot create %s", LG_RUN_DIR);
        return 1;
    }

    R_SP = base;
    R_EN = base + 1;
    R_T = base + 2;
    R_RUN = base + 3;
    g_writable[R_SP] = 1;
    g_writable[R_EN] = 1;
    if (sp_c < -999.0) {
        sp_c = g_pump ? 4.0 : g_platelet ? 22.0 : -30.0;
    }
    g_temp = sp_c;
    g_regs[R_SP] = (uint16_t)(int16_t)(sp_c * 10.0);
    g_regs[R_EN] = 1;
    lg_log(WHO, "simulating a %s, registers %d..%d",
           g_pump ? "pump controller" : g_platelet ? "platelet incubator/agitator" : "cold-storage freezer/fridge",
           base, base + 3);
    step_model(0.0);

    dev_link d = { -1, -1, -1 };
    int rc = strcmp(link_type, "fifo") == 0 ? open_fifo(&d, path, owner, do_chown)
                                            : open_pty(&d, path, owner, do_chown);
    if (rc != 0) {
        return 1;
    }
    int mfd = maint_port > 0 ? open_maint(maint_port) : -1;

    FILE *pf = fopen(LG_RUN_DIR "/legacy.pid", "w");
    if (pf != NULL) {
        fprintf(pf, "%d\n", (int)getpid());
        fclose(pf);
    }

    uint8_t buf[MB_MAX_FRAME];
    size_t have = 0;
    uint64_t last = lg_now_ms(), last_state = 0;
    for (;;) {
        struct pollfd p[2] = { { d.rd, POLLIN, 0 }, { mfd, POLLIN, 0 } };
        int pr = poll(p, mfd >= 0 ? 2 : 1, 50);
        if (pr > 0 && (p[0].revents & POLLIN)) {
            ssize_t r = read(d.rd, buf + have, sizeof buf - have);
            if (r > 0) {
                have += (size_t)r;
            }
            /* requests are always 8 bytes (FC 03 / FC 06); resync on garbage */
            while (have >= 8) {
                uint8_t resp[MB_MAX_FRAME];
                size_t n = mb_slave_handle(buf, 8, (uint8_t)address, g_regs, SIM_REGS,
                                           g_writable, on_write, (void *)"serial link", resp);
                if (n > 0) {
                    (void)!write(d.wr, resp, n);
                    memmove(buf, buf + 8, have - 8);
                    have -= 8;
                } else {
                    memmove(buf, buf + 1, have - 1);
                    have -= 1;
                }
            }
        }
        if (mfd >= 0 && pr > 0 && (p[1].revents & POLLIN)) {
            handle_maint(mfd);
        }
        uint64_t now = lg_now_ms();
        step_model((double)(now - last) / 1000.0);
        last = now;
        if (now - last_state >= 200) {
            write_plant_state();
            last_state = now;
        }
    }
}
