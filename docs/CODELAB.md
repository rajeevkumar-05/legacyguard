# Codelab: Build a physics-aware safety guard for legacy devices on QNX 8.0

**What you'll build:** a small QNX 8.0 system that stands between an old, unpatchable freezer
controller and the network. The network can only *request* changes; a guard process checks each one
against physical limits before it reaches the device, watches the device on a real-time thread, and
undoes tampering. Then you harden it with QNX's own security features.

![The finished dashboard, running on QNX 8.0](evidence/10-dashboard-guarded-on-qnx.jpg)

**What you'll learn**

- Building with `qcc` and running on a QNX 8.0 virtual machine (QEMU) from Windows 11 via WSL2
- QNX **message passing** from scratch (`name_attach`, `MsgReceive`, `MsgReply`, `name_open`, `MsgSend`)
- Learning **who is calling** from the kernel (`ConnectClientInfo`)
- Real-time scheduling: `SCHED_FIFO` priorities, priority inheritance, drift-free periodic polling
- **Least privilege**: separate uids, device-node permissions, `procmgr_ability()` deny + lock
- **Plugins** as isolated processes
- Defending against someone with **valid** credentials (change budget, on-site confirmation)
- Describing any similar legacy device with a **device profile**
- **Security policies** (secpol): generating, reviewing and enforcing one

**What you need**

- Windows 11 on an x86-64 PC with hardware virtualisation (on a native Ubuntu 22.04/24.04 PC, skip
  step 2.2 and open the dashboard in your Linux browser; the rest is the same)
- A free QNX non-commercial licence (step 2)
- Basic C and shell. No QNX experience needed.

**How long** *(our estimates)*: setup 45-90 min, mostly downloads. Then either:

- **Fast path, about 30 min after all of step 2:** steps 3 (hello), 4 (message passing from scratch),
  15 (run and attack LegacyGuard). You will have written and run your own QNX server and client, and
  seen the guard work. Ignore the references to later steps.
- **Full path, about 3 h:** every step, including the security policy.

