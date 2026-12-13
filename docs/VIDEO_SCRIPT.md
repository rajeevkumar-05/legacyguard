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

Narration is about 380 words, roughly 2:35 at a calm pace (about 150 words a minute, our estimate).
Practise once with a stopwatch.

## Before you record

In Ubuntu 24.04:

```bash
~/legacyguard/scripts/wsl-up.sh                   # boots QNX, starts LegacyGuard, opens the tunnels
```

Open `http://localhost:8080/` in a browser at full screen (zoom so all three columns fit). Keep one
Ubuntu terminal ready, logged in to the target: `ssh root@<target-ip>` (the IP is printed by wsl-up.sh).
If you have clicked attacks before recording, restart for a clean audit log and budget:
`sh /data/legacyguard/scripts/run-qnx.sh` on the target.

## Shots

| # | Time | On screen | Narration |
|---|---|---|---|
| 1 | 0:00-0:20 | Title card: "LegacyGuard: physics-aware protection for devices that can't protect themselves". Then a plain text slide: "Nov 2026: attackers raised blood-plasma freezers at a national blood service from -30 °C to +110 °C, through a contractor's remote-monitoring tool." | "In November 2026, attackers told blood-plasma freezers to warm from minus thirty to plus one hundred and ten degrees. They came in through a tool the freezers trusted. The freezers obeyed, because nothing knew what a freezer is for. Old devices like these can't be patched. So we protect them from the outside." |
| 2 | 0:20-0:40 | Terminal on the target: `uname -a`, then `pidin -F '%N %U %p' \| grep lg_`. Then the dashboard header "RUNNING ON QNX 8.0.0". | "LegacyGuard runs on QNX 8.0. It is four separate processes. The guard, uid 1001, is the only one wired to the freezer. The web dashboard, uid 1002, is treated as untrusted and can only send requests, by QNX message passing." |
| 3 | 0:40-0:55 | Dashboard: type -32 in the operator panel, Set setpoint → ACCEPTED. Then click attack 1 (110 °C) → REJECTED. | "A normal change is accepted. The attack value is rejected: it is outside the safe range for plasma, whoever sends it." |
| 4 | 0:55-1:15 | Click attack 3 → BLOCKED BY QNX. Click attack 5 → BLOCKED BY QNX. | "Now assume the web side is fully hacked. It tries to grab the freezer's cable: QNX refuses. It tries to open a network connection: QNX refuses that too, because it gave up every privilege at start-up and a QNX security policy enforces it." |
| 5 | 1:15-1:30 | Click attack 4 (back door) → BYPASS SENT; point at "tamper restores: 1" and the TAMPER line in the audit log. | "An attacker on the device network uses the freezer's forgotten maintenance port. The freezer obeys, but the guard watches it four times a second on a real-time thread and puts it back." |
| 6 | 1:30-2:00 | Click attack 6 → PENDING, show the yellow box. Switch to the terminal: `sh /data/legacyguard/scripts/panel-qnx.sh status`, then `... confirm -27.5` → OK. Back on the dashboard, click attack 7 and let it run → the 4th change REJECTED, budget bar full, "possible misuse" notification. | "What if the attacker has a real login? Changes close to the limit are held until someone at the freezer confirms that exact value. And a stolen login that keeps making small 'safe' changes runs out of budget, and on-call staff are told." |
| 7 | 2:00-2:15 | Terminal: `CONF=/data/legacyguard/config/platelet.conf sh /data/legacyguard/scripts/run-qnx.sh`; dashboard relabels to the platelet incubator; click attack 2 → "agitator off" REJECTED. | "The same binaries protect other old devices. A profile file describes this platelet incubator: different range, alarms on both sides, an agitator that must keep running." |
| 8 | 2:15-2:35 | Terminal: `sh /data/legacyguard/scripts/run-qnx.sh unprotected`; dashboard: attack 1 → WRITTEN; the temperature turns red and climbs past -25 °C. | "Without LegacyGuard, the same command is simply obeyed, and the plasma starts to warm within seconds." |
| 9 | 2:35-2:45 | Closing card: "The network can request. Only physics-aware local safety, enforced by QNX, can decide." + repo URL. | "The network can request. Only physics-aware local safety, enforced by QNX, can decide." |

After recording: restart guarded mode (`sh /data/legacyguard/scripts/run-qnx.sh`).

## Upload checklist

- [ ] Under 3:00 (check the YouTube duration, not your editor's)
- [ ] Visibility: **Public**
- [ ] No music, no third-party logos or brand names visible
- [ ] Title: "LegacyGuard: physics-aware protection for legacy devices on QNX 8.0"
- [ ] Description: one paragraph + the GitHub repo link
- [ ] Paste the YouTube link into the Devpost form and `docs/DEVPOST.md`
