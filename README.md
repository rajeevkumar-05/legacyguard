# LegacyGuard

**Physics-aware protection for devices that can't protect themselves.**

LegacyGuard is a guardian that runs on **QNX OS 8.0** and sits between an old, unpatchable device and the
network, so the device can stay in service safely instead of being replaced. The worked example is a
blood-plasma freezer controller; the same binaries also protect a platelet incubator and a water pump,
each described by a device profile. The network can only *request* changes. Only
LegacyGuard can *act* on the device, and only if the change is physically safe.

**Stay connected instead of being cut off.** Without a guard, the choice for an unpatchable device is to
take it off the network (and lose remote monitoring, alarms and remote adjustment) or leave it exposed.
LegacyGuard removes that choice: the device keeps its network connection and keeps working, and only
commands that are physically unsafe, over budget or from the wrong process are stopped. In the demo, the
freezer stays online through every attack; with the guard turned off, the same attacks warm it past -25 °C.

> **QNX version:** QNX Software Development Platform (SDP) **8.0**
> **Target:** QNX 8.0 **x86_64 on QEMU** (also builds for `aarch64le`, e.g. Raspberry Pi 4/5)
> **Toolchain:** QNX **`qcc`** (`-Vgcc_ntox86_64`), from the SDP 8.0 host tools
> **Category:** Robotics & Medical

**Demo video (2:56):** <https://youtu.be/UopHlDcLVDA>

**Learn to build it:** [codelab](docs/CODELAB.md) (8 levels, checks with hidden answers, and a final
challenge checked on QNX) · [LegacyGuard Academy](https://rajeevkumar-05.github.io/legacyguard/academy/) (interactive companion in your
browser: quizzes, labs, badges; also [`docs/academy/index.html`](docs/academy/index.html) offline) · **Proof it runs on QNX 8.0:** [evidence](docs/evidence/README.md) ·
**Set it up yourself:** [QNX setup guide](docs/QNX_SETUP.md)

---

## The problem

