# Demo video: script and shot list (target 2:45, hard limit under 3:00)

Rules we follow (hackathon rules + our own decisions):
- **Under 3 minutes**, uploaded to YouTube as **public**.
- Shows LegacyGuard **running on QNX 8.0** (the target it was built for: QEMU x86_64).
- **No music**, no third-party logos or brand names on screen. Describe the November 2026 incident
  generically on screen ("a national blood service"); the sources go in the Devpost text, not the video.
- The rules forbid third-party trademarks in the video unless permitted: record the browser in
  full-screen/kiosk mode so no browser logo or toolbar shows, hide the Windows taskbar, close other
  windows and tabs, hide desktop icons and notifications. Crop your email or licence serial out of
  anything that shows them.
- The footage must show the project functioning on the device it was built for: keep the
  "RUNNING ON QNX 8.0.0" badge and the QNX terminal (`uname`, `pidin`) in shot.

Narration is about 340 words, roughly 2:15 at a calm pace (about 150 words a minute, our estimate),
which leaves time for clicks and screen changes. Practise once with a stopwatch.

## Before you record

In Ubuntu 24.04:

```bash
~/legacyguard/scripts/wsl-up.sh                   # boots QNX, starts LegacyGuard, opens the tunnels
```

- Window 1: `http://localhost:8080/` in a browser at full screen (zoom so all three columns fit).
- Window 2: the Academy page, https://rajeevkumar-05.github.io/legacyguard/academy/ (or the local file
  `C:\Users\rajee\legacyguard\docs\academy\index.html`), at full screen. Switch windows with Alt+Tab.
- Window 3: one Ubuntu terminal logged in to the target: `ssh root@<target-ip>` (wsl-up.sh prints the IP).
- If you have clicked attacks before recording, restart for a clean audit log and budget:
  `sh /data/legacyguard/scripts/run-qnx.sh` on the target.
- Do not show GitHub, YouTube or any other third-party site on screen (trademark rule above): show the
  codelab through the Academy page, which is ours.

## Shots

| # | Time | On screen | Narration |
|---|---|---|---|
| 1 | 0:00-0:18 | Title card: "LegacyGuard: physics-aware protection for devices that can't protect themselves". Then a plain text slide: "Nov 2026: attackers raised blood-plasma freezers at a national blood service from -30 °C to +110 °C, through a contractor's remote-monitoring tool." | "In November 2026, attackers told blood-plasma freezers to warm from minus thirty to plus one hundred and ten degrees, through a tool the freezers trusted. Old devices like these can't be patched, and unplugging them loses monitoring and alarms. LegacyGuard keeps them connected, and safe." |
| 2 | 0:18-0:33 | Terminal on the target: `uname -a`, then `pidin -F '%N %U %p' \| grep lg_`. Then the dashboard header "RUNNING ON QNX 8.0.0". | "LegacyGuard runs on QNX 8.0, as separate processes. The guard is the only one wired to the freezer. The web side is treated as untrusted: it can only send requests, by QNX message passing." |
| 3 | 0:33-0:43 | Dashboard: type -32 in the operator panel, Set setpoint → ACCEPTED. Then click attack 1 (110 °C) → REJECTED. | "A normal change is accepted. The attack value is rejected: it is outside the safe range for plasma, whoever sends it." |
| 4 | 0:43-1:00 | Click attack 3 → BLOCKED BY QNX. Click attack 5 → BLOCKED BY QNX. | "Now assume the web side is fully hacked. It tries to grab the freezer's cable: QNX refuses. It tries to open a network connection: refused too. It gave up every privilege at start-up, and a QNX security policy enforces it." |
| 5 | 1:00-1:13 | Click attack 4 (back door) → BYPASS SENT; point at "tamper restores: 1" and the TAMPER line in the audit log. | "An attacker on the device network uses the freezer's forgotten maintenance port. The freezer obeys, but the guard watches it four times a second on a real-time thread and puts it back." |
| 6 | 1:13-1:40 | Click attack 6 → PENDING, show the yellow box. Switch to the terminal: `sh /data/legacyguard/scripts/panel-qnx.sh status`, then `... confirm -27.5` → OK. Back on the dashboard, click attack 7 and let it run → the 4th change REJECTED, budget bar full, "possible misuse" notification. | "What if the attacker has a real login? Changes close to the limit are held until someone at the freezer confirms that exact value. And a stolen login that keeps making small 'safe' changes runs out of budget, and on-call staff are told." |
| 7 | 1:40-1:58 | Terminal: `CONF=/data/legacyguard/config/platelet.conf sh /data/legacyguard/scripts/run-qnx.sh`; dashboard relabels to the platelet incubator; click attack 2 → "agitator off" REJECTED. | "The same binaries protect other old devices. A profile file describes this platelet incubator, with an agitator that must keep running, and even a simulated water pump measured in bar. Only the profile changes." |
| 8 | 1:58-2:10 | Terminal: `sh /data/legacyguard/scripts/run-qnx.sh unprotected`; dashboard: attack 1 → WRITTEN; the temperature turns red and climbs past -25 °C. | "Without LegacyGuard, the same command is simply obeyed, and the plasma starts to warm within seconds." |
| 9 | 2:10-2:35 | Alt+Tab to the Academy page: scroll the level map (Levels 0-7 and Final), open Level 2's message-passing lab and press "server: MsgReceive()", "client: MsgSend(+5)", "server: MsgReply(total)" in turn, then show the final challenge (greenhouse controller). | "To help others revive their own devices, we wrote an eight-level codelab. Readers write their own QNX message-passing server, and finish with a challenge: protect a greenhouse controller from its spec sheet, checked by a script on QNX. Every command was tested on QNX 8.0. The Academy adds quizzes and labs." |
| 10 | 2:35-2:45 | Closing card: "The network can request. Only physics-aware local safety, enforced by QNX, can decide." + repo URL as plain text. | "The network can request. Only physics-aware local safety, enforced by QNX, can decide." |

After recording: restart guarded mode (`sh /data/legacyguard/scripts/run-qnx.sh`).

## Upload checklist

- [ ] Under 3:00 (check the YouTube duration, not your editor's)
- [ ] Visibility: **Public**
- [ ] No music, no third-party logos or brand names visible
- [ ] Title: "LegacyGuard: physics-aware protection for legacy devices on QNX 8.0"
- [ ] Description: one paragraph + the GitHub repo link
- [ ] Paste the YouTube link into the Devpost form and `docs/DEVPOST.md`
