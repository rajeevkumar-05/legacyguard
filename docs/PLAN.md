# LegacyGuard: build plan

**Hackathon:** QNX Global Hackathon 2026 (Devpost)
**Category:** Robotics & Medical
**Deadline:** Dec 15, 2026, 2:00 PM ET (Dec 16, 12:30 AM IST). **Target: submit by Dec 15, 12:00 PM ET.**
**Bonus entry:** Best Codelab/Tutorial (a codelab built from this project)

## 1. The problem (all sourced)

- In early November 2026, attackers changed the setpoints of blood-plasma freezers at three sites of
  France's national blood service (EFS) from -30 °C to 110 °C. They got in through a refrigeration
  contractor's remote-monitoring software. Staff noticed the temperatures rising overnight, and no
  blood was lost.
  ([BleepingComputer](https://www.bleepingcomputer.com/news/security/cyberattack-disrupts-blood-storage-refrigeration-systems-in-france/),
  [Infosecurity Magazine](https://www.infosecurity-magazine.com/news/france-blood-service-cyberattack/))
- 1 in 5 connected medical devices run unsupported operating systems
  ([TechTarget / Armis](https://www.techtarget.com/healthtechsecurity/news/366594354/1-in-5-Connected-Medical-Devices-Run-On-Unsupported-Operating-Systems)).
- Legacy industrial protocols such as Modbus have no authentication, integrity or confidentiality
  ([Help Net Security on CISA guidance](https://www.helpnetsecurity.com/2026/02/13/cisa-secure-ot-communication-protocols/)).
- Fresh frozen plasma must be stored at a core temperature of -25 °C or below
  ([UK Blood Transfusion Services guidelines](https://www.jpac.org.uk/guidelines/red-book/chapters/7/7-5/7-5-1/)).

**Insight:** the freezer obeyed a network command that was physically absurd. A firewall would have
let it through, because it came from an *allowed* tool. What's missing is something that understands
what the device is *for*.

## 2. The solution

LegacyGuard is a QNX-based guardian that sits between a legacy device and the network:

1. **The network can only *request*.** The remote agent runs with no privileges.
2. **Only the guard can *act*.** It is the only process that can open the device link, and it checks
   every command against a physical safety envelope (range, step size, rate).
3. **The guard watches the device on its own.** It polls the device, raises a local alarm if the
   temperature drifts, and detects and restores out-of-band setpoint tampering.
4. **Everything is audited.**

Even if attackers fully take over the network-facing agent, QNX's process isolation, file
permissions and locked-down abilities stop them from touching the device.

## 3. Architecture (everything runs on the laptop, QNX 8.0 on QEMU)

**Target:** QNX 8.0 x86_64 on **QEMU**, run inside **WSL2 (Ubuntu)** on the Windows 11 laptop. The rules
ask for "hardware or QEMU", so we use QEMU rather than VirtualBox.

```
 Windows 11 laptop
 ┌──────────────────────────────────────────────────────────────────────┐
 │  Browser: dashboard + "attack replay" buttons                        │
 │        │ HTTP :8080                                                  │
 │  ┌─────▼──────────────────── QNX 8.0 on QEMU (x86_64, in WSL2) ────┐ │
 │  │  lg_agent   (uid 1002, ALL abilities dropped+locked, prio 10)   │ │
 │  │        │ QNX message passing (name_open / MsgSend)              │ │
 │  │  lg_guard   (uid 1001, abilities dropped+locked, prio 30/20)    │ │
 │  │    · safety envelope   · device poller + alarm                  │ │
 │  │    · tamper restore    · audit log                              │ │
 │  │        │ serial link (pty, mode 0600, owner = guard ONLY)       │ │
 │  │  lg_legacy  simulated legacy freezer controller                 │ │
 │  │             Modbus RTU slave, no authentication, thermal model  │ │
 │  └─────────────────────────────────────────────────────────────────┘ │
 └──────────────────────────────────────────────────────────────────────┘
```

| Process | Role | QNX features it shows |
|---|---|---|
| `lg_legacy` | Simulates an old, unpatchable freezer controller with a serial Modbus RTU link and **no security** | Resource-level permissions on the serial device |
| `lg_guard` | The only process allowed to talk to the device; enforces the safety envelope | Message-passing server, real-time priority threads, priority-inheriting mutex, abilities dropped and locked |
| `lg_agent` | Network-facing web API and dashboard, treated as **untrusted** | Runs as a separate unprivileged uid with all abilities denied and locked; lower priority |

`make` builds for **QNX 8.0 with `qcc`** by default. A separate `make host-test` target builds a
test-only Linux variant (a socket shim replaces QNX message passing) so the logic can be tested before
QNX is installed. **The submission runs on QNX 8.0.**

## 4. Demo script (target: under 3 minutes)

1. Normal operation: set -30 °C → -32 °C → **accepted**.
2. **Replay the November 2026 attack:** "set 110 °C" → **REJECTED**, audited, and the freezer stays cold.
3. **Assume the agent is fully hacked:** it tries to write to the device directly → **permission denied by QNX**.
4. **Out-of-band tampering:** the device's setpoint changes behind the guard's back → **detected and restored**.
5. **Contrast:** the same attack with no LegacyGuard → the freezer obeys and warms up (live graph), alarm.

## 5. Schedule

| Day | Claude | You | Checkpoint |
|---|---|---|---|
| **Dec 12** | Code for all 3 processes + dashboard, tested on Linux | QNX licence → Software Center → SDP 8.0; enable WSL2 + Ubuntu | Code runs end to end on Linux |
| **Dec 13** | QNX build fixes, QEMU image script, security policy | Create the QNX QEMU image, build, run, report errors | **LegacyGuard runs on QNX 8.0 (QEMU)** |
| **Dec 14** | README, architecture doc, demo polish, codelab draft | Record the demo video (evening) | Feature freeze tonight |
| **Dec 15** | Devpost write-up, codelab final | Upload the video, publish the repo, **submit by 12 PM ET** | Submitted |

## 6. Scope

- **MUST:** the 3 processes, the safety envelope, audit, alarm, dashboard, attack replay, running on QNX, README, video
- **SHOULD:** tamper detect + restore, timing stats on the dashboard, QNX security policy (secpol) file, codelab
- **COULD:** supervisor that restarts the agent, a Windows-side legacy device over a virtual serial port
- **WON'T:** real hardware, real Modbus TCP gateways, multiple devices

## 7. Submission checklist (from the official rules)

- [ ] Public GitHub repo with all source, assets, build and run instructions
- [ ] Open-source licence file at the repo root (MIT)
- [ ] Proof that it genuinely builds and runs on QNX 8.0: QNX APIs in the code, QNX build, security
      policy, image script, plus screenshots/logs from QNX
- [ ] Build/run instructions stating the **QNX version (8.0), target (QEMU x86_64) and toolchain (qcc)**
- [ ] Text description with a table pointing to the files and functions that use QNX
- [ ] Demo video **under 3 minutes**, on YouTube, public, running on QNX, **no copyrighted music or third-party trademarks**
- [ ] Category: Robotics & Medical
- [ ] Codelab URL (bonus prize field)

## 8. Risks

| Risk | Backup plan |
|---|---|
| QEMU in WSL2 is slow or won't start | Try without hardware acceleration; ask in the QNX community; last resort: run on the Pi 5 (hardware) |
| pty not available in the QNX image | The link also supports a FIFO pair (`fifo:` mode) |
| Ability/uid calls behave differently on QNX | Fix them from your error output; the design doesn't depend on any single call |
| Running out of time | Drop COULD items, then the codelab. MUST items are protected |

## 9. Honest limits (we say these in the write-up too)

- The legacy device is **simulated**. The guardian is real QNX code on real QNX 8.0.
- The link between the guard and the device must be physically protected in a real deployment
  (this weakness is documented: [Tübingen](https://atlas.cs.uni-tuebingen.de/~menth/papers/Menth26i.pdf)).
- Timing measured in a VM is indicative only.
- Commercial security gateways exist. Our difference is **physics-aware command checking on a safety RTOS**.
