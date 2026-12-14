# Codelab: Give old devices a second life: a physics-aware safety guard on QNX 8.0

Many embedded devices still do their job well, but their software is no longer updated, they speak old
protocols with no login, and they were never meant to be on a network. Replacing them is expensive and
creates electronic waste. This codelab teaches you to **keep such a device in service safely** by
putting a small QNX system in front of it. A blood-plasma freezer is the worked example; the same
binaries then protect a platelet incubator and a water pump, and the final challenge is a greenhouse
irrigation controller you protect on your own.

**What you'll build:** a small QNX 8.0 system that stands between an old, unpatchable controller and
the network. The network can only *request* changes; a guard process checks each one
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
- **Full path, about 3-4 h:** every level, the exercises and the final challenge.

### The learning path

The 19 steps are grouped into **8 levels, a final challenge and a last step for real hardware**. Each level starts with its goal and
ends with a short **check**: questions with hidden answers. Try them before you look. *(Times are our
estimates.)*

| Level | You learn | You build or prove | Steps | Time |
|---|---|---|---|---|
| [0](#level-0--why-old-devices-need-a-guard) | Why old devices fail unsafely; which ones software can save | Judge a device with the revival checklist | 1 | 10 min |
| [1](#level-1--your-qnx-workbench) | The QNX 8.0 toolchain and a QEMU target | A QNX VM, your first `qcc` program on it | 2-3 | 60-100 min |
| [2](#level-2--processes-that-talk) | QNX message passing | Your own server and client, then make the server refuse bad requests | 4 | 30 min |
| [3](#level-3--a-guard-in-front-of-the-device) | Device links, servers, kernel-reported caller identity | A device only the guard can touch | 5-7 | 40 min |
| [4](#level-4--physics-and-time) | Safety envelopes, real-time polling | A guard that rejects 110 °C and undoes tampering | 8-9 | 35 min |
| [5](#level-5--contain-the-damage) | Least privilege, abilities, plugins | Your own plugin; a hacked or crashing process that can't hurt the device | 10-11 | 35 min + exercise |
| [6](#level-6--any-device-any-attacker) | Stolen logins; describing any device as a profile | A pump in bar, then your own profile, same binaries | 12-13 | 45 min + exercise |
| [7](#level-7--let-the-os-enforce-it) | QNX security policies | A policy that refuses what the design forbids | 14-15 | 45 min |
| [★](#16-final-challenge-revive-a-greenhouse-controller) | Everything together | A device from its spec sheet, checked automatically on QNX | 16 | 45-60 min |
| [→](#17-revive-your-own-device-connect-real-hardware) | From simulator to hardware | Your own old controller on a real serial port *(not yet tested with real hardware)* | 17 | varies |

Every command and output below was run on QNX SDP 8.0.5 and a QNX 8.0 QEMU target on Dec 12-13, 2026.
If something goes wrong, see [step 19: Troubleshooting](#19-troubleshooting).

**Interactive companion.** [LegacyGuard Academy](https://rajeevkumar-05.github.io/legacyguard/academy/) follows the same levels in your browser, with
quizzes, labs (clearly marked as simulations) and progress badges.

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

## Level 0 · Why old devices need a guard

> **Goal:** understand why a working device becomes dangerous on a network, and judge whether software can save it.  
> **Steps:** 1 · about 10 min  
> **Done when:** you can say what the guard must know that a firewall doesn't, and you have run one device through the revival checklist.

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

### Can this device be revived in software?

LegacyGuard's approach fits some old devices and not others. Before you start a project like this,
answer five questions *(our checklist, from building this; it is guidance, not a standard)*:

1. **Can you reach it?** Does it have an interface you can connect a small computer to: serial
   (RS-232/RS-485), Modbus, CAN, Ethernet? If its only control path is a vendor cloud service, a
   software guard cannot sit in front of it.
2. **Can you understand it?** Is the protocol documented, or can you observe it (which register is
   the setpoint)? LegacyGuard speaks Modbus RTU; other protocols need their own adapter code.
3. **Can you describe "safe"?** Can safe operation be written as limits on a few values: a range, a
   maximum change, what must keep running? If safety needs a full model of the process, this guard is
   too simple.
4. **Can you make it the only path?** Can every remote command be forced through the guard (cabling,
   network layout)? A guard that can be bypassed only *detects* (step 9); it cannot *prevent*.
5. **Does it stay safe without you?** Does the device keep doing its job on its own if the guard
   stops? Ours does (the freezer keeps its own thermostat, step 9). A guard must never become the
   thing the device depends on.

Five "yes": a software guard like this one fits. A "no" to 1 or 4 usually means extra hardware (a
gateway on the only cable). A "no" to 3 or 5 means this approach is not enough on its own.

### Level 0 check

Try to answer before you open each answer.

**Why would a firewall not have stopped the November attack?**

<details><summary>Answer</summary>

It came from a tool the freezers were supposed to trust, so a firewall would let it through. Only something that knows the device's safe range could refuse a 110 °C setpoint.

</details>

**Name one thing the guard knows that the remote-monitoring software did not.**

<details><summary>Answer</summary>

What the device is *for*: its safe physical range (plasma at -25 °C or colder), how fast a value may change, and which part must never be switched off.

</details>

**A 15-year-old controller is managed only through its maker's cloud service; it has no local port. Which checklist question fails, and what would you need?**

<details><summary>Answer</summary>

Question 1 (and so 4): there is no path you can put a guard on. You would need the maker's help, or hardware that gives you a local interface. A software guard alone cannot protect it.

</details>

---

## Level 1 · Your QNX workbench

> **Goal:** install the QNX 8.0 tools, start a QNX 8.0 virtual machine, and run your own program on it.  
> **Steps:** 2-3 · 60-100 min, mostly downloads  
> **Done when:** `ssh root@<target-ip> /data/hello` prints "Hello from QNX", and the dashboard opens at localhost:8080.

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
still empty, wait and repeat; if no address is printed, see step 19 (dnsmasq).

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

### Level 1 check

Try to answer before you open each answer.

**Why build with `qcc -Vgcc_ntox86_64` and not with Ubuntu's `gcc`?**

<details><summary>Answer</summary>

`qcc` is QNX's compiler driver; `-V` picks the compiler and target, here GCC for QNX on x86-64. Ubuntu's `gcc` builds Linux programs, which QNX cannot run.

</details>

**You rebuilt the QNX image and `ssh` now fails. Name two things that changed.**

<details><summary>Answer</summary>

The VM got a new IP address (read it from `virbr0.status`) and a new SSH host key (`ssh-keygen -R <target-ip>`). Also, `/data` is empty again: deploy again.

</details>

**Why does QEMU need `check-net` and `virbr0`?**

<details><summary>Answer</summary>

QEMU joins `virbr0`, the virtual network that libvirt creates inside Ubuntu; `check-net` sets up the helper that lets it join. `virbr0`'s DHCP server gives the VM its address.

</details>

---

## Level 2 · Processes that talk

> **Goal:** write a QNX server and client yourself, and see the kernel tell the server who is calling.  
> **Steps:** 4 · about 30 min  
> **Done when:** your client's totals go 5, 8, 18, the server reports uid 1001 for `user1`, and your changed server refuses an amount above 100.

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

**Your turn (10 min): make the server refuse bad requests.** This is the guard's whole idea in
miniature. Change `mp_server.c` so that an amount above 100 is refused instead of added. A server
refuses with `MsgError(rcvid, error)` instead of `MsgReply()`: the client's `MsgSend()` then returns
-1 and `errno` is the error you chose
([`MsgError()` in the QNX docs](https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/m/msgerror.html)).

<details><summary>Hint</summary>

Add the check after the `msg.type != MSG_ADD` test and before `total += ...`. Use `EINVAL` ("invalid
argument"). Don't forget `continue`, or the server will also add it.

</details>

Stop the old server first (`# QNX target`: `slay mp_server`; QNX won't let you overwrite a program
that is still running), rebuild and copy the new one (`# Ubuntu (WSL)`: the `qcc` and `scp` lines from
above), start it again (`# QNX target`: `/data/mp_server &`), then:

```bash
# QNX target
/data/mp_client 500      # MsgSend: Invalid argument
/data/mp_client 7        # client: total is now 7 (...)
```

*(Tested on QNX 8.0, plain image, Dec 13, after restarting the server: exactly these two lines. The
"going further" variant below printed `MsgSend: Operation not permitted` for root and worked for
`user1`.)*

<details><summary>One solution</summary>

```c
if (msg.add.amount > 100) {       /* refuse: the client's MsgSend() returns -1, errno = EINVAL */
    MsgError(rcvid, EINVAL);
    continue;
}
```

**Going further:** refuse every caller except uid 1001 with `EPERM`, using the `uid` you already get
from `ConnectClientInfo()`. Then `/data/mp_client 5` as root prints `MsgSend: Operation not
permitted`, and `su user1 -c "/data/mp_client 5"` works. That is exactly how the guard decides who may
do what (step 7).

</details>

Stop the server with `slay mp_server`, then `exit` back to Ubuntu. Keep this example in mind: in
step 14 the same program is *refused* by a QNX security policy.

### Level 2 check

Try to answer before you open each answer.

**The server takes 2 seconds to handle a message. What is the client doing meanwhile?**

<details><summary>Answer</summary>

It is blocked inside `MsgSend()` (QNX calls this REPLY-blocked) until the server replies; then `MsgSend()` returns with the reply. No polling, no queue to check ([`MsgSend()` in the QNX docs](https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/m/msgsend.html)).

</details>

**A malicious client puts `uid = 0` inside its message. Does the server believe it?**

<details><summary>Answer</summary>

Our server never reads a uid from the message. It asks the kernel with `ConnectClientInfo()`, which reports the sender's real credentials. A client cannot change what the kernel says about it.

</details>

**`MsgReceive()` returned 0. What arrived?**

<details><summary>Answer</summary>

A pulse: a small one-way message, e.g. the kernel telling the server that a client disconnected. There is no client to reply to.

</details>


---

## Level 3 · A guard in front of the device

> **Goal:** make the guard the only process that can touch the device, and the only door to it.  
> **Steps:** 5-7 · about 40 min  
> **Done when:** `/tmp/lg/serial0` is `crw-------` owned by user1, `legacyguard` is in `/dev/name/local/`, and the dashboard lists every caller with its access level.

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

### Level 3 check

Try to answer before you open each answer.

**On a plain image (no security policy), what stops the agent (uid 1002) from opening the serial link itself?**

<details><summary>Answer</summary>

Ordinary file permissions: the link is mode 0600 and owned by uid 1001 (the guard). The agent gets `Permission denied` (step 10, attack 3).

</details>

**A new program running as uid 1007 sends the guard a status request. What does it get back?**

<details><summary>Answer</summary>

A refusal and no data: 1007 is not in `config/access.conf`. Only listed uids get answers, and only what their access level allows.

</details>

**Why does a malformed line in `access.conf` stop the guard from starting, instead of being skipped?**

<details><summary>Answer</summary>

A skipped line could silently change who may do what. Refusing to start makes the mistake visible: a typo must never grant access.

</details>

---

## Level 4 · Physics and time

> **Goal:** teach the guard what is physically safe for the device, and let it watch the device on a real-time schedule.  
> **Steps:** 8-9 · about 35 min  
> **Done when:** attack 1 shows REJECTED, attack 4 raises "tamper restores", and `pidin` shows the guard's poll thread at priority 30 FIFO.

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

### Level 4 check

Try to answer before you open each answer.

**Plasma profile, the approved setpoint is -32 °C. A remote request asks for -26 °C. What happens, and why?**

<details><summary>Answer</summary>

REJECTED: -26 °C is inside the safe range, but it is a 6 °C change and the profile allows at most 5 °C per command (`max_step_c = 5`).

</details>

**Someone changes the setpoint to -29 °C on the device itself (through the maintenance port). Restored or adopted?**

<details><summary>Answer</summary>

Adopted (an audit `LOCAL` line): -29 °C is inside the envelope and outside the on-site confirmation zone. -26 °C would be restored (step 12), and 110 °C is always restored.

</details>

**Why does the poll thread sleep until an *absolute* time, not for 250 ms each time?**

<details><summary>Answer</summary>

Sleeping "250 ms" after each poll adds the poll's own run time every round, so the schedule drifts. Absolute deadlines keep it at exactly one poll per period, and the guard can measure how late it woke up.

</details>

---

## Level 5 · Contain the damage

> **Goal:** assume parts of the system *will* be hacked or crash, and make sure the device stays safe anyway.  
> **Steps:** 10-11 · about 35 min, plus your own plugin  
> **Done when:** attacks 3 and 5 show BLOCKED BY QNX, a crashing plugin leaves the guard running, and your own plugin writes `my-export.csv`.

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
    fprintf(f, "%s NOTIFY %s %s at %s %s\n", ...);   /* device name, state, value, unit */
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
3. Add a build rule to the `Makefile` (copy the `lg_plugin_csv` one, and add `$(BIN)/my_csv` to the
   `qnx:` line), and two things to `scripts/run-qnx.sh`: `my_csv` in the `slay` list near the top (so a
   restart stops the old copy), and a start line next to `lg_plugin_csv`'s. Use
   `if [ -x ... ]; then ... & fi`, not `[ -x ... ] && ... &`: the second form keeps an SSH session
   open. `deploy.sh` copies every program `make` built, yours included.
4. Build and deploy (`# Ubuntu (WSL)`): `make && TARGET=root@<target-ip> ./scripts/deploy.sh`, then
   restart LegacyGuard (`# QNX target`: `sh /data/legacyguard/scripts/run-qnx.sh`).
5. If you later do step 14, come back: your plugin then needs its own security type, exactly like
   `lg_plugin_csv_t` in `config/legacyguard.secpol` (but `setuid:1006`), added to `user_root_t`'s
   `settypeid` list, and the image rebuilt as in step 14.

**Check your work:** `/tmp/lg/my-export.csv` grows every 10 s, and the dashboard's plugins card lists
`my-csv`, read-only.

### Level 5 check

Try to answer before you open each answer.

**The hacked agent calls `socket()` to reach the internet. What does QNX answer, and why?**

<details><summary>Answer</summary>

`Operation not permitted`: the agent denied and locked all its abilities after start-up (`procmgr_ability`), so it can no longer open new network sockets.

</details>

**The alarm plugin is hacked and asks the guard for 110 °C. What happens?**

<details><summary>Answer</summary>

DENIED by the guard: uid 1003 has read-only access in `access.conf`. And even a plugin with `request` access would still be checked against the envelope.

</details>

**A plugin crashes with a memory fault. What happens to the guard and the device?**

<details><summary>Answer</summary>

Nothing: the plugin is a separate process, so QNX ends only that process (exit code 139). The guard keeps polling and the device keeps working.

</details>

---

## Level 6 · Any device, any attacker

> **Goal:** resist someone with a real login, and protect a device that is not a fridge, with the same binaries.  
> **Steps:** 12-13 · about 45 min, plus your own profile  
> **Done when:** attack 6 is PENDING until you confirm it on site, the pump dashboard shows bar, and your red-cell profile passes its checks.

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

### Not a fridge at all: a water pump in bar

Temperature is just one kind of value. [`config/pump.conf`](../config/pump.conf) describes a
*fictional* water booster pump: the value is **line pressure in bar**, the part that must keep running is
the **pump**, and its numbers are illustrative (a real site takes them from its pipe ratings). Profiles
can use generic keys and name their unit:

```
unit           = bar
setpoint_min   = 3          # the same as setpoint_min_c, without the "degrees" in the name
setpoint_max   = 5
max_step       = 0.5
alarm_high     = 6          # too high can burst old pipes
alarm_low      = 2          # too low: the buildings it feeds lose water
confirm_above  = 4.2
# sim: --kind pump --setpoint 4 --reg-base 4
```

```bash
# QNX target
CONF=/data/legacyguard/config/pump.conf sh /data/legacyguard/scripts/run-qnx.sh
```

**Check your work:** the dashboard says "Water booster pump", "Set setpoint (bar)", "Pump ON". Attack 1
answers `setpoint 110.0 bar is outside the safe range [3.0, 5.0] bar`, attack 2 "switching the pump off
remotely is not allowed", attack 6 asks for 4.5 bar and is held (PENDING). The guard, agent, panel and
plugins did not change: only the profile did.

![The same binaries protecting a water pump, in bar](evidence/19-pump-dashboard.jpg)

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

### Level 6 check

Try to answer before you open each answer.

**Plasma profile. A stolen login asks for -27.5 °C, a valid value. What happens?**

<details><summary>Answer</summary>

PENDING: -27.5 °C is warmer than -28 °C, the on-site confirmation threshold, so the guard holds it until someone at the freezer confirms it with the panel, or it expires after 2 minutes.

</details>

**While -27.5 °C is held, the same login asks for -27 °C. What happens?**

<details><summary>Answer</summary>

REJECTED: only one change can be held at a time, so a waiting change cannot be swapped after the person on site has looked at it.

</details>

**Pump profile, line pressure 4.0 bar. A remote request asks for 4.5 bar. What happens?**

<details><summary>Answer</summary>

PENDING: the step (0.5 bar) is allowed and 4.5 is inside 3-5 bar, but it is above `confirm_above = 4.2`.

</details>

**What did you have to change in the guard's C code to protect the pump instead of the freezer?**

<details><summary>Answer</summary>

Nothing. Only the profile: names, unit, register map, limits. That is what makes the approach reusable.

</details>

---

## Level 7 · Let the OS enforce it

> **Goal:** move the design's rules from your code into the operating system, then run every attack against it.  
> **Steps:** 14-15 · about 45 min  
> **Done when:** `pidin -f an_` shows each process with its type, `mp_server` is refused, and `attack-demo.sh` gives the verdicts in step 15.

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
{"ok":true,"verdict":"ACCEPTED","reason":"within change budget (0 of 3 used)","path":"agent -> guard -> device"}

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

### Level 7 check

Try to answer before you open each answer.

**`secpolgenerate` recorded that the agent connected to `devc_pty_t`. Should that rule stay in the policy?**

<details><summary>Answer</summary>

No. That is our attack demo (the hacked agent opening the device link). The generator records what happened, good or bad; reviewing it is the step that matters.

</details>

**Why is step 4's `mp_server` refused on the secure image?**

<details><summary>Answer</summary>

The policy has no `allow_attach` rule letting that program register a name, so `name_attach()` fails. On a secured system only the processes and names you designed for exist.

</details>

**What does `nonroot` mean in a policy rule?**

<details><summary>Answer</summary>

The ability is kept even after the process stops being root. Without `nonroot`, the process has it only while it is still root, which is how the agent can open its listening socket at start-up but no new ones later.

</details>

---

## 16. Final challenge: revive a greenhouse controller

> **Goal:** protect a device you have never seen, from its spec sheet alone, with no solution to copy.
> **Time:** 45-60 min *(estimate)*
> **Done when:** `check-challenge.sh` prints `16 passed, 0 failed`, and you can answer the design questions.

A grower runs a 2009 greenhouse irrigation controller *(fictional)*. It still waters well, but its
maker stopped updating it, and the grower now wants to check it from their phone. You have the
notes below. Write the profile; no C code is needed.

**What you know about the device**

| | |
|---|---|
| Interface | Modbus RTU over serial, no authentication (like our simulator) |
| Registers | 8: flow setpoint, L/min × 10, read-write · 9: pump enable, 0/1, read-write · 10: measured flow, L/min × 10, read-only · 11: pump running, 0/1, read-only |
| Normal flow | 12 L/min |

**What the grower needs**

- Flow setpoint between **8 and 15 L/min**; never more than **2 L/min** change in one command; at least
  **5 s** between changes.
- **Alarm** below **5 L/min** (roots dry out) and above **18 L/min** (flooding, stress on old pipes);
  **warning** at 6 and 17 L/min.
- The pump must **never** be switched off remotely.
- Anything above **13 L/min** must be confirmed by someone in the greenhouse.
- At most **4** remote changes in **12 hours**.
- Poll the device every 250 ms; a 2 s alarm delay is fine.

**Your tasks**

1. Write `config/greenhouse.conf`. Start from [`config/pump.conf`](../config/pump.conf).
2. Give it the right `# sim:` line, so `run-qnx.sh` starts a simulated device that matches the spec. The
   simulator options you need: `--kind pump` (the value follows the setpoint while the pump runs),
   `--unit L/min`, `--setpoint 12`, `--reg-base 8`.
3. Deploy (`# Ubuntu (WSL)`: `TARGET=root@<target-ip> ./scripts/deploy.sh`), then let the checker test
   it on QNX:

```bash
# QNX target
sh /data/legacyguard/scripts/check-challenge.sh /data/legacyguard/config/greenhouse.conf
```

The checker restarts LegacyGuard with your profile and sends it real requests, the way an attacker
would: out-of-range values, a too-big step, "pump off", a held change confirmed on the panel, a back-door
write to the device, and one change too many. It takes about 40 s and prints `PASS` or `FAIL` per
requirement. If the guard refuses to start, it tells you which line of your file is wrong.

<details><summary>Hint 1: key names</summary>

Every key you need is in `pump.conf`. The window is in seconds: 12 hours is 43200.

</details>

<details><summary>Hint 2: registers</summary>

`reg_setpoint`, `reg_actuator`, `reg_measure`, `reg_running` take the register numbers from the table;
`--reg-base` in the `# sim:` line is the first of the four.

</details>

<details><summary>Hint 3: a FAIL cascades</summary>

The checks run in order and each one changes the device's state. Fix the *first* FAIL, deploy, and run
again.

</details>

**Design questions** (write your answers down; there is no checker for these):

1. The confirmation zone covers only the *top* of the range. Would you also hold changes near the
   bottom (8 L/min)? What would it cost the grower?
2. The guard trusts the controller's own flow reading. What could go wrong if the flow sensor fails,
   and what would you add?
3. Which of the five revival-checklist questions (Level 0) is hardest to answer "yes" for a real
   greenhouse, and why?

We solved the challenge ourselves on QNX 8.0 on Dec 13 to check it can be done: the checker printed
`16 passed, 0 failed` for our profile, and it failed a profile with a wrong step and threshold (9
failures) and one with a misspelled key (the guard refused to start). Our profile is deliberately not
in the repository.

---

## 17. Revive your own device: connect real hardware

> **Goal:** take what you built from the simulator to a real old controller.
> **Time:** depends on your device *(an afternoon on a bench is a realistic start; our estimate)*.
> **Done when:** the dashboard shows your device's own reading, an out-of-range value is rejected,
> and a hacked agent cannot open the serial port.

> **Not yet tested with real hardware.** We tested every command in this step on QNX 8.0 (Dec 14,
> plain and secured image) with our simulator playing the "real" device on a serial-style port, at
> Modbus address 17 and 9600 baud, 8N1. Real cables, adapters and controllers vary. Work on a bench,
> with the device doing nothing important, until you have checked each item below.

The same binaries talk to a real device: you only describe it in a profile (step 13) and tell the
guard which serial port it is on.

**1. Can it be revived?** Answer the five questions of the Level 0 checklist for your device. Two "no"
answers end the project here: no interface you can reach (1), or no way to describe "safe" as limits (3).

**2. Find out how it talks.** From its manual, write down:

| You need | Example | Profile or link setting |
|---|---|---|
| Modbus slave address | 17 | `modbus_address = 17` (1-247; default 1) |
| Baud rate and data format | 9600, 8 data bits, no parity, 1 stop bit | `serial:/dev/ser1:9600:8N1` |
| Setpoint register (read-write) | 40001 in the manual = register 0 | `reg_setpoint = 0` |
| On/off register of the part that must keep running (read-write) | 1 | `reg_actuator = 1` |
| Measured value register (read-only) | 2 | `reg_measure = 2` |
| "Running now" register (read-only) | 3 | `reg_running = 3` |

The four registers must lie within 16 of each other (the guard reads them in one request). Manuals
often number holding registers from 40001; LegacyGuard counts from 0, so 40001 is 0. Without a
baud rate or format, the guard uses 19200 and 8E1, the defaults of the
[Modbus serial-line specification](https://www.modbus.org/docs/Modbus_over_serial_line_V1_02.pdf).

LegacyGuard reads holding registers (Modbus function 03) and writes single registers (function 06),
and expects values as signed 16-bit numbers in **tenths** of the unit (4.5 bar = 45). If your device
uses other functions, another scale, or 32-bit values, you need a small change in
[`guard/lg_guard.c`](../guard/lg_guard.c) and [`common/lg_link.c`](../common/lg_link.c): that is beyond
this codelab.

**3. Connect it.** You need a QNX 8.0 target with a serial port: a board such as a Raspberry Pi 4
running QNX 8.0 is the simplest. List its ports with `ls /dev/ser*` (`# QNX target`). An RS-485 device
needs an RS-485 adapter between the board and the device; follow the device manual for the wiring
(A/B lines and ground) *(we have not tested a specific board or adapter)*.

**4. Write the profile.** Start from [`config/pump.conf`](../config/pump.conf), use the safe limits
from the device's manual or the site's procedures (not guesses), and add three lines:

```
# sim: none
# link: serial:/dev/ser1:9600:8N1
modbus_address = 17
```

`# sim: none` tells `run-qnx.sh` not to start a simulator; `# link:` names the port.

**5. First connection.** Before you start the guard, make sure the device's *current* setpoint is
inside your profile's range: at start-up the guard corrects an unsafe setpoint at once (it writes the nearest safe
value and logs a TAMPER line), and on a real device that is a real change. Then:

```bash
# Ubuntu (WSL), or wherever you build
TARGET=root@<target-ip> ./scripts/deploy.sh
```

```bash
# QNX target
CONF=/data/legacyguard/config/my-device.conf sh /data/legacyguard/scripts/run-qnx.sh
cat /tmp/lg-guard.log
```

**Check your work:** `run-qnx.sh` prints `== REAL device on /dev/ser1 (no simulator)` and, on a plain
image, `ls` shows the port as `crw------- 1 user1` (only the guard may use it); the guard log does
not say `legacy device does not answer`; the dashboard shows the same reading as the device's own
display. If the device does not answer: check the address, baud rate, format, wiring and register
numbers, in that order.

**6. Prove the protections, still on the bench.** On the dashboard, an out-of-range setpoint is
REJECTED (nothing is sent to the device), and attack 2 ("off") is rejected. Run **attack 3** only
after the port shows `crw------- 1 user1`: it really tries to open the port, and on a misconfigured
system it would write 110 to your device. It must show BLOCKED BY QNX (`Permission denied`). Attack 4
(maintenance port) and `unprotected` mode exist only with the simulator: for a real device,
`run-qnx.sh unprotected` refuses to start.

**7. On a secured image** (step 14), even root may not change the port's owner, so `run-qnx.sh` says
the security policy protects the port. Our policy lets `lg_guard_t` reach only the pseudo-terminal
driver (`devc_pty_t`), not your serial driver. Record what your guard needs with
`--secpol=open` (step 14), and add the one `channel_connect` rule for the serial driver's type to
`lg_guard_t` only, never to the agent or plugins *(we have not done this with a real serial driver)*.

**8. Make it the only path.** The guard protects only what goes through it (checklist question 4):
disconnect or remove every other way to send the device commands, and protect the cable between the
guard and the device (step 18).

---

## 18. What you built, and its limits

You built a guard that only lets physically sensible commands through, watches the device on a
real-time thread, restores tampering, isolates the network side and plugins in their own processes,
identifies every caller through the kernel, resists stolen logins, protects different devices by
profile (temperature, pressure or flow), and is backed by a QNX security policy. Along the way you wrote
your own QNX server and client, and protected a device from its spec sheet alone.

Honest limits: the device is simulated, and the real-device path (step 17) has not been tested with
real hardware; timing under QEMU is indicative only; the cable between guard
and device must be physically protected in a real deployment
 (Menth et al., ARES 2026; the authors' PDF link, https://atlas.cs.uni-tuebingen.de/~menth/papers/Menth26i.pdf, was unreachable when we checked on Dec 13 and 14); the guard
trusts the device's own reading; LegacyGuard speaks only Modbus RTU and protects devices with one
controlled value (other protocols, or devices with several coupled values, need more code); the pump and
greenhouse devices are fictional; the base-system rules in the policy are the generated ones, not
reviewed; this is a prototype, not a certified medical device.

**Further reading:** QNX [abilities](https://qnx.com/developers/docs/8.0/com.qnx.doc.security.system/topic/manual/abilities.html),
[security policies](https://qnx.com/developers/docs/8.0/com.qnx.doc.security.system/topic/manual/security_policies.html),
[`mkqnximage`](https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.utilities/topic/m/mkqnximage.html),
and the complete-mediation principle behind the design
([Saltzer & Schroeder, 1975](https://web.mit.edu/saltzer/www/publications/protection/index.html)).

## 19. Troubleshooting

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
| `ssh: No route to host` after switching between the plain and the secured image | Both images use the same network-card address, so `virbr0.status` lists two leases, and the last one is not always the running VM | Try each address it lists (`ssh root@<each-ip> uname -a`); the one that answers is the running VM |
| Real device (step 17): `legacy device does not answer on serial:...` in `/tmp/lg-guard.log` | Wrong Modbus address, baud rate, data format, wiring or register numbers | Check them against the device manual, in that order |
| `deploy.sh`/`run-qnx.sh` say a file or folder is missing after a rebuild | Rebuilding the image wipes `/data` | Deploy again |
| `scp: dest open ... Failure` | QNX will not overwrite a running program | `sh /data/legacyguard/scripts/run-qnx.sh stop` first |
| `run-qnx.sh[16]: syntax error: '(' unexpected` (in your own scripts) | The QNX shell rejected a function named `stop` *(cause unverified)* | Use another name (we use `lg_stop`) |
| Security-policy image: a process prints "cannot create /tmp/lg: Operation not permitted" | Its type has no `channel_connect:devb_t` (the disk) | Add it to the type's rule, rebuild the image |
| Security-policy image: `name_attach: Invalid argument` | No `allow_attach` rule for that type and name | Expected for unknown programs; add a rule only for programs that should serve a name |
| An SSH command that starts LegacyGuard never returns | A background command still holds the session's output | Redirect it: `cmd > log 2>&1 < /dev/null &` |
| Security-policy image: `pidin` does not list `lg_plugin_csv`, but `/tmp/lg/export.csv` keeps growing | Observed on Dec 13; we have not confirmed the cause | It is running: `slay -p lg_plugin_csv` prints its pid, and the dashboard's plugins card counts its calls |
| `check-challenge.sh`: many FAILs after the first one | Each check changes the device's state, so one wrong value cascades | Fix the first FAIL, deploy, run again |
| `localhost:8080` does not open in Windows | The SSH tunnel is not running | `~/legacyguard/scripts/wsl-up.sh` (it starts the VM, LegacyGuard and the tunnel; after an image rebuild, deploy first) |
