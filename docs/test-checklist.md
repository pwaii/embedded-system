# Integration Test Checklist

Run top to bottom before every gate and the demo. Record date + result; anything ❌ becomes a GitHub issue.
`R1–R3` = course requirements (STM32↔NodeMCU processing, 3 sensor/actuator types, Internet + cloud).

| ID | Req | Setup | Steps | Expected | Result |
| --- | --- | --- | --- | --- | --- |
| **Unit / bench** | | | | | |
| T01 | — | PC | `make -C common test` | `0 failed` | ✅ 2026-12-07: 60 passed, 0 failed. Other suites also pass: stm32/tests, esp32/test_host (63 checks), tools, web (8) |
| T02 | R2 | Nucleo + USB | Rotate encoder 10 detents CW, 10 CCW (printf) | count +10 then back to 0, no skipped/extra steps | |
| T03 | R2 | Nucleo | Tap KY-004 20× quickly | exactly 20 short presses, 0 long | |
| T04 | R2 | Nucleo | Hold KY-004 2.5 s | one long press at 2.0 s ± 50 ms, no short press | 🟡 2026-12-07: long press ends the game; 2.0 s timing not measured |
| T05 | R2 | Nucleo | LED test pattern | green, yellow, red, blue, white distinct; blink 2 Hz; breathing smooth | |
| T06 | R2 | Nucleo | 4th module test (only if added, see architecture D7) | behaves as specified in `architecture.md` | |
| T07 | R1 | ESP32 + USB-TTL | `fake_device.py --serial` | every line from sim appears correctly in Firebase | 🟡 2026-12-07: run through the ESP32 USB port instead of USB-TTL; games of 6 and 11 turns stored correctly |
| **Box only (no WiFi)** | | | | | |
| T10 | R1 | Box, ESP32 unplugged | Setup 4 players / 20 s, start, play 8 turns, long-press | all colours seen; ends in OVER; magenta flash every 5 s | 🟡 2026-12-07: long press ends in OVER (`c18e827a`, `c18e827b`), tested with ESP32 connected; colours and magenta flash not checked |
| T11 | — | Box | During a turn pause 10 s, resume, end turn | `TURN` duration excludes the 10 s (check printf/serial) | |
| T12 | — | Box | Let a turn run to 25 s with 20 s limit | red blinking after 20 s; `TURN … ,25xxx,5xxx` | |
| T13 | — | Box | Press KY-004 twice within 300 ms | only one turn ends | |
| T14 | — | Box | Run 30 min with turns every ~10 s | no hang, timing still accurate vs phone stopwatch (± 1 s) | |
| **End-to-end** | | | | | |
| T20 | R1 R3 | Full system | Change config on web Setup page | box goes READY with new values within 2 s; READY chirp | ✅ 2026-12-07: SETUP 4/60 → READY 4/20 within 2 s; chirp not checked |
| T21 | R3 | Full system | Start from web; end 3 turns on box | Live page follows each turn within 1–2 s; 3 turns in `/games/<id>/turns` | ✅ 2026-12-07: game `94199302`, 10 turns t001–t010, players rotate 1→4, overtime correct, `end_reason: USER` |
| T22 | R3 | Full system | Pause / Resume / Reset from web | box obeys within 2 s; RESET writes `end_reason: RESET` | 🟡 2026-12-07: RESET → `end_reason: RESET` (`c18e8279`); Pause/Resume passed with the simulator, not yet checked on the box |
| T23 | R3 | Full system | Change config on web mid-game | box ignores it (`ERR,CFG,BUSY`), game unaffected | |
| T24 | R3 | Full system | Turn hotspot off for 3 turns, then on | box keeps playing; all turns appear after reconnect, none duplicated | |
| T25 | — | Full system | Reset ESP32 (EN button) mid-game | web resumes live updates within ~5 s; game continues | |
| T26 | — | Full system | Unplug box power | web shows "offline" within 5 s | |
| T27 | R3 | Phone on 4G | Open hosted URL on a phone not on the same WiFi | Live/Stats load; sign-in works | |
| T28 | — | Full system | Stats page after a 12-turn game | per-player average, overtime rate and titles match a hand calculation | |
| **Demo readiness** | | | | | |
| T30 | — | Demo room | Connect to room WiFi or hotspot | ESP32 online < 15 s from power-on | 🟡 2026-12-07: online on phone hotspot (2.4 GHz); time from power-on not measured |
| T31 | — | Power bank only | Full demo script | runs within 4:00 | |

## Notes

**2026-12-07**
- Fixed: the ESP32 waited for a body after Firebase's `204 No Content` reply, so each write took about a minute and the web showed "offline" (`b602a5c`).
- Fixed: the rules published in Firebase were older than `firebase/database.rules.json` and rejected `NEXT`. Republished.
- Fixed: after a Nucleo reset the ESP32 lost `HELLO,STM`, so `fw.stm` stayed empty and the box did not get the web config again. PA9 floats during reset and the ESP32 read the low line as a `0x00` byte, which emptied the next line. The ESP32 now enables the GPIO18 pull-up and ignores control bytes. After the fix, RST on the Nucleo gives `HELLO,STM,1.1`, `fw.stm: "1.1"`, and `CFG,4,20` → `ACK,CFG` (box back to READY 4/20).
- Unfinished games in the DB: `94199303` (Nucleo reset mid-game), `f9679be0`, `9f4d9a15`, `8b3a1f80` (older), `9f03c2aa` (typed by hand).
