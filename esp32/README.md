# esp32/ — WiFi bridge (NET)

ESP32-S3 firmware that connects the STM32 to Firebase: it turns UART lines into database writes,
and changes on the website into UART commands. It makes no game decisions; all game logic is on
the STM32. Contracts: [`docs/protocol.md`](../docs/protocol.md) (UART) and
[`docs/cloud.md`](../docs/cloud.md) (database).

```
STM32 ──UART 115200──► ESP32-S3 ──HTTPS REST──► Firebase RTDB ◄── web
      ◄── CFG/CMD/WIFI/ACK ──   ◄── SSE streams ───  /device/config, /device/command
```

## Files

| File | What it does |
| --- | --- |
| `src/main.cpp` | **link task** (Arduino `loop`, core 1): reads/writes UART, parses lines with `common/proto.c`, replies `ACK,TURN` immediately, sends `WIFI,<0/1>` on change and every 5 s. Never touches the network, so a slow WiFi can't delay the STM32. |
| `src/net.cpp` | **net task** (core 0): WiFi with 2 SSIDs, NTP, Firebase anonymous auth, REST writes, SSE streams on `/device/config` + `/device/command`, outbox upload |
| `src/bridge.cpp` | pure functions: UART message → JSON body + DB path (cloud.md §2). Unit-tested on PC |
| `src/outbox.cpp` | ring buffer (128 entries) of pending writes, uploaded in order; turns survive WiFi loss |
| `src/config.h` | pins, timings, sizes |
| `src/secrets.h` | your WiFi + Firebase keys (git-ignored, copy from `secrets.example.h`) |
| `test_host/` | PC unit tests for `bridge` + `outbox` |

Libraries: Arduino-ESP32 core (WiFi, WiFiMulti, WiFiClientSecure, HTTPClient, Preferences) and
[ArduinoJson 7](https://arduinojson.org). PlatformIO installs everything from `platformio.ini`.
Firebase is accessed with the plain REST API, without a Firebase library, so every request body is
exactly what `cloud.md` specifies.

## Set up and flash

1. Install PlatformIO: the VS Code extension, or `pip install platformio`.
2. Firebase console (do this once for the team project):
   - **Authentication → Sign-in method → Anonymous → Enable**
   - **Realtime Database → Rules**: paste [`firebase/database.rules.json`](../firebase/database.rules.json) → Publish
     (or `firebase deploy --only database`)
3. Secrets:
   ```sh
   cp esp32/secrets.example.h esp32/src/secrets.h
   ```
   Fill in the WiFi SSID/password (2.4 GHz only), the hotspot as `WIFI_SSID_2`, and `FIREBASE_API_KEY` +
   `FIREBASE_DB_URL` from the web app config. These are the same values as in `web/.env.local`.
4. Build + flash + watch logs:
   ```sh
   cd esp32
   pio run -t upload
   pio device monitor
   ```
   If the board has two USB-C ports and you see no logs, use the one marked **USB**, or set
   `-DARDUINO_USB_CDC_ON_BOOT=0` in `platformio.ini` and use the **UART/COM** port.

Wiring: ESP32 **GPIO18 (RX) ← STM32 PA9 (D8)**, **GPIO17 (TX) → STM32 PA10 (D2)**, **GND ↔ GND**.
Power the ESP32 from its own USB port (power bank port 2), not from the Nucleo 5 V pin, because WiFi
current peaks reset it.

### Expected log on boot

```
[boot] Board Game Turn Timer — ESP32-S3 bridge fw 1.0
[link] -> STM HELLO,ESP,1.0
[wifi] connected to my-wifi, ip 192.168.1.23, rssi -58
[auth] signed in anonymously, uid AbC...
[stream /device/config] listening
[stream /device/command] listening
[link] -> STM WIFI,1
```

## Testing

**Unit tests on PC** (no board): `make -C esp32/test_host`, or without make:

```sh
cd esp32/test_host
gcc -std=c99 -I../../common -c ../../common/proto.c -o proto.o
g++ -std=c++17 -I../src -I../../common test_bridge.cpp ../src/bridge.cpp ../src/outbox.cpp proto.o -o test_bridge
./test_bridge          # → OK: 63 checks, 0 failures
```

**ESP32 without the STM32.** Type protocol lines into the serial monitor. They are handled exactly
like lines from the STM32, and replies are printed as `-> STM ...`:

```
HELLO,STM,1.0
STATE,-,SETUP,4,20,0,0,20000         → /device/status updates in the Firebase console
START,9f03c2aa,4,20                  → /games/9f03c2aa/meta
TURN,9f03c2aa,1,1,17250,0            → /games/9f03c2aa/turns/t001, log shows "-> STM ACK,TURN,1"
END,9f03c2aa,1,USER                  → meta.ended_at / end_reason / total_turns
?                                    → status report (wifi, auth, streams, outbox, heap)
```

Then change Setup on the website: the log shows `-> STM CFG,<players>,<limit>`. Press Pause on the
website: the log shows `-> STM CMD,PAUSE` and `/device/command` disappears from the console.

You can also use `python3 tools/fake_device.py --serial <PORT>` through a 3.3 V USB-TTL adapter on GPIO17/18.

**UART loopback (week-1 smoke test).** Put a jumper from GPIO17 to GPIO18, then run
`pio run -e loopback -t upload && pio device monitor`. It prints `echo OK: PING,n` every second.

**Offline queue.** Start a game, then turn the WiFi router/hotspot off. The box sends `WIFI,0`, and
the STM32 gets `ACK,TURN` immediately anyway. Play 3–4 turns; `?` shows `outbox N pending`. Turn
WiFi back on and the turns appear in `/games/<id>/turns` in order, with their original `ended_at`
times.

**Network switch.** With both SSIDs in `secrets.h`, turn off the primary WiFi. Within ~10 s the log
shows `connected to demo-hotspot`.

## How it works (short)

- **STATE → `/device/status`** (PUT whole object, `updated_at` = server time). It is not queued:
  only the newest matters, and if the network is slow the older ones are skipped.
- **START / TURN / END / HELLO → outbox → PATCH/PUT.** An entry is removed only after Firebase
  returns 2xx. A network error or 5xx keeps the entry and retries after 2 s. An entry rejected 3 times
  by the rules is dropped so it can't block the queue. `TURN` is ACKed when it enters the outbox,
  and duplicates are ACKed too. They overwrite the same `tNNN` key, so a retransmit is harmless.
- **Timestamps.** `started_at` / `ended_at` are taken from NTP when the line *arrives*, not when it
  uploads, so queued turns keep their real time. They are `null` if NTP has not synced yet.
- **Config/command.** An SSE event marks the node dirty; the net task then GETs it.
  - `CFG` is sent when `updated_at` or the values change. The initial snapshot at boot counts, but a
    stream reconnect does not.
  - A command is forwarded once and then deleted with `if-match: <ETag>`, so a newer command
    written meanwhile is not lost, and a rebooting ESP32 never replays an old command.
  - The ESP32 polls every 3 s while a stream is down, and every 30 s otherwise.
- **`WIFI,1`** means the last Firebase request succeeded. `WIFI,0` is sent when WiFi or auth is
  down or the network fails.
- **Auth.** The ESP32 signs in anonymously, refreshes the ID token every 50 min, and stores the
  refresh token in NVS so it keeps the same UID across reboots.
- TLS certificates are not verified (`setInsecure()`). This is acceptable for a class demo; a real
  product would pin Google's root CA.
