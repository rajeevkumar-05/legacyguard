# Setting up the QNX 8.0 target (QEMU on Windows 11 via WSL2)

Status: **every step below was run end to end on Dec 12, 2026** on a Windows 11 laptop (Intel CPU,
16 GB RAM) and ended with LegacyGuard running on QNX 8.0 in QEMU. Anything not observed directly is
marked *(unverified)*.

Versions used: Ubuntu **24.04.5 LTS** (WSL2), QNX Software Center **2.0.4**, QNX SDP **8.0.5**
(GCC 12.2.0), QEMU **8.2.2**, target reports `QNX legacyguard 8.0.0 ... x86pc x86_64`.

## 1. Free QNX licence (in a browser)

1. Open <https://www.qnx.com/products/everywhere/>. Create a myQNX account ("create a myQNX account":
   email + password, then a profile form with name, organisation, address, phone, and the QNX content
   terms).
2. Return to the same page while logged in, tick "I have read, understood and agree to the terms of
   the QNX Development License Agreement" and click **Submit**.
3. Open the myQNX License Manager, <https://www.qnx.com/account/dashboard/>. The page says the licence
   can take up to 30 minutes to appear; for us it appeared within minutes. The product is
   "QNX Software Development Platform 8.0 - Perpetual - Developer License - Non-Commercial Single-User".
4. Click **Accept License**, then **Click to deploy to user/s → Deploy**, enter your own myQNX email,
   **Save**. Your email now shows under *Users*.
5. Download **QNX Software Center for Linux hosts** (`qnx-setup-2.0.4-202501021438-linux.run`,
   99.8 MB) from <https://www.qnx.com/download/group.html?programid=29178>.

## 2. WSL2 + Ubuntu 24.04

