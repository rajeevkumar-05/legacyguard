# Codelab: Build a physics-aware safety guard for legacy devices on QNX 8.0

**What you'll build:** a small QNX 8.0 system that stands between an old, unpatchable freezer
controller and the network. The network can only *request* changes; a guard process checks each one
against physical limits before it reaches the device, watches the device on a real-time thread, and
undoes tampering. Then you harden it with QNX's own security features.

**What you'll learn**

- Building with `qcc` and running on a QNX 8.0 virtual machine (QEMU) from Windows 11 via WSL2
- Defending against someone with **valid** credentials (change budget, on-site confirmation)
- Describing any similar legacy device with a **device profile**
- QNX **message passing** (`name_attach`, `MsgReceive`, `MsgReply`, `name_open`, `MsgSend`)
- Learning **who is calling** from the kernel (`ConnectClientInfo`)
- Real-time scheduling: `SCHED_FIFO` priorities, priority inheritance, drift-free periodic polling
- **Least privilege**: separate uids, device-node permissions, `procmgr_ability()` deny + lock
- **Plugins** as isolated processes
- **Security policies** (secpol): generating, reviewing and enforcing one

**What you need**

- Windows 11 (or Ubuntu 22.04/24.04) on an x86-64 PC with hardware virtualisation
- A free QNX non-commercial licence (step 1)
- About 2–3 hours, plus downloads *(our estimate)*
- Basic C and shell. No QNX experience needed.

Every command and output below was run on QNX SDP 8.0.5 and a QNX 8.0 QEMU target on Dec 12-13, 2026.

**Get the code.** Everything this codelab refers to is in one public repository:
<https://github.com/rajeevkumar-05/legacyguard> (MIT licence). In your Linux shell (on Windows: in
WSL2 Ubuntu 24.04, see step 2):

```bash
git clone https://github.com/rajeevkumar-05/legacyguard.git ~/legacyguard
cd ~/legacyguard
```

File names in this codelab (such as `guard/lg_guard.c`) are relative to that folder, and the links open
the files on GitHub. The unedited outputs of our runs are in [`docs/evidence/`](evidence/).

---

## 1. Why this exists (5 min)

