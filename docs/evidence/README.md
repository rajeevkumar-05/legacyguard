# Evidence: LegacyGuard builds for and runs on QNX 8.0

Captured on **Dec 12, 2026** (UTC times in each file) on a Windows 11 laptop: QNX SDP 8.0.5 in WSL2
Ubuntu 24.04, target **QNX 8.0 x86_64 on QEMU** (KVM), image built with `mkqnximage`
(`--secpol=secure --policy=config/legacyguard.secpol`, secure procfs on). The text files are unedited
command output; each command is shown on a `$` line before its output.

## Terminal transcripts

| File | What it shows | Where in the code |
|---|---|---|
| [01-build-qcc.txt](01-build-qcc.txt) | `qcc -V` targets; `make` compiling all four programs with `qcc -Vgcc_ntox86_64`; `file` showing QNX binaries (`interpreter /usr/lib/ldqnx-64.so.2`) | `Makefile` (target `qnx`) |
| [02-qnx-runtime.txt](02-qnx-runtime.txt) | `uname -a` = `QNX legacyguard 8.0.0 ... x86_64`; compiled security policy in `/proc/boot/secpol.bin`; `pidin`: each process its own uid (guard 1001, agent 1002, plugin 1003), guard poll thread at priority **30 FIFO**; security types `lg_guard_t`, `lg_agent_t`, `lg_plugin_alarm_t`; device link `crw------- user1`; the guard's name `/dev/name/local/legacyguard`; `access.conf`; secure procfs (`/proc/1` files `----------`); start-up logs ("all QNX abilities denied and locked") | `scripts/run-qnx.sh`, `common/lg_common.c` `lg_drop_privileges()`, `common/lg_ipc.c` `lg_ipc_server_create()`, `guard/lg_guard.c` `main()` |
| [03-attacks.txt](03-attacks.txt) | Attack replay: -32 °C **ACCEPTED**; 110 °C **REJECTED**; compressor off **REJECTED**; hacked agent opens device link **BLOCKED BY QNX**; hacked agent opens a socket **BLOCKED BY QNX**; maintenance-port bypass → audit `TAMPER ... restored` | `guard/envelope.c`, `guard/lg_guard.c` `handle()` and `poll_device()`, `agent/lg_agent.c` |
| [04-plugins-secpol.txt](04-plugins-secpol.txt) | Read-only plugin's write **DENIED** (uid from the kernel); plugin type cannot switch to another uid; plugin crash (real SIGSEGV, exit 139) leaves guard, agent and device running; same binary and uid but no security type cannot reach the guard; fake guards cannot register the name or open the device link | `common/lg_ipc.c` (`ConnectClientInfo`), `guard/lg_guard.c` `load_access()`/`handle()`, `plugins/lg_plugin_alarm.c`, `config/legacyguard.secpol` |
| [05-unprotected-failsafe.txt](05-unprotected-failsafe.txt) | Without LegacyGuard the same 110 °C command is obeyed and the freezer warms from -29.1 °C past -25 °C to -23.9 °C in 8 s (time-accelerated model); with the guard killed, remote changes are refused ("fail-safe") and the device keeps holding about -30 °C | `scripts/run-qnx.sh unprotected`, `agent/lg_agent.c` |
| [06-stolen-credentials-and-profiles.txt](06-stolen-credentials-and-profiles.txt) | Unit tests on the target; a stolen login's request near the limit is **PENDING** until the on-site panel confirms it; an agent-type process cannot confirm; a back-door change into the confirmation zone is restored; the 4th small "safe" change is refused (budget); on-call notifications; the **platelet incubator** profile on the same binaries (registers 10..13): 110/25/19 °C and agitator-off rejected, back-door 110 °C and 18 °C restored | `guard/lg_guard.c` `handle()`, `guard/envelope.c`, `panel/lg_panel.c`, `config/platelet.conf` |
| [07-codelab-walkthrough.txt](07-codelab-walkthrough.txt) | Every codelab command run as a reader would, on the hardened and the plain image, output compared with the codelab: 65 of 67 checks pass; the 2 misses (a tab vs a space in `qcc -V`, and an outdated accept reason in step 15, since corrected) are explained at the top. Includes the step 4 and step 11 exercises | `docs/CODELAB.md` |
| [08-real-device-path.txt](08-real-device-path.txt) | The real-device path (codelab step 17) with our simulator standing in for a real controller on a serial-style port at Modbus address 17, 9600 8N1: no simulator started, port given to the guard alone (plain image) or protected by the policy (secured image), reading and changes through the guard, 110 rejected, hacked agent blocked, unprotected mode and ambiguous profiles refused, wrong address detected. Not real hardware | `common/lg_link.c`, `scripts/run-qnx.sh` |

## Dashboard screenshots (Windows browser → `http://localhost:8080/` → QNX target)

| File | What it shows |
|---|---|
| [10-dashboard-guarded-on-qnx.jpg](10-dashboard-guarded-on-qnx.jpg) | Header "GUARDED BY LEGACYGUARD" and "RUNNING ON QNX 8.0.0 X86PC" (from `uname` on the target); live temperature near -30 °C; attacks 1-7 |
| [11-attack-110C-rejected.jpg](11-attack-110C-rejected.jpg) | Attack 1 (110 °C): **REJECTED**, outside [-40, -25] °C |
| [12-hacked-agent-blocked-by-qnx.jpg](12-hacked-agent-blocked-by-qnx.jpg) | Attack 3: **BLOCKED BY QNX**, agent uid 1002 cannot open the device link ("Operation not permitted") |
| [13-maintenance-bypass-detected-restored.jpg](13-maintenance-bypass-detected-restored.jpg) | Attack 4: the device accepts 110 °C on its unauthenticated port; the guard restores it (tamper restores = 1) |
| [14-agent-socket-blocked-and-plugins.jpg](14-agent-socket-blocked-and-plugins.jpg) | Attack 5: **BLOCKED BY QNX**, the agent's `socket()` is refused |
| [15-unprotected-same-attack-warms.jpg](15-unprotected-same-attack-warms.jpg) | Same attack with no guard: **WRITTEN**, setpoint 110 °C, -21.2 °C and rising, "Unsafe temperature: nothing is watching"; envelope "none", flow "no guard" |
| [16-stolen-login-held-for-onsite-confirm.jpg](16-stolen-login-held-for-onsite-confirm.jpg) | Attack 6 (valid login, -27.5 °C): **PENDING**, "nothing has been changed", waiting for `lg_panel confirm -27.5`; on-call notified |
| [17-stolen-login-budget-used-up.jpg](17-stolen-login-budget-used-up.jpg) | Attack 7 (small "safe" changes in a row): 3 accepted, the next **REJECTED** ("budget used up"); budget bar full; "possible misuse of valid credentials" sent to on-call |
| [18-platelet-profile-same-binaries.jpg](18-platelet-profile-same-binaries.jpg) | The same binaries with `config/platelet.conf`: dashboard relabelled ("Platelet incubator / agitator", 20.0 ... 24.0 °C, alarm below/above); "agitator off" **REJECTED** |

Screenshots 10-18 were retaken on Dec 13 with the `option-c` dashboard; the stolen-login defences card is shown in 16-17.

## Notes

- The legacy freezer is **simulated** (time-accelerated thermal model); LegacyGuard itself is real code
  running on QNX 8.0.
- Timing under QEMU is indicative only. `pidin` shows the guard's request thread at the priority of
  the client it is serving (QNX message passing lends the client's priority), so it often reads 10.
- Screenshots were taken with a browser viewport of 1280×900 and saved at reduced size.