QNX SDP 8.0.5 supports Ubuntu Desktop **24.04 LTS and 22.04 LTS** as Linux hosts, not 26.04
([8.0.5 release notes](https://www.qnx.com/developers/docs/relnotes8.0/com.qnx.doc.release_notes/topic/8.0.5_prod_release_notes/8.0.5_rn.html)).
QNX's own WSL2 guide: <https://qnx.software/en/blog/2026/using-qnx-sdp-with-wsl2-on-windows>.

In PowerShell (asks you to create a Linux username and password):

```powershell
wsl --install -d Ubuntu-24.04
```

In Ubuntu 24.04 (packages from QNX's WSL2 guide: Java for the Software Center window, QEMU, and the
libvirt network `virbr0`):

```bash
sudo apt update && sudo apt install -y default-jre libswt-gtk-4-java qemu-system-x86 bridge-utils net-tools libvirt-clients libvirt-daemon-system
sudo usermod -aG kvm $USER        # then exit and reopen Ubuntu so the group applies
```

Check hardware acceleration is available: `ls -l /dev/kvm` should exist (it did on our Intel laptop).

## 3. QNX Software Center + SDP 8.0 (inside Ubuntu)

```bash
cp /mnt/c/Users/<windows-user>/Downloads/qnx-setup-2.0.4-202501021438-linux.run ~
cd ~ && chmod +x qnx-setup-*.run && ./qnx-setup-2.0.4-202501021438-linux.run
```

- Read the licence (press `q` at `(END)`), type `y` to accept, press Enter for the default path
  `/home/<you>/qnx`. The Software Center window opens (via WSLg) and logs you in.
- **Add Installation...** → expand *QNX® Software Development Platform 8.0* → choose
  **QNX Software Development Platform 8.0.5** (`com.qnx.qnx800.patchset805`). Entries marked
  INACCESSIBLE (QNX OS for Safety, Foundational Vehicle Software Platform) are not covered by the free
  licence; ignore them.
- Set the destination to **`/home/<you>/qnx800`**, keep all packages ticked
  ("Dependency resolution operation status: Success"), leave *Phantom Install* unticked, install.
- If the window is taller than the screen and the Next/Finish buttons are hidden, maximise it
  (double-click its title bar). The download is several GB (`~/qnx800` was 3.5 GB afterwards).

Check:

```bash
source ~/qnx800/qnxsdp-env.sh
qcc -V            # lists 12.2.0,gcc_ntox86_64 (default) among the targets
which mkqnximage  # ~/qnx800/host/common/bin/mkqnximage
```

## 4. Build LegacyGuard

Get the code inside the Linux filesystem:

```bash
git clone https://github.com/rajeevkumar-05/legacyguard.git ~/legacyguard && cd ~/legacyguard
```

(If you copied the folder from Windows instead of cloning, strip Windows line endings first:
`find . -type f \( -name '*.c' -o -name '*.h' -o -name '*.sh' -o -name Makefile -o -name '*.conf' -o -name '*.html' \) -exec sed -i 's/\r$//' {} +`.)

```bash
source ~/qnx800/qnxsdp-env.sh
make              # qcc -Vgcc_ntox86_64 ... -> 6 programs in build/qnx-x86_64/ (lg_guard, lg_agent, ...)
file build/qnx-x86_64/lg_guard   # "interpreter /usr/lib/ldqnx-64.so.2" = a QNX binary
```

## 5. Create and boot the QEMU target

`mkqnximage` builds the image; `--type=qemu` is the default
([mkqnximage docs](https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.utilities/topic/m/mkqnximage.html)).

```bash
ssh-keygen -q -t ed25519 -N '' -f ~/.ssh/id_ed25519      # key for passwordless root SSH
mkdir -p ~/qnx-target && cd ~/qnx-target
mkqnximage --type=qemu --arch=x86_64 --hostname=legacyguard --ssh-ident=$HOME/.ssh/id_ed25519.pub
```

One-time network permission (asks for your Ubuntu password). It makes `/usr/lib/qemu/qemu-bridge-helper`
setuid root and adds `allow virbr0` to `/etc/qemu/bridge.conf`:

```bash
~/qnx800/host/common/mkqnximage/qemu/check-net
```

Boot (headless, KVM-accelerated; console output in `~/qnx-target/output/qemu.out`, which ends with
"Startup complete"):

```bash
setsid nohup mkqnximage --run=-h --noprompt >/tmp/lg-qemu-run.log 2>&1 < /dev/null &
```

`setsid nohup` matters: without it QEMU stopped when the shell that started it ended.
The target gets an address from libvirt's DHCP on `virbr0` (ours: 192.168.122.156):

```bash
cat /var/lib/libvirt/dnsmasq/virbr0.status
```

Images include users `root`, `qnxuser` and `user1`–`user6`, each with its username as password
(mkqnximage docs). `user1`/`user2` have uids 1001/1002, which LegacyGuard uses for the guard and agent.

## 6. Deploy and run

```bash
cd ~/legacyguard
TARGET=root@<target-ip> ./scripts/deploy.sh
ssh root@<target-ip> sh /data/legacyguard/scripts/run-qnx.sh
```

To redeploy, stop LegacyGuard first (`run-qnx.sh stop`): QNX refuses to overwrite a running binary.

Other device profiles run with the same binaries, e.g. the platelet incubator:
`ssh root@<target-ip> "CONF=/data/legacyguard/config/platelet.conf sh /data/legacyguard/scripts/run-qnx.sh"`.
The on-site confirmation panel: `ssh root@<target-ip> sh /data/legacyguard/scripts/panel-qnx.sh status|confirm|cancel`.

Pseudo-terminals are available in the default image (`/dev/ptyp0`), so `LINK=fifo` was not needed.

## 7. Open the dashboard from Windows

The target is on a network inside WSL2, so forward its ports to WSL2's localhost, which Windows can
reach:

```bash
setsid nohup ssh -N -L 8080:127.0.0.1:8080 -L 5020:127.0.0.1:5020 root@<target-ip> >/tmp/lg-tunnel.log 2>&1 < /dev/null &
```

Then open <http://localhost:8080/> in Windows. Port 5020 is the simulated device's maintenance port,
used by attack button 4.

**Shortcut:** steps 5 (boot), 6 (start) and 7 in one command, once the image is built and LegacyGuard
is deployed: `~/legacyguard/scripts/wsl-up.sh` (and `wsl-up.sh down` to stop).

## 8. Hardened image: security policy + secure procfs (optional, verified Dec 12)

Secure procfs is already on: it is the `mkqnximage` default (`--secure-procfs='yes'` in
`mkqnximage --options`; `ls -l /proc/1` shows `----------`). Docs (installed with the SDP):
`~/qnx800/target/qnx/usr/help/eclipse/plugins/com.qnx.doc.security.system/topic/manual/mkqnximage_procfs.html`.

The security policy follows QNX's documented workflow (same folder: `mkqnximage_secpol.html`,
`setup_security_types.html`, `retrieve_security_policy.html`, `secpol_language.html`):

```bash
cp -a ~/qnx-target ~/qnx-target-nosecpol          # keep the plain image
cd ~/qnx-target
mkqnximage --secpol=open --noprompt                # rebuild: secpolgenerate records everything
# boot (step 5); /data was rebuilt, so deploy again (step 6). run-qnx.sh starts each process with
# its own type (on -T lg_guard_t ...) when it finds a policy. Exercise every scenario, then:
ssh root@<target-ip> cat /dev/secpolgenerate/policy > generated.secpol   # not scp (QNX docs)
```

Review the generated rules for the `lg_*_t` types (see the comments marked `LegacyGuard:` in
[`config/legacyguard.secpol`](../config/legacyguard.secpol)), then:

```bash
secpolcompile -o /tmp/check.bin config/legacyguard.secpol    # 0 errors, 1 warning (sshd_t, base system)
mkqnximage --secpol=secure --policy=$HOME/legacyguard/config/legacyguard.secpol --noprompt
# boot, deploy again (new DHCP address: scripts/wsl-up.sh finds it), run
```

Lessons from doing it:
- Rules marked `nonroot` apply to root **and** non-root; to give an ability only during root start-up,
  put it in a rule without `nonroot` (the agent's `network/jailroot`).
- `secpolgenerate` records what happened, including what the **attack demos** did (the agent opening
  the device link and a socket). Those rules must be removed by hand.
- `/tmp` is a link to `/data/var/tmp` (filesystem type `devb_t`). The generator missed
  `channel_connect:devb_t` for our types, apparently because test processes inherited an open
  connection from their shell's output redirection *(our inference, not confirmed in the docs)*;
  added by hand.

## 9. Capture proof for the submission

- `uname -a` on the target: `QNX legacyguard 8.0.0 ... x86pc x86_64`
- `pidin -F '%a %b %N %U %p %J' | grep lg_`: lg_guard uid 1001 (threads 20f/30f), lg_agent uid 1002 (10f)
- `ls -l /tmp/lg/serial0` (`crw------- user1`) and `ls -l /dev/name/local/` (`legacyguard`)
- secpol image: `pidin -f an_ | grep lg_` (types `lg_guard_t`, `lg_agent_t`, `lg_plugin_alarm_t`),
  `ls -l /proc/boot/secpol.bin`, and tests 13-16 of the README
- `ls -l /proc/1` (secure procfs)
- `make` output showing `qcc -Vgcc_ntox86_64`
- Dashboard header "running on QNX 8.0.0 x86pc", and each attack verdict
- Save these as screenshots in `docs/evidence/`.

## Things that went wrong (and the fix)

| Problem | Fix |
|---|---|
| Ubuntu 26.04 was the default WSL distro | Not a supported SDP 8.0.5 host; installed Ubuntu 24.04 alongside |
| myQNX login said "Invalid email address or password" | No account existed yet: register first ("New Member?") |
| Software Center Install button not visible | Window taller than the screen: maximise it |
| `run-qnx.sh[16]: syntax error: '(' unexpected` | The QNX shell rejected a function named `stop`; renamed to `lg_stop` *(cause unverified)* |
| `scp: dest open ... Failure` when redeploying | Binaries were running: `run-qnx.sh stop` first |
| Agent's maintenance-port attack: `socket() ... Operation not permitted` | Expected: the agent has denied and locked all QNX abilities. The bypass is now sent from outside the agent |
| QEMU died when the starting command ended | Start it with `setsid nohup` |
| secpol=secure: agent "cannot listen on port 8080" | Ability removed from a `nonroot` rule also left root; re-added in a root-only rule |
| secpol=secure: typed process "cannot create /tmp/lg: Operation not permitted" | Added `channel_connect:devb_t` (the disk) to the LegacyGuard types |
| New IP address after every image rebuild | `scripts/wsl-up.sh` tries each DHCP lease for the VM's MAC, newest first |