In November 2026, attackers changed blood-plasma freezer setpoints at three sites of a national blood
service from -30 °C to 110 °C, through a contractor's remote-monitoring software
([BleepingComputer](https://www.bleepingcomputer.com/news/security/cyberattack-disrupts-blood-storage-refrigeration-systems-in-france/)).
Fresh frozen plasma must be kept at -25 °C or colder
([UK transfusion guidelines](https://www.jpac.org.uk/guidelines/red-book/chapters/7/7-5/7-5-1/)).
The freezer obeyed a command that was physically absurd, because nothing between the network and the
device knew what the device was *for*.

Legacy controllers often speak protocols such as Modbus that have no authentication
([Help Net Security on CISA guidance](https://www.helpnetsecurity.com/2026/02/13/cisa-secure-ot-communication-protocols/)),
and many cannot be patched. So we won't change the device. We'll put a guard in front of it:

```
 browser ──HTTP──► lg_agent ──QNX message passing──► lg_guard ──serial link──► legacy controller
                  untrusted, uid 1002                  uid 1001, the only        simulated, no
                  no abilities, prio 10                owner of the link         authentication
```

Why QNX? Three things we use directly: each part is a separate **process** in a microkernel OS, so
a crash or compromise stays contained; **message passing** is the OS's native way for processes to
talk, and the kernel tells the server who the sender is; and **real-time priorities** let the safety
checks run on time no matter what the network side is doing.

## 2. Set up QNX SDP 8.0 and a QEMU target (45–90 min, mostly downloads)

Follow [`docs/QNX_SETUP.md`](QNX_SETUP.md) steps 1–5. In short:

1. Get the free licence at <https://www.qnx.com/products/everywhere/>, then **Accept** and **Deploy** it
   to yourself in the myQNX License Manager.
2. In PowerShell: `wsl --install -d Ubuntu-24.04`. QNX SDP 8.0.5 supports Ubuntu 24.04 and 22.04 as
   hosts, not newer versions
   ([release notes](https://www.qnx.com/developers/docs/relnotes8.0/com.qnx.doc.release_notes/topic/8.0.5_prod_release_notes/8.0.5_rn.html)).
3. Install the QNX Software Center and **QNX Software Development Platform 8.0.5** into `~/qnx800`
   (QNX's WSL2 guide: <https://qnx.software/en/blog/2026/using-qnx-sdp-with-wsl2-on-windows>).
4. Build and boot a QEMU image with `mkqnximage`.
5. Get the code with `git clone` (see "Get the code" above), build it with `make`, and copy it to the
   target with `TARGET=root@<target-ip> ./scripts/deploy.sh`.

**Check your work:**

```bash
source ~/qnx800/qnxsdp-env.sh
qcc -V                 # lists "12.2.0,gcc_ntox86_64 (default)"
ssh root@<target-ip> uname -a
# QNX legacyguard 8.0.0 2026/06/05-16:26:03EDT x86pc x86_64
```

## 3. Your first QNX program (10 min)

```c
/* hello.c */
#include <stdio.h>
#include <sys/utsname.h>
int main(void)
{
    struct utsname u;
    uname(&u);
    printf("Hello from %s %s on %s\n", u.sysname, u.release, u.machine);
    return 0;
}
```

```bash
qcc -Vgcc_ntox86_64 -o hello hello.c
scp hello root@<target-ip>:/data/hello
ssh root@<target-ip> /data/hello
# Hello from QNX 8.0.0 on x86pc
```

`qcc` is QNX's compiler driver; `-Vgcc_ntox86_64` picks GCC for QNX ("nto") on x86-64. The result is
a QNX binary: `file hello` shows `interpreter /usr/lib/ldqnx-64.so.2`. The LegacyGuard dashboard uses
the same `uname()` call to show which OS it runs on.

## 4. The device we protect (10 min)

[`legacy/lg_legacy.c`](../legacy/lg_legacy.c) simulates an old freezer controller: a Modbus RTU slave
on a serial link with **no authentication**, its own thermostat, a time-accelerated thermal model,
and a forgotten vendor "maintenance port" on TCP 5020 that also has no authentication.

The serial link is a pseudo-terminal. The device simulator makes it belong **to the guard alone**:

```c
/* legacy/lg_legacy.c, open_pty() */
/* The device node belongs to the guard alone: mode 0600, owner = guard uid. */
if (do_chown && chown(slave, (uid_t)owner, (gid_t)-1) != 0) { ... }
if (chmod(slave, 0600) != 0) { ... }
```

That one line of POSIX permissions is the first wall: no other uid can open the device.

## 5. Message passing: the guard as a server (20 min)

The guard registers a name and waits for messages. Open [`common/lg_ipc.c`](../common/lg_ipc.c):

```c
/* server: registers /dev/name/local/legacyguard */
s->att = name_attach(NULL, name, 0);

/* receive loop */
long long rcvid = MsgReceive(s->att->chid, &msg, sizeof msg, &info);
if (rcvid == 0) {                       /* a pulse, e.g. a client went away */
    if (msg.pulse.code == _PULSE_CODE_DISCONNECT) ConnectDetach(msg.pulse.scoid);
    return 0;
}
if (msg.type == _IO_CONNECT) {          /* sent by name_open() */
    MsgReply(rcvid, EOK, NULL, 0);
    return 0;
}
```

The client side is two calls:

```c
coid = name_open("legacyguard", 0);
MsgSend(coid, &req, sizeof req, &rep, sizeof rep);   /* blocks until the guard replies */
```

`MsgSend` is synchronous: the client is blocked until `MsgReply`, and the server's thread runs at the
client's priority while it handles the request. You can watch this in `pidin`: the guard's request
thread shows the priority of whoever it is serving.

Our messages start with a 16-bit type outside the QNX system range (`_IO_BASE`..`_IO_MAX`), see
[`common/lg_protocol.h`](../common/lg_protocol.h), so the guard can tell them apart from system
messages.

**Check your work:** after `scripts/run-qnx.sh`, `ls -l /dev/name/local/` shows `legacyguard`.

## 6. Ask the kernel who is calling (15 min)

A message's text can claim anything. The guard ignores what the client *says* about itself and asks
the kernel instead:

```c
/* common/lg_ipc.c, lg_ipc_receive() */
struct _client_info ci;
if (ConnectClientInfo(info.scoid, &ci, 0) != -1) {
    *client_uid = (int)ci.cred.euid;
}
```

The guard then looks the uid up in [`config/access.conf`](../config/access.conf):

```
1002 request agent            # lg_agent: the network-facing dashboard/API
1003 read    alarm-notifier   # plugins/lg_plugin_alarm: pages on-call staff
```

`read` may only ask for status; `request` may also ask for changes, which are *still* checked against
the safety envelope. Any uid not listed is refused. Like the envelope, a malformed line stops the guard
from starting: a typo must never grant access. See `load_access()` and `handle()` in
[`guard/lg_guard.c`](../guard/lg_guard.c).

## 7. The safety envelope (15 min)

This is the "physics-aware" part. [`config/plasma.conf`](../config/plasma.conf):

```
setpoint_min_c = -40
setpoint_max_c = -25
max_step_c     = 5
min_interval_ms = 5000
allow_remote_compressor_off = no
```

and the check, from [`guard/envelope.c`](../guard/envelope.c):

```c
if (!lg_env_in_range(e, req))        -> "setpoint 110.0 C is outside the safe range [-40.0, -25.0] C"
if (step > e->max_step_x10)          -> "change ... exceeds the maximum step"
if (now - last_change < interval)    -> "too soon: changes must be at least 5000 ms apart"
```

Unknown keys in the file are errors too. A vaccine-fridge profile is in
[`config/vaccine.conf`](../config/vaccine.conf): adapting to another device is a config file, not code.

## 8. Real time: watch the device on schedule (20 min)

The guard does not wait to be asked. A poll thread reads the device every 250 ms, raises a local alarm
when the temperature drifts, and **undoes** any setpoint change it did not approve (for example, one
made through the maintenance port). From [`guard/lg_guard.c`](../guard/lg_guard.c):

```c
/* created with SCHED_FIFO priority 30, above everything else in LegacyGuard */
next.tv_nsec += period_ns;                       /* absolute deadlines: no drift */
clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &next, NULL);
late_us = now - next;                            /* how late did we wake up? */
pthread_mutex_lock(&g_mu);
poll_device();
pthread_mutex_unlock(&g_mu);
```

The mutex is created with `PTHREAD_PRIO_INHERIT`, so if the lower-priority request thread holds it,
it is boosted until it releases it, and the poll thread is never blocked for long.

**Check your work:** `pidin -F '%a %b %N %U %p %J'` on the target shows `lg_guard ... 1001 30f` for the
poll thread (`f` = FIFO). The dashboard shows the worst wake-up delay it has seen (around 1–3 ms under
QEMU in our runs; a VM is not a hard real-time platform).

## 9. Least privilege: drop everything, keep nothing (15 min)

Every LegacyGuard process opens what it needs as root, then gives it all up. From
[`common/lg_common.c`](../common/lg_common.c), `lg_drop_privileges()`:

```c
setgroups(0, NULL); setgid(gid); setuid(uid);
/* Deny and lock every procmgr ability for the non-root domain */
procmgr_ability(0, PROCMGR_ADN_NONROOT | PROCMGR_AOP_DENY |
                   PROCMGR_AOP_LOCK | PROCMGR_AID_EOL);
```

([QNX abilities](https://qnx.com/developers/docs/8.0/com.qnx.doc.security.system/topic/manual/abilities.html))

Now pretend the network-facing agent is fully hacked. The dashboard has buttons that make the agent
try what an attacker would:

| Attack | What QNX says |
|---|---|
| Agent opens the device link itself | `Permission denied` (uid 1002 vs. a 0600 node owned by 1001) |
| Agent opens a new network connection | `socket() failed: Operation not permitted` (abilities denied and locked) |

The second one surprised us: we first wrote the maintenance-port attack *inside* the agent, and QNX
refused the socket. That is exactly what you want from a compromised network process, so the attack
now comes from outside, the way a real attacker would reach an exposed port.

## 10. Plugins: add features without adding risk (20 min)

A site will want extras: paging on-call staff, exporting data. Each extra is a **plugin**: an
ordinary separate process that talks to the guard by message passing, with its own uid and an entry
in `access.conf`. Look at [`plugins/lg_plugin_alarm.c`](../plugins/lg_plugin_alarm.c): it drops its
privileges, then loops:

```c
call(LG_REQ_STATUS, 0, &rep);             /* read-only: status is all it may ask for */
if (rep.status.alarm_state != last) {
    fprintf(f, "%s NOTIFY freezer %s at %s C\n", ...);
}
```

Try it on the target (on a secpol image, start it with its type as shown; on a plain image, drop the
`on -T lg_plugin_alarm_t` prefix):

```bash
B=/data/legacyguard/bin
on -T lg_plugin_alarm_t $B/lg_plugin_alarm --try-write -31 --out /tmp/lg/x.log
# try-write -31 C -> DENIED: 'alarm-notifier' (uid 1003) has read-only access: 'set setpoint' needs request access
on -T lg_plugin_alarm_t $B/lg_plugin_alarm --out /tmp/lg/c.log --crash-after-ms 1000
# simulating a plugin bug: NULL pointer dereference ... Memory fault, exit 139
# the guard and agent keep running; the next change from the dashboard is ACCEPTED
```

(Full output: [`docs/evidence/04-plugins-secpol.txt`](evidence/04-plugins-secpol.txt).)

**Your turn:** write a second plugin that appends the temperature to a CSV file every 10 s. Steps:

1. Write it as its own process (copy the structure of `lg_plugin_alarm.c`: open your file while still
   root, call `lg_drop_privileges()`, then only ever send `LG_REQ_STATUS`).
2. Give it its own uid, **1005** (`user5` exists on `mkqnximage` images; 1001-1004 are taken by the
   guard, agent, alarm plugin and on-site panel), and add `1005 read csv-export` to `config/access.conf`.
3. Add a build rule to the `Makefile` and start it from `scripts/run-qnx.sh`.
4. **On a security-policy image**, give it its own type too, or it cannot reach the guard: add
   `type lg_plugin_csv_t;` and rules mirroring `lg_plugin_alarm_t` (but `setuid:1005`) to
   `config/legacyguard.secpol`, add the type to `user_root_t`'s `settypeid` list, start it with
   `on -T lg_plugin_csv_t`, and rebuild the image (`mkqnximage --build`), then deploy again.

Check: `/tmp/lg/export.csv` grows every 10 s, and the dashboard's plugins card lists `csv-export`,
read-only. A reference solution is in [`plugins/lg_plugin_csv.c`](../plugins/lg_plugin_csv.c)
(tested on QNX 8.0 on Dec 13).

## 10b. When the attacker has a valid login (20 min)

Everything so far stops *absurd* commands. But in the November attack the intruders came in through a
tool the freezers trusted. What if someone with a real login only sends commands the envelope allows?
Three more rules in the device profile ([`config/plasma.conf`](../config/plasma.conf)):

```
remote_change_budget   = 3      # at most 3 remote changes...
remote_change_window_s = 86400  # ...per 24 h
confirm_above_c   = -28         # warmer than this: someone at the freezer must confirm
confirm_timeout_s = 120
```

In `handle()` ([`guard/lg_guard.c`](../guard/lg_guard.c)) a remote setpoint request now passes three
gates in order: **physics** (the envelope), the **budget**, and the **confirmation zone**. A request into
the zone is not applied; it is held, and the reply says so:

```
POST /api/setpoint?c=-27.5
PENDING  -27.5 C is above -28.0 C: held until someone at the device confirms it (within 120 s);
         nothing has been changed
```

The confirmation comes from [`panel/lg_panel.c`](../panel/lg_panel.c), a separate process with its own
uid (1004) and the access level `local` in `access.conf`. Because the guard learns the caller's uid from
the kernel (step 6), a hacked agent cannot pretend to be the panel:

```bash
sh /data/legacyguard/scripts/panel-qnx.sh status          # WAITING (request #1): agent (uid 1002) asked for -27.5 C
sh /data/legacyguard/scripts/panel-qnx.sh confirm -27.5   # OK: setpoint -27.5 C confirmed on site and applied
# the same program run with the agent's type and uid:
# DENIED: 'agent' (uid 1002) has request access: 'confirm on site' needs on-site access
```

Our security review found a subtle hole in the first version: a stolen login could *swap* the held value
after the person on site had looked at it, and the confirm would apply the new one. The fix: only one
change can be held at a time, and the confirm carries the value and request number the panel showed;
the guard applies nothing if they don't match. Approval means approval of *this* value.

Two more details that matter: physics is checked *again* at confirmation time (the world may have changed),
and a change into the zone made through the back door is now **restored**, not adopted, so the
maintenance port cannot skip the panel. The alarm plugin announces every change and every security
notice; the "possible misuse" notice is rate-limited so a stubborn attacker cannot flood on-call staff.

## 10c. Protect a different device: write a profile (20 min)

LegacyGuard does not know it guards a freezer: the **device profile** tells it. Compare
[`config/plasma.conf`](../config/plasma.conf) with [`config/platelet.conf`](../config/platelet.conf),
a platelet incubator/agitator (platelets are kept at 22 ±2 °C with continuous gentle agitation,
[UK Red Book 7.4.1](https://www.jpac.org.uk/guidelines/red-book/chapters/7/7-4/7-4-1/)):

```
device_name   = Platelet incubator / agitator
actuator_name = agitator          # the part that must keep running
reg_setpoint = 10                 # this controller's Modbus registers
reg_actuator = 11
reg_measure  = 12
reg_running  = 13
setpoint_min_c = 20
setpoint_max_c = 24
alarm_c        = 24
alarm_low_c    = 20               # too cold is also unsafe here
```

Run it with the same binaries:

```bash
CONF=/data/legacyguard/config/platelet.conf sh /data/legacyguard/scripts/run-qnx.sh
```

The profile's `# sim:` comment starts the matching simulated device; the dashboard relabels itself
("Remote agitator off", "Alarm outside 20.0 … 24.0 °C") from the profile. 110 °C, 25 °C and 19 °C are
rejected, "agitator off" is rejected, and a back-door change to 18 °C is restored.

**Your turn:** write a profile for a red-cell refrigerator. Look up the storage range in the Red Book
(red cells are kept at a core temperature of 4 ±2 °C,
[7.2.1](https://www.jpac.org.uk/guidelines/red-book/chapters/7/7-2/7-2-1/)), choose a register map, and
put `--kind freezer --setpoint 4 --reg-base N` in its `# sim:` line. The simulated device has 16
registers, so the four you choose must fit in 0..15 (`--reg-base` 0 to 12); the guard also requires them
to be within 16 of each other. A typo in any key stops the guard from starting: that is on purpose.

Check: 8 °C and 1 °C are rejected, a 1.5 °C jump is rejected (step), 4.5 °C is accepted, and a back-door
change to 10 °C is restored. A reference solution is [`config/redcell-fridge.conf`](../config/redcell-fridge.conf)
(tested on QNX 8.0 on Dec 13).

## 11. Security policy: let the OS enforce the architecture (30 min)

So far, the checks live in our code and in file permissions. QNX **security policies** move them into
the process manager. Each process gets a **type**, and a policy says what each type may do
([QNX security policies](https://qnx.com/developers/docs/8.0/com.qnx.doc.security.system/topic/manual/security_policies.html)).
The docs (also installed with the SDP) describe the workflow we followed:

1. **Give every process a type.** `scripts/run-qnx.sh` starts `on -T lg_guard_t lg_guard ...`, and
   likewise `lg_agent_t`, `lg_plugin_alarm_t`, `lg_legacy_t`.
2. **Record.** Rebuild the image with `mkqnximage --secpol=open`. `secpolgenerate` watches everything
   the system does. Run every scenario, then `ssh root@<target> cat /dev/secpolgenerate/policy`.
3. **Review.** This is the step that matters. The generator recorded what *happened*, including what
   our attack demos did: it gave the agent `network/jailroot` and `channel_connect:devc_pty_t`. Left in,
   the policy would *allow* the attacks. We removed them (see the `LegacyGuard:` comments in
   [`config/legacyguard.secpol`](../config/legacyguard.secpol)).
4. **Enforce.** `mkqnximage --secpol=secure --policy=config/legacyguard.secpol`.

The rules that carry the design (condensed; the real file has one rule per line, with comments):

```
allow_attach lg_guard_t { /dev/name/local/legacyguard };        # only the guard may be the guard
allow lg_agent_t self:ability { nonroot channel_connect:lg_guard_t,devb_t };
allow lg_plugin_alarm_t self:ability { nonroot channel_connect:lg_guard_t };
allow lg_panel_t self:ability { nonroot channel_connect:lg_guard_t };   # the on-site panel (step 10b)
```

`channel_connect` limits which types may even open a connection to the guard. So a program with the
plugin's uid but **without** the plugin type cannot reach the guard, and a fake guard cannot register
the name.

Three lessons that cost us time:

- `nonroot` means "root **and** non-root". An ability needed only during root start-up goes in a rule
  *without* `nonroot` (that is how the agent can open its listening socket but not new ones later).
- `/tmp` on these images is a link to `/data/var/tmp`, served by the disk filesystem (`devb_t`). Our
  types needed `channel_connect:devb_t`, which the generator missed *(our explanation, not confirmed in
  the docs: the test processes inherited an open connection to the disk from shell redirection)*.
- On the secure image even the root shell cannot signal other users' processes, so "kill the plugin"
  became "the plugin crashes itself".

Secure `/proc` is already on: it is the `mkqnximage` default (`ls -l /proc/1` shows `----------`).

## 12. Test everything (15 min)

```bash
ssh root@<target-ip> sh /data/legacyguard/scripts/run-qnx.sh
ssh root@<target-ip> sh /data/legacyguard/scripts/attack-demo.sh
```

Expected (abridged; full output in [`docs/evidence/03-attacks.txt`](evidence/03-attacks.txt)):

```
POST /api/setpoint?c=-32          ACCEPTED   within envelope
POST /api/setpoint?c=110          REJECTED   outside the safe range [-40.0, -25.0] C
POST /api/compressor?on=0         REJECTED   switching the compressor off remotely is not allowed
POST /api/attack/direct?c=110     BLOCKED BY QNX
POST /api/attack/connect          BLOCKED BY QNX
POST (attacker) :5020 110 C       device accepts it ... audit: TAMPER ... restored to -32.0 C
```

Then compare with no guard at all: `run-qnx.sh unprotected` and the same 110 °C command is obeyed;
the freezer warms past -25 °C within seconds (time-accelerated). The full list of 17 checks is in the
[README](../README.md#acceptance-tests-check-these-yourself).

## 13. What you built, and its limits

You built a guard that only lets physically sensible commands through, watches the device on a
real-time thread, restores tampering, isolates the network side and plugins in their own processes,
identifies every caller through the kernel, and is backed by a QNX security policy.

Honest limits: the device is simulated; timing under QEMU is indicative only; the cable between guard
and device must be physically protected in a real deployment
([Menth et al.](https://atlas.cs.uni-tuebingen.de/~menth/papers/Menth26i.pdf)); the base-system rules
in the policy are the generated ones, not reviewed; this is a prototype, not a certified medical device.

**Further reading:** QNX [abilities](https://qnx.com/developers/docs/8.0/com.qnx.doc.security.system/topic/manual/abilities.html),
[security policies](https://qnx.com/developers/docs/8.0/com.qnx.doc.security.system/topic/manual/security_policies.html),
[`mkqnximage`](https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.utilities/topic/m/mkqnximage.html),
and the complete-mediation principle behind the design
([Saltzer & Schroeder, 1975](https://web.mit.edu/saltzer/www/publications/protection/index.html)).