- In **November 2026**, attackers changed blood-plasma freezer setpoints at three sites of a national
  blood service from **-30 °C to 110 °C**. They got in through a contractor's **remote-monitoring software**.
  Staff noticed rising temperatures overnight, and no blood was lost.
  ([BleepingComputer](https://www.bleepingcomputer.com/news/security/cyberattack-disrupts-blood-storage-refrigeration-systems-in-france/),
  [Infosecurity Magazine](https://www.infosecurity-magazine.com/news/france-blood-service-cyberattack/))
- On **5 Nov 2026**, CISA, the FBI, HHS, USDA and DOT issued a joint fact sheet urging cold-chain operators
  to harden refrigeration controllers ([IC3](https://www.ic3.gov/CSA/2026/261105.pdf)).
- **1 in 5** connected medical devices run unsupported operating systems
  ([TechTarget, Armis data](https://www.techtarget.com/healthtechsecurity/news/366594354/1-in-5-Connected-Medical-Devices-Run-On-Unsupported-Operating-Systems)).
- Legacy industrial protocols lack authentication, integrity and confidentiality
  ([Help Net Security on CISA guidance](https://www.helpnetsecurity.com/2026/02/13/cisa-secure-ot-communication-protocols/)).

The freezer obeyed a network command that was physically absurd. A firewall would have allowed it,
because it came from an *authorised* tool. What was missing was something that knows what the device is *for*.

## How LegacyGuard works

```
 browser ──HTTP──► lg_agent ──QNX message passing──► lg_guard ──serial link──► legacy controller
                  (untrusted,                         (only owner of          (simulated; no
                   uid 1002, no                        the link, uid 1001,      authentication,
                   abilities, prio 10)                 prio 30/20)              own thermostat)
```

1. **Complete mediation.** Every network command is a *request* to `lg_guard`. Only `lg_guard` can open the
   device link: it is owned by the guard's uid with mode 0600.
2. **Physical safety envelope.** Setpoint range (fresh frozen plasma must stay at **-25 °C or colder**,
   [UK transfusion guidelines](https://www.jpac.org.uk/guidelines/red-book/chapters/7/7-5/7-5-1/)), maximum step
   per command, rate limit, and no remote compressor-off.
3. **Independent watchdog.** A high-priority periodic thread polls the device, raises a local alarm on unsafe
   temperatures, and **detects and restores out-of-band setpoint tampering** (e.g. through a forgotten
   maintenance port).
4. **Least privilege.** After start-up, both `lg_guard` and `lg_agent` drop to their own uids and **deny and
   lock every QNX procmgr ability**, so even a compromised agent cannot regain privileges.
5. **Fail-safe.** LegacyGuard is never in the cooling loop. If the guard stops, the device keeps cooling on
   its own thermostat, and only remote changes stop working.
6. **Audit.** Every decision is logged.
7. **Plugins without new risk.** Sites can add features (alarm paging, data export, ...) as **plugins**:
   separate QNX processes that talk to the guard by message passing, like the agent. The guard asks the
   QNX kernel for each caller's uid (`ConnectClientInfo()`) and looks it up in
   [`config/access.conf`](config/access.conf): `read` (status only) or `request` (may ask for changes,
   still checked against the safety envelope). Anyone not listed is refused. A crashing plugin cannot
   take the guard down. Example: [`plugins/lg_plugin_alarm.c`](plugins/lg_plugin_alarm.c), a read-only
   alarm notifier.
8. **QNX security policy (secpol).** On an image built with `mkqnximage --secpol=secure`,
   [`config/legacyguard.secpol`](config/legacyguard.secpol) makes the process manager enforce, per
   security type: only `lg_guard_t` may register the `legacyguard` name; only `lg_agent_t` and
   `lg_plugin_alarm_t` may connect to it; after start-up the agent may not open the device link or new
   sockets. (Root is still trusted: it may start a process as any `lg_*` type.) **Secure procfs** (the `mkqnximage` default) hides `/proc/<pid>` from other processes.

9. **Stolen-credential defences.** Someone with a *valid* remote login can still only send changes the
   safety envelope allows, and three more checks limit how they use them:
   - a **change budget** (plasma: at most 3 remote changes in 24 h). More is refused, and the alarm
     plugin reports "possible misuse of valid credentials";
   - an **on-site confirmation zone** (plasma: setpoints warmer than -28 °C). A remote request there is
     only *held*; it takes effect when someone at the device confirms it on the panel (`lg_panel`, uid
     1004, access level `local`) within 120 s, and physics is checked again at that moment. Only one
     change can be held at a time, and the confirm must name the value and request number the panel
     showed, so a held change cannot be swapped after the person on site has looked at it;
   - **every change is announced** to on-call staff by the alarm plugin, and changes into the
     confirmation zone made behind the guard's back are restored, not adopted.
10. **One guard, many devices.** A **device profile** describes the machine: its names, its Modbus
    register map, the safe range and rules, high and/or low alarms, the budget and the confirmation zone.
    [`config/plasma.conf`](config/plasma.conf) (plasma freezer, registers 0..3, high alarm) and
    [`config/platelet.conf`](config/platelet.conf) (platelet incubator/agitator, 20-24 °C per the
    [UK Red Book 7.4.1](https://www.jpac.org.uk/guidelines/red-book/chapters/7/7-4/7-4-1/), registers
    10..13, alarms on both sides, an agitator that must keep running) run on the **same binaries**:
    `CONF=/data/legacyguard/config/platelet.conf sh run-qnx.sh`.
11. **Your own device on a real serial port.** A profile with `# sim: none`, a `# link:` line such as
    `serial:/dev/ser1:9600:8N1` and `modbus_address = 17` makes the guard talk to a real controller
    instead of the simulator; `run-qnx.sh` gives the port to the guard alone and refuses "unprotected" mode.
    Codelab [step 17](docs/CODELAB.md#17-revive-your-own-device-connect-real-hardware). *Tested on QNX 8.0
    with our simulator on a serial-style port; not yet tested with real hardware.*

## Where QNX is used (for reviewers)

| QNX feature | File | Function / line |
|---|---|---|
| Message-passing server: `name_attach()` registers `/dev/name/local/legacyguard` | `common/lg_ipc.c` | `lg_ipc_server_create()` |
| `MsgReceive()`, `_IO_CONNECT` handling, `_PULSE_CODE_DISCONNECT` pulses, `MsgReply()` | `common/lg_ipc.c` | `lg_ipc_receive()`, `lg_ipc_reply()` |
| Message-passing client: `name_open()` + `MsgSend()` (server inherits the client's priority) | `common/lg_ipc.c` | `lg_ipc_call()` |
| Privilege lockdown: `procmgr_ability(PROCMGR_ADN_NONROOT \| PROCMGR_AOP_DENY \| PROCMGR_AOP_LOCK \| PROCMGR_AID_EOL)` | `common/lg_common.c` | `lg_drop_privileges()` |
| Real-time `SCHED_FIFO` priorities: poll thread 30, request thread 20, agent 10 | `guard/lg_guard.c`, `common/lg_common.c` | `main()`, `lg_set_thread_priority()` |
| Priority-inheritance mutex around the device link | `guard/lg_guard.c` | `main()` (`PTHREAD_PRIO_INHERIT`) |
| Drift-free periodic polling with `clock_nanosleep(TIMER_ABSTIME)`, wake-up delay measured | `guard/lg_guard.c` | `poll_thread()` |
| Device-node permissions as the security boundary | `legacy/lg_legacy.c` | `open_pty()` |
| QNX build with `qcc`, `-lsocket` | `Makefile` | target `qnx` |
| Start-up and process inspection on the target (`slay`, `pidin`, `/dev/name/local`) | `scripts/run-qnx.sh` | |
| Caller identity from the kernel: `ConnectClientInfo(info.scoid, ...)` → `cred.euid` | `common/lg_ipc.c` | `lg_ipc_receive()` |
| Per-uid access table for agent and plugins (read / request / refused) | `guard/lg_guard.c` | `load_access()`, `handle()` |
| Plugin as a separate QNX process (message-passing client, own uid, abilities locked) | `plugins/lg_plugin_alarm.c` | `main()` |
| Security policy: types, `allow_attach`, `channel_connect`, root-only abilities | `config/legacyguard.secpol` | (compiled with `secpolcompile` by `mkqnximage`) |
| Processes started with security types (`on -T lg_guard_t ...`) | `scripts/run-qnx.sh` | |
| On-site panel: separate process, access level `local`, type `lg_panel_t`; confirms held changes | `panel/lg_panel.c`, `guard/lg_guard.c` | `main()`, `handle()` (`LG_REQ_LOCAL_CONFIRM`) |
| Change budget and confirmation zone | `guard/envelope.c` | `lg_env_check_budget()`, `lg_env_needs_confirm()` |
| Device profile: register map, names, unit, low alarms (one block read over QNX's serial link) | `guard/envelope.c`, `guard/lg_guard.c` | `lg_envelope_load()`, `poll_device()` |

The live dashboard shows the operating system it is running on (from `uname`), so the demo proves it
runs on QNX.

## Repository layout

```
common/   shared code: QNX message passing, privileges, Modbus RTU framing, device link
guard/    lg_guard (the guardian) and the safety envelope
agent/    lg_agent (untrusted network agent: web dashboard + JSON API)
legacy/   lg_legacy (simulated legacy controller: freezer, platelet incubator or pump)
web/      dashboard (single HTML file, no external dependencies)
plugins/  example plugin: lg_plugin_alarm (read-only alarm notifier)
panel/    lg_panel: the on-site confirmation panel (simulated button at the device)
          (plugins/ also holds lg_plugin_csv, the codelab exercise's reference solution)
config/   device profiles (plasma freezer, platelet incubator, vaccine fridge, red-cell fridge, water pump), access table, QNX security policy
scripts/  run on QNX, deploy, attack replay, host test, codelab challenge checker
tests/    unit tests (safety envelope, Modbus framing)
docs/     QNX setup guide, codelab (docs/codelab: mini-lab sources), academy (interactive companion)
```

## Build (QNX 8.0)

Prerequisites: QNX SDP 8.0 (free non-commercial licence: <https://qnx.com/getqnx>), installed on a
supported x86_64 host (Windows 11, Ubuntu 22.04/24.04 or RHEL 9).

```bash
git clone https://github.com/rajeevkumar-05/legacyguard.git && cd legacyguard
source ~/qnx800/qnxsdp-env.sh        # path depends on your SDP install
make                                  # builds 6 programs in build/qnx-x86_64/ with qcc: lg_guard, lg_agent,
                                      # lg_legacy, lg_plugin_alarm, lg_plugin_csv, lg_panel
```

For a 64-bit ARM target (e.g. Raspberry Pi): `make QNX_ARCH=aarch64le`.

## Run on QNX 8.0 (QEMU)

See [`docs/QNX_SETUP.md`](docs/QNX_SETUP.md) for creating the QEMU target. Then:

```bash
TARGET=root@<target-ip> ./scripts/deploy.sh        # copy binaries, dashboard, configs
ssh root@<target-ip> sh /data/legacyguard/scripts/run-qnx.sh            # guarded
ssh root@<target-ip> sh /data/legacyguard/scripts/run-qnx.sh unprotected # no guard (comparison)
```

Open the dashboard at `http://<target-ip>:8080/` (or the forwarded host port), or replay all attacks
from a shell with `scripts/attack-demo.sh <target-ip>:8080 <target-ip>:5020`.

On Windows 11 + WSL2, `scripts/wsl-up.sh` (run inside Ubuntu) boots the QEMU target, starts LegacyGuard
and forwards ports 8080 and 5020 so that `http://localhost:8080/` works in a Windows browser.
`scripts/wsl-up.sh down` stops it.

## Acceptance tests (check these yourself)

| # | Action | Expected result | On QNX 8.0 (QEMU) |
|---|---|---|---|
| 1 | Set -32 °C | **ACCEPTED** | verified Dec 12 |
| 2 | Remote tool sets **110 °C** | **REJECTED**: outside [-40, -25] °C, audited | verified Dec 12 |
| 3 | Remote compressor off | **REJECTED** | verified Dec 12 |
| 4 | Hacked agent opens the device link itself | **BLOCKED BY QNX**: Permission denied (agent uid 1002 vs. link owner 1001, mode 0600) | verified Dec 12 |
| 5 | Hacked agent opens a new network connection | **BLOCKED BY QNX**: `socket()` fails with "Operation not permitted" (all abilities denied and locked) | verified Dec 12 |
| 6 | An attacker on the device network sends 110 °C to the maintenance port :5020 (not through the agent) | The device accepts it; the guard **detects and restores** within one poll (250 ms) | verified Dec 12 |
| 7 | Same attack in `unprotected` mode | The freezer **warms past -25 °C** (time-accelerated) | verified Dec 12 (-29.2 → -23.9 °C in 8 s) |
| 8 | Kill `lg_guard` | Remote changes are refused; the device **keeps cooling** | verified Dec 12 ("guard unreachable: no change made (fail-safe)"; device holds ≈ -30 °C) |
| 9 | `pidin` on the target | Each process shows its **own uid and priority** | verified Dec 12 (guard 1001: threads 20/30 FIFO; agent 1002: 10 FIFO) |
| 10 | Read-only plugin asks to change the setpoint (`lg_plugin_alarm --try-write -31`) | **DENIED**: "has read-only access", audited | verified Dec 12 |
| 11 | A process with a uid not in `access.conf` (`--uid 1005`) | **DENIED**: "not in the access table"; the plugin exits. *On the secpol image the policy stops it earlier: the plugin type may not even switch uid* | verified Dec 12 with uid 1004, before 1004 became the on-site panel; not re-run with 1005 |
| 12 | A plugin crashes (`--crash-after-ms 1000`: a real SIGSEGV) | Plugin exits 139 ("Memory fault"); guard, agent and device unaffected; next change ACCEPTED | verified Dec 12 |
| 13 | *secpol image:* same plugin binary, plugin uid 1003, but **no plugin type** | Cannot reach the guard: connection refused by the policy | verified Dec 12 |
| 14 | *secpol image:* a fake `lg_guard` without the guard type | "cannot register IPC name 'legacyguard'" | verified Dec 12 |
| 15 | *secpol image:* a fake `lg_guard` with the plugin type | "cannot open device link: Operation not permitted" | verified Dec 12 |
| 16 | *secpol image:* attacks 4 and 5 | Still **BLOCKED BY QNX**, now refused by the policy ("Operation not permitted") | verified Dec 12 |
| 17 | `ls -l /proc/1` on the target | `----------` on every file (secure procfs) | verified Dec 12 |
| 18 | Stolen login asks for -27.5 °C (dashboard attack 6) | **PENDING**: "held until someone at the device confirms it"; nothing changes | verified Dec 12 |
| 19 | `sh panel-qnx.sh confirm` on the target | Applied after re-checking physics; audit `CONFIRM` | verified Dec 12 |
| 20 | A process with the agent's type and uid tries to confirm | **DENIED**: "needs on-site access" | verified Dec 12 |
| 21 | `panel-qnx.sh cancel`, or no confirmation within the timeout | Discarded; audit `CANCEL` / "not confirmed on site in time" | verified Dec 12 (timeout with a 5 s test copy of the profile) |
| 22 | Four small "safe" changes in a row (dashboard attack 7) | The 4th remote change **REJECTED** ("budget used up"); one SECURITY notice per minute at most | verified Dec 12 |
| 23 | Back door sets -26 °C (inside the range, but in the confirmation zone) | **Restored**, not adopted | verified Dec 12 |
| 24 | Platelet profile: 110 °C, 25 °C, 19 °C, agitator off | All **REJECTED** (range 20-24 °C; agitator must run) | verified Dec 12 |
| 25 | Platelet profile: back door sets 110 °C, then 18 °C | Both **restored** | verified Dec 12 |
| 26 | Platelet profile: cabinet below the low alarm limit | ALARM "below the alarm limit" | verified Dec 12 (test copy with a raised low limit) |
| 27 | Platelet profile, no guard: 110 °C | Obeyed; cabinet warms past 24 °C | verified Dec 12 |
| 28 | While a change is held, the stolen login asks for another one (swap attempt) | **REJECTED**: "already waiting for on-site confirmation" | verified Dec 13 |
| 29 | The confirm names a different value or an old request number | Refused: nothing applied (the panel and the guard both check) | verified Dec 13 |
| 30 | Pump profile (`config/pump.conf`, bar): 110 bar, a 1 bar step, pump off | All **REJECTED**, and every reason is in bar | verified Dec 13 |
| 31 | Pump profile: 4.3 bar, then the on-site panel; back door sets 8 bar | **PENDING**, then confirmed; the back door is **restored** to 4.3 bar | verified Dec 13 |
| 32 | Pump profile, no guard: 110 bar | Obeyed; line pressure rises past the 6 bar alarm | verified Dec 13 |
| 33 | Codelab challenge checker on a correct greenhouse profile (L/min), a wrong one, one with a typo | 16/16 PASS; 9 FAIL; guard refuses to start and the checker names the line | verified Dec 13 (our profile is not in the repository) |

Unit tests: `make host-test` on a Linux host (64 checks: 51 safety envelope, change budget, confirmation zone, device profiles, units and Modbus address; 13 Modbus framing and serial-port settings; verified Dec 14 with GCC 13.3, no warnings). The envelope tests also run on the QNX target (compiled with `qcc`).

## Testing on a non-QNX host (development only)

`make host` builds a **test-only** variant for Linux, where a Unix-socket shim replaces QNX message passing
and no QNX abilities exist. It is used to test the logic before deploying. **It is not the submission.**
The submission is the QNX build above.

## Honest limitations

- The legacy devices are **simulated**, with **time-accelerated** models. The pump and the codelab's
  greenhouse controller are **fictional** examples with illustrative numbers. The guardian is real code
  running on QNX 8.0.
- LegacyGuard speaks **Modbus RTU** only (function 03 reads, 06 writes, values in tenths). Devices with other
  protocols or encodings need their own adapter code.
- **Real serial ports are supported but not yet tested with real hardware** (codelab step 17): we tested the
  real-device path on QNX 8.0 with our simulator on a serial-style port, at Modbus address 17, 9600 baud, 8N1.
- In a real deployment, the cable between guard and device must be physically protected; a gateway cannot
  secure the legacy link by itself
   (Menth et al., ARES 2026; the authors' PDF link, https://atlas.cs.uni-tuebingen.de/~menth/papers/Menth26i.pdf, was unreachable when we checked on Dec 13 and 14).
- Timing measured under QEMU is indicative, not a hard real-time guarantee.
- Commands *inside* the envelope are allowed by design: the goal is physical safety, not blocking every change.
- This is a hackathon prototype, not a certified medical device.
- The security policy was generated by `secpolgenerate` from one exercised run and then reviewed by hand
  for the LegacyGuard types only; the rules for the base QNX system are the generated ones, unreviewed.
- **Root is trusted.** The security policy protects against non-root processes and other types; a root
  login can still start a process as `lg_guard_t`. Images built by `mkqnximage` ship users whose password
  equals their name (including `root`) and an sshd that permits root logins (QNX `mkqnximage` docs): a real
  deployment must change these and should start LegacyGuard from the boot script, not a root shell.
- **Stolen-credential defences are limits, not detection of intent.** The budget counts all remote
  changes together, not per person (the dashboard has no user accounts yet); the confirmation zone covers
  the upper limit only; the on-site panel is simulated by a program on the target.
- **Device profiles** cover devices with one controlled value, one part that must keep running and one
  measured value. Devices with several independent setpoints need the next step (rules per register).
- Plugins are trusted to be *what their uid and type say*; the access table and policy decide what they
  may do, not whether their code is correct. A `request` plugin can still make any change the safety
  envelope allows.

## Licence

MIT. See [`LICENSE`](LICENSE).