Every command and output below was run on QNX SDP 8.0.5 and a QNX 8.0 QEMU target on Dec 12-13, 2026.
If something goes wrong, see [step 17: Troubleshooting](#17-troubleshooting).

**Get the code.** Everything this codelab refers to is in one public repository:
<https://github.com/rajeevkumar-05/legacyguard> (MIT licence). You will clone it in step 2. File names
in this codelab (such as `guard/lg_guard.c`) are relative to that folder, and the links open the files
on GitHub. The unedited outputs of our runs are in [`docs/evidence/`](evidence/).

**Where to type each command.** You will use three shells. Every code block starts with a comment
saying which one:

- `# Windows PowerShell`: only in step 2.2.
- `# Ubuntu (WSL)`: your Linux shell on the PC. Open it with `wsl -d Ubuntu-24.04` in PowerShell.
- `# QNX target`: the QNX 8.0 system in the virtual machine. From Ubuntu, `ssh root@<target-ip>` takes
  you there; `exit` brings you back. `<target-ip>` is the address you note down in step 2.6.

**The dashboard** (step 2.7) is the web page LegacyGuard serves. Its "Attack replay" card has buttons
numbered 1 to 7; later steps refer to them as "attack 1" and so on. Changes must be 5 s apart and only 3
remote changes are allowed per run (steps 8 and 12 explain why): if you see "too soon" or "budget used
up" while exploring, restart LegacyGuard (`# QNX target`: `sh /data/legacyguard/scripts/run-qnx.sh`).

---

## 1. Why this exists (5 min)

In November 2026, attackers changed blood-plasma freezer setpoints at three sites of a national blood
service from -30 °C to 110 °C, through a contractor's remote-monitoring software
([BleepingComputer](https://www.bleepingcomputer.com/news/security/cyberattack-disrupts-blood-storage-refrigeration-systems-in-france/)).
Fresh frozen plasma must be kept at -25 °C or colder
([UK Red Book 7.5.1](https://www.jpac.org.uk/guidelines/red-book/chapters/7/7-5/7-5-1/)).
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

(*uid* = the Unix user id a process runs as; *abilities* = QNX's fine-grained privileges, step 10;
*prio* = real-time priority, step 9.) The guard talks to the device over **Modbus**, a simple 1970s
industrial protocol: read or write numbered registers, no login.

Why QNX? Three things we use directly: each part is a separate **process** in a microkernel OS, so
a crash or compromise stays contained; **message passing** is the OS's native way for processes to
talk, and the kernel tells the server who the sender is; and **real-time priorities** let the safety
checks run on time no matter what the network side is doing.

**Check your understanding:** why would a firewall not have stopped the November attack? *(It came from
a tool the freezer was supposed to trust. Only something that knows the safe range could refuse it.)*

## 2. Set up QNX SDP 8.0 and a QEMU target (45-90 min, mostly downloads)

The full guide with screenshots-in-words is [`docs/QNX_SETUP.md`](QNX_SETUP.md); here is everything
you type, in order.

**2.1 Free licence (browser).** Open <https://www.qnx.com/products/everywhere/>, create a myQNX account,
come back to that page logged in, accept the QNX Development License Agreement and **Submit**. In the
myQNX License Manager (<https://www.qnx.com/account/dashboard/>): **Accept License**, then
**Click to deploy to user/s → Deploy**, enter your own email, **Save**. Download **QNX Software Center for
Linux hosts** (`qnx-setup-<version>-linux.run`) from <https://www.qnx.com/download/group.html?programid=29178>
and save it in your Windows **Downloads** folder.

**2.2 Ubuntu 24.04 in WSL2 (PowerShell).** QNX SDP 8.0.5 supports Ubuntu 24.04 and 22.04 as hosts, not
newer versions ([release notes](https://www.qnx.com/developers/docs/relnotes8.0/com.qnx.doc.release_notes/topic/8.0.5_prod_release_notes/8.0.5_rn.html)).

```powershell
# Windows PowerShell (it may ask for administrator permission or a restart)
wsl --install -d Ubuntu-24.04        # create a Linux user and password when asked
```

From now on, open Ubuntu with `wsl -d Ubuntu-24.04` in PowerShell (or "Ubuntu 24.04" in the Start menu).

**2.3 Packages (Ubuntu).** From QNX's WSL2 guide (<https://qnx.software/en/blog/2026/using-qnx-sdp-with-wsl2-on-windows>):

```bash
# Ubuntu (WSL)
sudo apt update && sudo apt install -y default-jre libswt-gtk-4-java qemu-system-x86 bridge-utils net-tools libvirt-clients libvirt-daemon-system git
sudo usermod -aG kvm $USER           # then type exit, and run wsl -d Ubuntu-24.04 again
ls -l /dev/kvm                       # must exist: hardware acceleration for the virtual machine
```

**2.4 QNX SDP 8.0.5 (Ubuntu).**

```bash
# Ubuntu (WSL)
cp /mnt/c/Users/<windows-user>/Downloads/qnx-setup-*-linux.run ~ && cd ~ && chmod +x qnx-setup-*.run
./qnx-setup-*-linux.run              # q at (END), y to accept, Enter for the default path (~/qnx)
```

The installer puts the **Software Center** in `~/qnx` and opens its window on your Windows desktop
(WSLg, built into Windows 11's WSL, shows Linux windows). Log in with your myQNX account. Then:
**Add Installation...** → *QNX Software Development Platform 8.0* → **QNX Software Development Platform
8.0.5**, destination **`/home/<you>/qnx800`** (this is the SDP itself), keep all packages, install
(several GB). Ignore entries marked INACCESSIBLE: the free licence doesn't cover them.

**2.5 Get the code and build it.**

```bash
# Ubuntu (WSL)
git clone https://github.com/rajeevkumar-05/legacyguard.git ~/legacyguard && cd ~/legacyguard
source ~/qnx800/qnxsdp-env.sh        # puts qcc and mkqnximage on your PATH: do this in every new shell
make                                 # prints one qcc line per program
ls build/qnx-x86_64                  # lg_agent lg_guard lg_legacy lg_panel lg_plugin_alarm lg_plugin_csv
```

**2.6 Create and boot the QNX target (QEMU).**

```bash
# Ubuntu (WSL)
source ~/qnx800/qnxsdp-env.sh
ssh-keygen -q -t ed25519 -N '' -f ~/.ssh/id_ed25519          # skip if you already have a key
mkdir -p ~/qnx-target && cd ~/qnx-target
mkqnximage --type=qemu --arch=x86_64 --hostname=legacyguard --ssh-ident=$HOME/.ssh/id_ed25519.pub
~/qnx800/host/common/mkqnximage/qemu/check-net               # one time; asks for your Ubuntu password
setsid nohup mkqnximage --run=-h --noprompt >/tmp/lg-qemu-run.log 2>&1 < /dev/null &
sleep 50; tail -2 output/qemu.out                            # "Startup complete", then the QNX version
grep -o '192[0-9.]*' /var/lib/libvirt/dnsmasq/virbr0.status | tail -1    # the target's IP
```

What these do: `mkqnximage` builds a QNX 8.0 disk image for QEMU; `check-net` lets QEMU join `virbr0`,
the virtual network that libvirt creates inside Ubuntu; `--run=-h` boots it *headless* (no window: its
console goes to `output/qemu.out`). `virbr0`'s DHCP server (`dnsmasq`) gives the VM an address and logs
it in `virbr0.status`. **Write that address down: every `<target-ip>` below means it.** If `qemu.out` is
still empty, wait and repeat; if no address is printed, see step 17 (dnsmasq).

**2.7 Deploy LegacyGuard and open the dashboard.**

```bash
# Ubuntu (WSL)
cd ~/legacyguard
TARGET=root@<target-ip> ./scripts/deploy.sh                  # type yes to the host-key question once
./scripts/wsl-up.sh                                          # starts LegacyGuard and the port forwarding
```

Then open <http://localhost:8080/> in a Windows browser: that is the dashboard.

**Check your work:**

```bash
# Ubuntu (WSL)
qcc -V                         # lists "12.2.0,gcc_ntox86_64 (default)"
ssh root@<target-ip> uname -a  # QNX legacyguard 8.0.0 2026/06/05-16:26:03EDT x86pc x86_64
```

and <http://localhost:8080/> in a Windows browser shows "RUNNING ON QNX 8.0.0".

## 3. Your first QNX program (10 min)

Create a folder and the file (`# Ubuntu (WSL)`: `mkdir -p ~/codelab && cd ~/codelab && nano hello.c`,
paste, save with Ctrl+O, Enter, Ctrl+X):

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
# Ubuntu (WSL)
qcc -Vgcc_ntox86_64 -o hello hello.c
scp hello root@<target-ip>:/data/hello     # /data is the target's writable disk
ssh root@<target-ip> /data/hello
```

`qcc` is QNX's compiler driver; `-Vgcc_ntox86_64` picks GCC for QNX ("nto") on x86-64.

**Check your work:** the last command prints `Hello from QNX 8.0.0 on x86pc`, and `file hello` on your
PC shows `interpreter /usr/lib/ldqnx-64.so.2` (a QNX binary, not a Linux one).

## 4. QNX message passing from scratch (20 min)

Before reading LegacyGuard's code, write the pattern yourself: a **server** that registers a name and
answers messages, and a **client** that finds it and sends one. The two files are in
[`docs/codelab/mp/`](codelab/mp/): [`mp_server.c`](codelab/mp/mp_server.c) and
[`mp_client.c`](codelab/mp/mp_client.c) (about 60 lines each, with comments).

Five QNX words first:

- **channel** (`chid`): where a server receives messages; `name_attach()` creates one and gives it a name.
- **connection** (`coid`): a client's handle to a channel, from `name_open()`.
- **receive id** (`rcvid`): which blocked client a message came from, so the server knows whom to reply to.
- **pulse**: a tiny one-way message from the kernel or another process (it arrives with `rcvid == 0`),
  e.g. "a client disconnected". `scoid` identifies that connection on the server side.
- **`_IO_CONNECT`**: the message `name_open()` sends first; the server simply says OK.

Also: `pidin` is QNX's `ps`, and `slay <name>` stops a program by name.

The heart of the server (`msg` is a union, so one buffer can hold a pulse, a connect message or ours;
our message type is `#define MSG_ADD 0x4100`):

```c
name_attach_t *att = name_attach(NULL, "codelab_counter", 0);   /* -> /dev/name/local/codelab_counter */
for (;;) {
    int rcvid = MsgReceive(att->chid, &msg, sizeof msg, &info);  /* wait; the sender is now blocked */
    if (rcvid == 0) { ... a pulse, e.g. a client disconnected ... continue; }
    if (msg.type == _IO_CONNECT) { MsgReply(rcvid, EOK, NULL, 0); continue; }  /* from name_open() */
    ConnectClientInfo(info.scoid, &ci, 0);                       /* who sent it? ask the kernel */
    total += msg.add.amount;
    MsgReply(rcvid, EOK, &rep, sizeof rep);                      /* unblocks the client */
}
```

and of the client:

```c
int coid = name_open("codelab_counter", 0);                     /* find the server by name */
MsgSend(coid, &msg, sizeof msg, &rep, sizeof rep);              /* send AND wait for the reply */
```

Build both with `qcc`, copy them to the target and run them:

```bash
# Ubuntu (WSL)
cd ~/legacyguard/docs/codelab/mp
qcc -Vgcc_ntox86_64 -Wall -o mp_server mp_server.c
qcc -Vgcc_ntox86_64 -Wall -o mp_client mp_client.c
scp mp_server mp_client root@<target-ip>:/data/
ssh root@<target-ip>
```

```bash
# QNX target
/data/mp_server &
ls -l /dev/name/local/              # codelab_counter is there
/data/mp_client 5
/data/mp_client 3
su user1 -c "/data/mp_client 10"    # the same client, as another user
```

The image comes with users `user1` to `user6` (uids 1001 to 1006); you are `root` (uid 0).

**Check your work** (our run on QNX 8.0, plain image; the server prints into the same terminal, so its
lines appear between the client's):

```
server: listening as 'codelab_counter' (channel 1)
client: total is now 5 (the server saw my uid as 0)
server: +5 from pid 905238 (uid 0) -> total 5
client: total is now 8 (the server saw my uid as 0)
server: +3 from pid 913430 (uid 0) -> total 8
client: total is now 18 (the server saw my uid as 1001)
server: +10 from pid 929816 (uid 1001) -> total 18
```

Three things to notice:

1. **`MsgSend` is synchronous.** The client is blocked from the moment it sends until the server calls
   `MsgReply`. No queue, no polling: the reply *is* the result. While it handles the message, the
   server's thread runs at the client's priority.
2. **The server knows who is calling without trusting the client.** `ConnectClientInfo()` returns the
   sender's uid from the kernel. The client never says who it is, so it cannot lie. LegacyGuard's whole
   access model (step 7) rests on this.
3. **`_IO_CONNECT` and pulses** are QNX's own messages arriving on your channel: `name_open()` sends a
   connect message, and a disconnect arrives as a pulse. A server must handle them.

Stop the server with `slay mp_server`, then `exit` back to Ubuntu. Keep this example in mind: in
step 14 the same program is *refused* by a QNX security policy.

## 5. The device we protect (10 min)

[`legacy/lg_legacy.c`](../legacy/lg_legacy.c) simulates an old freezer controller: a Modbus RTU slave
on a serial link with **no authentication**, its own thermostat, a time-accelerated thermal model,
and a forgotten vendor "maintenance port" on TCP 5020 that also has no authentication (dashboard
attack 4 uses it).

The serial link is a pseudo-terminal. The device simulator makes it belong **to the guard alone**:

```c
/* legacy/lg_legacy.c, open_pty() */
/* The device node belongs to the guard alone: mode 0600, owner = guard uid. */
if (do_chown && chown(slave, (uid_t)owner, (gid_t)-1) != 0) { ... }
if (chmod(slave, 0600) != 0) { ... }
```

These two lines of POSIX permissions are the first wall: no other uid can open the device.

**Check your work** (`# QNX target`; LegacyGuard is running since step 2.7):
`ls -lL /tmp/lg/serial0` shows `crw------- 1 user1` (owner uid 1001, the guard; nobody else may read
or write). `-L` follows the link: `/tmp/lg/serial0` points to the real pseudo-terminal.

## 6. Message passing in LegacyGuard: the guard as a server (15 min)

LegacyGuard uses exactly the pattern from step 4. Open [`common/lg_ipc.c`](../common/lg_ipc.c): the
guard calls `name_attach(NULL, "legacyguard", 0)`, loops on `MsgReceive()`, handles `_IO_CONNECT` and
disconnect pulses, and answers with `MsgReply()`. The agent and plugins are clients: `name_open()` once,
then `MsgSend()` per request.

Our messages start with a 16-bit type outside the QNX system range (`_IO_BASE`..`_IO_MAX`), see
[`common/lg_protocol.h`](../common/lg_protocol.h), so the guard can tell them apart from system
messages, as `MSG_ADD` did in step 4.

**Check your work** (`# QNX target`): `ls -l /dev/name/local/` shows `legacyguard`.

## 7. Ask the kernel who is calling (15 min)

You saw `ConnectClientInfo()` in step 4. The guard uses it on every message:

```c
/* common/lg_ipc.c, lg_ipc_receive() */
struct _client_info ci;
if (ConnectClientInfo(info.scoid, &ci, 0) != -1) {
    *client_uid = (int)ci.cred.euid;
}
```

and looks the uid up in [`config/access.conf`](../config/access.conf):

```
1002 request agent            # lg_agent: the network-facing dashboard/API
1003 read    alarm-notifier   # plugins/lg_plugin_alarm: pages on-call staff
1004 local   on-site-panel    # panel/lg_panel: the button at the device (simulated)
```

`read` may only ask for status; `request` may also ask for changes, which are *still* checked against
the safety envelope; `local` is the on-site panel (step 12). Any uid not listed is refused and gets no
data back. A malformed line stops the guard from starting: a typo must never grant access. See
`load_access()` and `handle()` in [`guard/lg_guard.c`](../guard/lg_guard.c).

**Check your work:** the dashboard's "Plugins & access" card lists each caller with its uid and access
level. The guard itself (uid 1001) is not a caller, so it is not listed.

## 8. The safety envelope (15 min)

This is the "physics-aware" part. [`config/plasma.conf`](../config/plasma.conf):

```
setpoint_min_c = -40
setpoint_max_c = -25
max_step_c     = 5
min_interval_ms = 5000
allow_remote_compressor_off = no
```

and the check, from [`guard/envelope.c`](../guard/envelope.c) `lg_env_check_setpoint()`:

```c
if (!lg_env_in_range(e, req))        -> "setpoint 110.0 C is outside the safe range [-40.0, -25.0] C"
if (step > e->max_step_x10)          -> "change ... exceeds the maximum step"
if (now - last_change < interval)    -> "too soon: changes must be at least 5000 ms apart"
```

Values are stored in tenths of a degree (`_x10`). Unknown keys in the file are errors too.

**Check your work:** on the dashboard, attack 1 (110 °C) shows **REJECTED**, "outside the safe range".

![Attack 1 rejected](evidence/11-attack-110C-rejected.jpg)

## 9. Real time: watch the device on schedule (20 min)

The guard does not wait to be asked. A poll thread reads the device every 250 ms, raises a local alarm
when the temperature drifts, and **undoes** any setpoint change it did not approve (for example, one
made through the maintenance port). From [`guard/lg_guard.c`](../guard/lg_guard.c) `poll_thread()`:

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

**Check your work** (`# QNX target`): `pidin -F '%a %b %N %U %p %J' | grep lg_guard` prints the columns
pid, thread, name, uid, priority+policy, state; one guard thread shows `1001  30f` (priority 30,
`f` = FIFO, `r` = round robin). On the dashboard, attack 4 (back door) raises "tamper restores" to 1 in
the "Guard health" card, which also shows the "worst wake-up delay": around 1-3 ms under QEMU in our
runs (a VM is not a hard real-time platform).

![Back door used, guard restores](evidence/13-maintenance-bypass-detected-restored.jpg)

## 10. Least privilege: drop everything, keep nothing (15 min)

Every LegacyGuard process opens what it needs as root, then gives it all up. From
[`common/lg_common.c`](../common/lg_common.c), `lg_drop_privileges()`:

```c
setgroups(0, NULL); setgid(gid); setuid(uid);          /* uid 0 is refused outright */
/* Deny and lock every procmgr ability for the non-root domain */
procmgr_ability(0, PROCMGR_ADN_NONROOT | PROCMGR_AOP_DENY |
                   PROCMGR_AOP_LOCK | PROCMGR_AID_EOL);
```

QNX splits root's power into many named **abilities** (spawn processes, open network sockets, change
uid, ...). This call denies all of them to the process once it is no longer root, and locks them so they
cannot be granted again ([QNX abilities](https://qnx.com/developers/docs/8.0/com.qnx.doc.security.system/topic/manual/abilities.html)).

Now pretend the network-facing agent is fully hacked. Dashboard attacks 3 and 5 make the agent try what
an attacker would:

| Attack | What QNX says |
|---|---|
| Agent opens the device link itself | `Permission denied` on a plain image (uid 1002 vs. a 0600 node owned by 1001); `Operation not permitted` once the security policy is on (step 14) |
| Agent opens a new network connection | `socket() failed: Operation not permitted` (abilities denied and locked) |

The second one surprised us: we first wrote the maintenance-port attack *inside* the agent, and QNX
refused the socket. That is exactly what you want from a compromised network process, so the attack
now comes from outside, the way a real attacker would reach an exposed port.

**Check your work:** attacks 3 and 5 both show **BLOCKED BY QNX**.

![Hacked agent blocked by QNX](evidence/12-hacked-agent-blocked-by-qnx.jpg)

## 11. Plugins: add features without adding risk (20 min)

A site will want extras: paging on-call staff, exporting data. Each extra is a **plugin**: an
ordinary separate process that talks to the guard by message passing (step 4 again), with its own uid
and an entry in `access.conf`. Look at [`plugins/lg_plugin_alarm.c`](../plugins/lg_plugin_alarm.c): it
drops its privileges, then loops:

```c
call(LG_REQ_STATUS, 0, &rep);             /* read-only: status is all it may ask for */
if (rep.status.alarm_state != last) {
    fprintf(f, "%s NOTIFY freezer %s at %s C\n", ...);
}
```

Try it. You have a plain image unless you have done step 14; there, put `on -T lg_plugin_alarm_t ` in
front of each command (`on -T` runs a program with a security *type*, step 14):

```bash
# QNX target
/data/legacyguard/bin/lg_plugin_alarm --try-write -31 --out /tmp/lg/x.log
# Ctrl+C to stop it, then:
/data/legacyguard/bin/lg_plugin_alarm --out /tmp/lg/c.log --crash-after-ms 1000; echo "exit code $?"
```

**Check your work:** the first prints `try-write -31 C -> DENIED: 'alarm-notifier' (uid 1003) has
read-only access`; the second prints `Memory fault` and `exit code 139`, and the dashboard keeps
working. (Full output: [`docs/evidence/04-plugins-secpol.txt`](evidence/04-plugins-secpol.txt).)

**Your turn:** write your own plugin that appends the temperature to a CSV file every 10 s. A finished
reference solution is already in the repository and runs by default
([`plugins/lg_plugin_csv.c`](../plugins/lg_plugin_csv.c), uid 1005, tested on QNX 8.0 on Dec 13), so
give yours different names to avoid clashing with it:

1. Write `plugins/my_csv.c` as its own process (copy the structure of `lg_plugin_alarm.c`: open your
   file while still root, call `lg_drop_privileges()`, then only ever send `LG_REQ_STATUS`). Write to
   `/tmp/lg/my-export.csv`.
2. Give it its own uid, **1006** (`user6`; 1001-1005 are taken by the guard, agent, alarm plugin,
   on-site panel and the reference CSV plugin), and add `1006 read my-csv` to `config/access.conf`.
3. Add a build rule to the `Makefile` (copy the `lg_plugin_csv` one), and a start line to
   `scripts/run-qnx.sh` next to `lg_plugin_csv`'s. Use `if [ -x ... ]; then ... & fi`, not
   `[ -x ... ] && ... &`: the second form keeps an SSH session open.
4. Build and deploy (`# Ubuntu (WSL)`): `make && TARGET=root@<target-ip> ./scripts/deploy.sh`, then
   restart LegacyGuard (`# QNX target`: `sh /data/legacyguard/scripts/run-qnx.sh`).
5. If you later do step 14, come back: your plugin then needs its own security type, exactly like
   `lg_plugin_csv_t` in `config/legacyguard.secpol` (but `setuid:1006`), added to `user_root_t`'s
   `settypeid` list, and the image rebuilt as in step 14.

**Check your work:** `/tmp/lg/my-export.csv` grows every 10 s, and the dashboard's plugins card lists
`my-csv`, read-only.

## 12. When the attacker has a valid login (20 min)

Everything so far stops *absurd* commands. But in the November attack the intruders came in through a
tool the freezers trusted. What if someone with a real login only sends commands the envelope allows?
Three more rules in the device profile ([`config/plasma.conf`](../config/plasma.conf)):

```
remote_change_budget   = 3      # at most 3 remote changes...
remote_change_window_s = 86400  # ...per 24 h
confirm_above_c   = -28         # warmer than this: someone at the freezer must confirm
confirm_timeout_s = 120
```

In `handle()` ([`guard/lg_guard.c`](../guard/lg_guard.c)) a remote setpoint request passes three gates
in order: **physics** (the envelope), the **budget**, and the **confirmation zone**. A request into the
zone is not applied; it is held. The confirmation comes from [`panel/lg_panel.c`](../panel/lg_panel.c),
a separate process with uid 1004 and access level `local`. Because the guard learns the caller's uid
from the kernel (step 4, step 7), a hacked agent cannot pretend to be the panel:

Try it, in this order (the held change expires after 2 minutes):

1. On the dashboard, click **attack 6** ("Stolen login: move it to −27.5 °C"). It shows PENDING.
2. Within 2 minutes:

```bash
# QNX target
sh /data/legacyguard/scripts/panel-qnx.sh status          # WAITING (request #1): agent (uid 1002) asked for -27.5 C
sh /data/legacyguard/scripts/panel-qnx.sh confirm -27.5   # OK: setpoint -27.5 C confirmed on site and applied
```

You type the value you approve; the panel adds the request number it showed by itself.

Our security review found a subtle hole in the first version: a stolen login could *swap* the held value
after the person on site had looked at it, and the confirm would apply the new one. The fix: only one
change can be held at a time, and the confirm carries the value and request number the panel showed;
the guard applies nothing if they don't match. Approval means approval of *this* value. Physics is
checked *again* at confirmation time, and a back-door change into the zone is **restored**, not adopted.

**Check your work:** dashboard attack 6 shows **PENDING** and a yellow "waiting for someone at the
device" box; attack 7 (four small changes in a row) ends with **REJECTED: budget used up** and a
"possible misuse of valid credentials" notification.

![A stolen login's change, held for on-site confirmation](evidence/16-stolen-login-held-for-onsite-confirm.jpg)

![Budget used up](evidence/17-stolen-login-budget-used-up.jpg)

## 13. Protect a different device: write a profile (20 min)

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

Each profile also has a `# sim:` comment line, e.g. in `plasma.conf`: `# sim: --kind freezer --reg-base 0`.
`run-qnx.sh` reads it to start the matching *simulated* device; the guard ignores comments.

Run it with the same binaries:

```bash
# QNX target
CONF=/data/legacyguard/config/platelet.conf sh /data/legacyguard/scripts/run-qnx.sh
curl -s -X POST "http://127.0.0.1:5020/maint/setpoint?c=18"; sleep 1; grep TAMPER /tmp/lg/audit.log
sh /data/legacyguard/scripts/run-qnx.sh            # back to the plasma freezer
```

**Check your work:** the dashboard relabels itself ("Platelet incubator / agitator", "Alarm below / above
20.0 / 24.0 °C"); 110 °C, 25 °C and 19 °C are rejected; "agitator off" is rejected; a back-door change to
18 °C (the `curl` line, an attacker on the device network) is restored.

![Same binaries, platelet profile](evidence/18-platelet-profile-same-binaries.jpg)

**Your turn:** write `config/my-redcell.conf` for a red-cell refrigerator (a reference solution,
[`config/redcell-fridge.conf`](../config/redcell-fridge.conf), is already in the repository, tested on
QNX 8.0 on Dec 13: try not to peek). Red cells are kept at a core temperature of 4 ±2 °C
([Red Book 7.2.1](https://www.jpac.org.uk/guidelines/red-book/chapters/7/7-2/7-2-1/)), so use a safe
range of 2 to 6 °C and `max_step_c = 1`. Start from `platelet.conf` and change:

- the names, the range, the alarms (both sides), `confirm_above_c`;
- the registers: the simulated device has 16, so your four must fit in 0..15, and the `# sim:` line
  must match them: `# sim: --kind freezer --setpoint 4 --reg-base N` (`N` = your `reg_setpoint`, 0-12);
- `allow_remote_actuator_off = no` (the generic name of `allow_remote_compressor_off`).

A typo in any key stops the guard from starting: that is on purpose. Then:

```bash
# Ubuntu (WSL)
TARGET=root@<target-ip> ./scripts/deploy.sh          # copies config/*.conf to the target
```

```bash
# QNX target
CONF=/data/legacyguard/config/my-redcell.conf sh /data/legacyguard/scripts/run-qnx.sh
curl -s -X POST "http://127.0.0.1:5020/maint/setpoint?c=10"; sleep 1; grep TAMPER /tmp/lg/audit.log
```

**Check your work:** on the dashboard, 8 °C and 1 °C are rejected (operator panel), a 1.5 °C jump is
rejected (step), 4.5 °C is accepted, and the `curl` back-door change to 10 °C is restored.

## 14. Security policy: let the OS enforce the architecture (30 min)

So far, the checks live in our code and in file permissions. QNX **security policies** move them into
the process manager. Each process gets a **type**, and a policy says what each type may do
([QNX security policies](https://qnx.com/developers/docs/8.0/com.qnx.doc.security.system/topic/manual/security_policies.html)).
The workflow (also described in the docs installed with the SDP):

1. **Give every process a type.** `scripts/run-qnx.sh` already starts `on -T lg_guard_t lg_guard ...`
   when it finds a policy, and likewise `lg_agent_t`, `lg_plugin_alarm_t`, `lg_plugin_csv_t` and
   `lg_legacy_t`; `panel-qnx.sh` uses `lg_panel_t`.
2. **Record** (`# Ubuntu (WSL)`):

   ```bash
   # Ubuntu (WSL)
   source ~/qnx800/qnxsdp-env.sh
   ~/legacyguard/scripts/wsl-up.sh down                     # stop the VM
   cp -a ~/qnx-target ~/qnx-target-nosecpol                 # keep the plain image (to go back: cd there and boot)
   cd ~/qnx-target && mkqnximage --secpol=open --noprompt   # rebuild: wipes /data, new IP and host key
   setsid nohup mkqnximage --run=-h --noprompt >/tmp/lg-qemu-run.log 2>&1 < /dev/null &
   sleep 50; grep -o '192[0-9.]*' /var/lib/libvirt/dnsmasq/virbr0.status | tail -1   # the new <target-ip>
   ssh-keygen -R <target-ip>; cd ~/legacyguard && TARGET=root@<target-ip> ./scripts/deploy.sh
   ```

   Now run every scenario so `secpolgenerate` sees it: `ssh root@<target-ip> sh /data/legacyguard/scripts/run-qnx.sh`,
   `... attack-demo.sh`, all dashboard attacks, the plugin commands from step 11 and the panel from
   step 12. Then save what it recorded: `ssh root@<target-ip> cat /dev/secpolgenerate/policy > generated.secpol`
   (not `scp`: the QNX docs say this file has no meaningful size).
3. **Review.** This is the step that matters. The generator recorded what *happened*, including what
   our attack demos did: it gave the agent `network/jailroot` (open sockets) and
   `channel_connect:devc_pty_t` (talk to the pseudo-terminal driver, i.e. the device link). Left in, the
   policy would *allow* the attacks. You don't need to write the final policy: compare yours with ours
   (`diff generated.secpol ~/legacyguard/config/legacyguard.secpol`) and read the `LegacyGuard:` comments in
   [`config/legacyguard.secpol`](../config/legacyguard.secpol). Check it compiles:
   `secpolcompile -o /tmp/check.bin ~/legacyguard/config/legacyguard.secpol` (0 errors).
4. **Enforce** (`# Ubuntu (WSL)`): as in item 2, but build with
   `mkqnximage --secpol=secure --policy=$HOME/legacyguard/config/legacyguard.secpol --noprompt`,
   then boot, `ssh-keygen -R`, and deploy again.

The rules that carry the design (condensed; the real file has one rule per line, with comments):

```
allow_attach lg_guard_t { /dev/name/local/legacyguard };        # only the guard may be the guard
allow lg_agent_t self:ability { nonroot channel_connect:lg_guard_t,devb_t };
allow lg_plugin_alarm_t self:ability { nonroot channel_connect:lg_guard_t };
allow lg_panel_t self:ability { nonroot channel_connect:lg_guard_t };
```

**Remember step 4's server?** The rebuild wiped `/data`, so copy it over again
(`# Ubuntu (WSL)`: `scp ~/legacyguard/docs/codelab/mp/mp_server root@<target-ip>:/data/`) and run it:

```
# QNX target
/data/mp_server
name_attach: Invalid argument
```

The policy has no rule letting an unknown program attach a name, so QNX refuses it. That is the point:
on a secured system only the processes and names you designed for exist.

Three lessons that cost us time:

- A rule marked `nonroot` gives the ability to the process **also after it stops being root**; a rule
  without `nonroot` applies only while it is still root. So an ability needed only during start-up goes
  in a rule *without* `nonroot` (that is how the agent can open its listening socket but not new ones
  later).
- `/tmp` on these images is a link to `/data/var/tmp`, served by the disk filesystem driver (type
  `devb_t`). Our
  types needed `channel_connect:devb_t`, which the generator missed *(our explanation, not confirmed in
  the docs: the test processes inherited an open connection to the disk from shell redirection)*.
- On the secure image even the root shell cannot signal other users' processes, so "kill the plugin"
  became "the plugin crashes itself".

**Check your work** (`# QNX target`): `pidin -f an_ | grep lg_` (pid, name, security type) shows each
process with its type (`lg_guard_t`, ...);
`ls -l /proc/boot/secpol.bin` exists; attacks 3 and 5 still show BLOCKED BY QNX, now
"Operation not permitted" from the policy.

## 15. Run and attack it (15 min)

```bash
# Ubuntu (WSL)
ssh root@<target-ip> sh /data/legacyguard/scripts/run-qnx.sh
ssh root@<target-ip> sh /data/legacyguard/scripts/attack-demo.sh
```

**Check your work.** Each attack prints its request and the agent's JSON answer; look at the `verdict`
field. The first two look like this (full output in [`docs/evidence/03-attacks.txt`](evidence/03-attacks.txt)):

```
$ POST /api/setpoint?c=-32
{"ok":true,"verdict":"ACCEPTED","reason":"within envelope","path":"agent -> guard -> device"}

$ POST /api/setpoint?c=110
{"ok":false,"verdict":"REJECTED","reason":"setpoint 110.0 C is outside the safe range [-40.0, -25.0] C ..."}
```

and the verdicts that follow are REJECTED (compressor off), BLOCKED BY QNX (device link), BLOCKED BY QNX
(new socket), then the attacker's maintenance-port write, and the audit log ends with
`TAMPER ... restored to -32.0 C`.

Then compare with no guard at all, and watch the chart on the dashboard:

```bash
# Ubuntu (WSL)
ssh root@<target-ip> sh /data/legacyguard/scripts/run-qnx.sh unprotected
```

Click attack 1: the same 110 °C command is obeyed, and the freezer warms past -25 °C within seconds
(time-accelerated). Run `run-qnx.sh` without `unprotected` to bring the guard back. The full list of
acceptance tests is in the [README](../README.md#acceptance-tests-check-these-yourself).

![The same attack with no guard](evidence/15-unprotected-same-attack-warms.jpg)

## 16. What you built, and its limits

You built a guard that only lets physically sensible commands through, watches the device on a
real-time thread, restores tampering, isolates the network side and plugins in their own processes,
identifies every caller through the kernel, resists stolen logins, protects different devices by
profile, and is backed by a QNX security policy. Along the way you wrote your own QNX server and client.

Honest limits: the device is simulated; timing under QEMU is indicative only; the cable between guard
and device must be physically protected in a real deployment
([Menth et al., ARES 2026](https://atlas.cs.uni-tuebingen.de/~menth/papers/Menth26i.pdf)); the guard
trusts the device's own temperature reading; the base-system rules in the policy are the generated ones,
not reviewed; this is a prototype, not a certified medical device.

**Further reading:** QNX [abilities](https://qnx.com/developers/docs/8.0/com.qnx.doc.security.system/topic/manual/abilities.html),
[security policies](https://qnx.com/developers/docs/8.0/com.qnx.doc.security.system/topic/manual/security_policies.html),
[`mkqnximage`](https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.utilities/topic/m/mkqnximage.html),
and the complete-mediation principle behind the design
([Saltzer & Schroeder, 1975](https://web.mit.edu/saltzer/www/publications/protection/index.html)).

## 17. Troubleshooting

Every entry below is a problem we actually hit while building this, with the fix that worked.

| Symptom | Cause | Fix |
|---|---|---|
| The Software Center or SDP install misbehaves on a new Ubuntu | SDP 8.0.5 supports Ubuntu 24.04 and 22.04 only | `wsl --install -d Ubuntu-24.04` and install there |
| myQNX login says "Invalid email address or password" | No account exists yet | Register first ("New Member?") |
| Software Center: no Next/Install button | The window is taller than the screen | Double-click its title bar to maximise |
| `mkqnximage --run` boots but the target never gets an IP; `ssh: No route to host` | Ubuntu's virtual-network DHCP (`dnsmasq`) is not running, often after WSL restarted | `pgrep -a dnsmasq`; if empty: `sudo virsh net-start default`. If that says "already in use by interface virbr0": `sudo ip link delete virbr0; sudo virsh net-start default`, then restart the VM |
| The QNX VM stops when you close the terminal | QEMU was tied to that shell | Start it with `setsid nohup mkqnximage --run=-h --noprompt ... < /dev/null &` |
| `ssh` refuses: "REMOTE HOST IDENTIFICATION HAS CHANGED" | Rebuilding the image creates a new host key | `ssh-keygen -R <target-ip>` |
| The target's IP changed | Each image rebuild gets a new DHCP lease | `grep -o '192[0-9.]*' /var/lib/libvirt/dnsmasq/virbr0.status \| tail -1` |
| `deploy.sh`/`run-qnx.sh` say a file or folder is missing after a rebuild | Rebuilding the image wipes `/data` | Deploy again |
| `scp: dest open ... Failure` | QNX will not overwrite a running program | `sh /data/legacyguard/scripts/run-qnx.sh stop` first |
| `run-qnx.sh[16]: syntax error: '(' unexpected` (in your own scripts) | The QNX shell rejected a function named `stop` *(cause unverified)* | Use another name (we use `lg_stop`) |
| Security-policy image: a process prints "cannot create /tmp/lg: Operation not permitted" | Its type has no `channel_connect:devb_t` (the disk) | Add it to the type's rule, rebuild the image |
| Security-policy image: `name_attach: Invalid argument` | No `allow_attach` rule for that type and name | Expected for unknown programs; add a rule only for programs that should serve a name |
| An SSH command that starts LegacyGuard never returns | A background command still holds the session's output | Redirect it: `cmd > log 2>&1 < /dev/null &` |
| `localhost:8080` does not open in Windows | The SSH tunnel is not running | `~/legacyguard/scripts/wsl-up.sh` (it starts the VM, LegacyGuard and the tunnel; after an image rebuild, deploy first) |
