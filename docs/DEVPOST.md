# Devpost submission text (draft: paste section by section)

**Project name:** LegacyGuard
**Tagline:** Physics-aware protection for devices that can't protect themselves
**Elevator pitch (200 max):** Lets legacy devices stay online instead of being cut off: a QNX 8 guard rejects physically unsafe commands, contains hacked processes, and holds risky changes for on-site confirmation.
**Category:** Robotics & Medical
**Repository:** https://github.com/rajeevkumar-05/legacyguard
**Video:** _(paste the public YouTube link)_
**Codelab (Best Codelab/Tutorial):** https://github.com/rajeevkumar-05/legacyguard/blob/main/docs/CODELAB.md
**Interactive companion (LegacyGuard Academy):** `docs/academy/index.html` _(paste its hosted link once it has one)_

---

## Inspiration

In November 2026, attackers changed the setpoints of blood-plasma freezers at three sites of France's
national blood service from -30 °C to +110 °C, through a refrigeration contractor's remote-monitoring
software ([BleepingComputer](https://www.bleepingcomputer.com/news/security/cyberattack-disrupts-blood-storage-refrigeration-systems-in-france/),
[Infosecurity Magazine](https://www.infosecurity-magazine.com/news/france-blood-service-cyberattack/)).
Fresh frozen plasma must be stored at -25 °C or colder
([UK Red Book 7.5.1](https://www.jpac.org.uk/guidelines/red-book/chapters/7/7-5/7-5-1/)). The freezers
obeyed a physically absurd command because it came from a trusted tool, and nothing between the network
and the device knew what the device was *for*.

Such devices are hard to fix: 1 in 5 connected medical devices run unsupported operating systems
([TechTarget, Armis data](https://www.techtarget.com/healthtechsecurity/news/366594354/1-in-5-Connected-Medical-Devices-Run-On-Unsupported-Operating-Systems)),
and legacy protocols such as Modbus have no authentication
([Help Net Security on CISA guidance](https://www.helpnetsecurity.com/2026/02/13/cisa-secure-ot-communication-protocols/)).
Replacing working equipment just to secure it is expensive and adds to electronic waste. The other way
out, unplugging it from the network, costs remote monitoring, alarms and remote adjustment. We wanted to
protect it where it stands, and keep it connected.

## What it does

LegacyGuard is a QNX 8.0 guardian that sits between an old controller and the network.
**The network can only request; only LegacyGuard can act, and only if the change is physically safe.**

**The device stays connected instead of being cut off.** It keeps its network link and keeps working;
only commands that are physically unsafe, over the change budget or from the wrong process are stopped.
In the demo the freezer stays online through every attack; with the guard turned off, the same attacks
warm it past -25 °C.

- **Physics-aware checks:** every command is tested against the device's safety envelope (range, step,
  rate, no remote compressor-off). 110 °C is rejected whoever sends it.
- **Independent watchdog:** a real-time thread polls the device 4 times a second, raises local alarms,
  and restores changes made behind its back (e.g. through a forgotten maintenance port).
- **Contains a hacked network side:** the web agent runs as its own uid with every QNX ability dropped
  and locked; even fully compromised it cannot open the device link or new network connections.
- **Resists stolen credentials:** a daily change budget, and changes near the limit held until someone
  at the device confirms that exact value on an on-site panel. Every change is announced to on-call staff.
- **Plugins without new risk:** extra features run as separate processes; the guard learns each caller's
  uid from the QNX kernel and grants read-only or request access.
- **One guard, many devices:** a device profile describes the machine. The same binaries protect a plasma
  freezer, a platelet incubator/agitator (20-24 °C, [UK Red Book 7.4.1](https://www.jpac.org.uk/guidelines/red-book/chapters/7/7-4/7-4-1/))
  and a (fictional) water pump in bar: only the profile changes. For a real old controller, the profile
  also names its serial port and Modbus address (`# link: serial:/dev/ser1:9600:8N1`); this path is tested
  on QNX with our simulator on a serial-style port, not yet with real hardware.
- **A codelab that teaches the method, not just the app:** 8 levels from "can this old device be saved
  in software?" through QNX message passing (readers write their own server and client) to security
  policies; checks with hidden answers in every level; a final challenge, a greenhouse controller
  protected from its spec sheet alone, that a script tests on QNX; and a last step for connecting your own
  device on a real serial port. An interactive companion page adds
  quizzes, progress badges and browser labs, each clearly marked as a simulation.
- **Fail-safe and audited:** the guard is never in the cooling loop; if it stops, the device keeps
  cooling and remote changes are refused. Every decision is logged.

## How we built it

- **QNX version:** QNX SDP 8.0.5; target reports QNX 8.0.0
- **Target:** QNX 8.0 x86_64 on **QEMU** (KVM), image built with `mkqnximage`
  (`--secpol=secure`, secure procfs), running inside WSL2 Ubuntu 24.04 on a Windows 11 laptop
- **Toolchain:** `qcc -Vgcc_ntox86_64` (GCC 12.2.0), C11
- Five processes (guard, untrusted web agent, alarm plugin, read-only CSV-export plugin, simulated legacy
  controller) plus an on-site panel tool, talking by QNX message passing; dashboard served by the agent.

**Where QNX is used (files and functions for reviewers):**

| QNX feature | File | Function |
|---|---|---|
| Message-passing server and client (`name_attach`, `MsgReceive`, `MsgReply`, `name_open`, `MsgSend`) | `common/lg_ipc.c` | `lg_ipc_server_create()`, `lg_ipc_receive()`, `lg_ipc_call()` |
| Caller identity from the kernel (`ConnectClientInfo`) | `common/lg_ipc.c` | `lg_ipc_receive()` |
| Abilities denied and locked (`procmgr_ability`) | `common/lg_common.c` | `lg_drop_privileges()` |
| `SCHED_FIFO` priorities, priority-inheritance mutex, `clock_nanosleep(TIMER_ABSTIME)` | `guard/lg_guard.c` | `main()`, `poll_thread()` |
| Security policy (types, `allow_attach`, `channel_connect`) | `config/legacyguard.secpol` | compiled by `mkqnximage` |
| Processes started with security types (`on -T`) | `scripts/run-qnx.sh` | |

**Proof it runs on QNX 8.0:** `docs/evidence/` holds unedited terminal transcripts from the target
(`qcc` build, `uname`, `pidin`, every attack, plugins and policy tests) and dashboard screenshots. The
full regression (48 checks) and all 64 unit checks pass.

## Challenges we ran into

- QNX SDP 8.0.5 does not support Ubuntu 26.04 as a host; we moved to Ubuntu 24.04.
- QNX taught us something: once the agent had dropped its abilities, it could not even open a socket. We
  kept that and moved the maintenance-port attack outside the agent, where a real attacker would be.
- The generated security policy recorded what our *attack demos* did; we had to remove those rules by
  hand, or the policy would have allowed the attacks.
- Our own security review found that a held change could be swapped after the operator had looked at it;
  we fixed it so a confirmation names the exact value and request number.

## Accomplishments that we're proud of

- A working, non-trivial system on real QNX 8.0, with a security policy, tested end to end.
- Protection that does not depend on trusting credentials: physics first, then budget and on-site
  confirmation.
- One guard for different devices, by profile: temperature or pressure.
- A codelab whose every command and output we ran on QNX 8.0, ending in a challenge with an automatic
  checker and no published solution.

## What we learned

QNX's process model, message passing with kernel-reported identity, abilities, and security policies, and
that a generated policy must be reviewed, not trusted.

## What's next

LegacyGuard is a working prototype, not yet a deployable product. Next steps: a physical guard box
wired to real device models; an independent temperature sensor (today the guard trusts the device's own
reading); user accounts and HTTPS for the dashboard; per-register rules for devices with several
setpoints; more legacy protocols; and the safety and security certification a medical installation needs.

## How judges can run it

The repository is public and MIT-licensed, free to use without restriction. Building needs QNX SDP 8.0,
which is free for non-commercial use (https://qnx.software/en/developers/get-started/qnx-everywhere).
Step-by-step setup on Windows 11 (WSL2 + QEMU): `docs/QNX_SETUP.md`; one-command start:
`scripts/wsl-up.sh`. The project was created during the Submission Period (Nov 2 - Dec 15, 2026).

## Honest limits

The legacy device is simulated with a time-accelerated thermal model; timing measured in a VM is
indicative only; the plasma freezer and platelet incubator profiles follow
real storage rules, but the pump is fictional; only Modbus RTU is supported; real serial ports are supported but not yet tested with real hardware; the demo image keeps `mkqnximage`'s default passwords; root is trusted.

## Built with

QNX SDP 8.0, QNX OS 8.0, qcc, C, mkqnximage, QEMU, WSL2, Modbus RTU, HTML/JavaScript

## AI assistance

_(The official rules (checked Dec 13) do not require disclosing AI tools. They do require the Submission
to be your original work product, the result of your ideas and creativity, and solely owned by you, and
winners' "role in the creation of the Submission" is verified. Being open is the safer choice (our
opinion). Suggested line, edit or delete as you decide:)_

LegacyGuard's idea, scope and design decisions are ours (the team); we built it with an AI coding assistant
(Anthropic's Claude), and every part was compiled with `qcc` and tested on QNX 8.0.
