# STM32 timer firmware

The NUCLEO-F411RE runs the Board Game Turn Timer. Consult the [wiring table](../02-hardware-setup.md#L16), [game rules](../docs/architecture.md#4-stm32-state-machine), and [UART contract](../docs/protocol.md) before connecting the modules.

## Build and flash

1. Inspect [`bringup.ioc`](bringup/bringup.ioc) in STM32CubeMX. The project uses STM32CubeF4 v1.28.3 and CubeMX 6.18.1.
2. In STM32CubeIDE select **File → Import → General → Existing Projects into Workspace**. Choose `stm32/bringup/STM32CubeIDE` and leave **Copy projects into workspace** unchecked so the relative links to `Src`, `Drivers` and `common/proto.c` resolve. Build the `bringup` Debug configuration.
3. Connect the ST-LINK USB port with a data cable. Program `stm32/bringup/STM32CubeIDE/Debug/bringup.elf` over ST-LINK/SWD. If you already have the playable HEX, open it in STM32CubeProgrammer and enable verification during download.
4. Open the ST-Link virtual COM port at **115200, 8N1, no flow control**. Reset the board. The playable firmware emits `STATE,-,SETUP,4,60,0,0,60000` and then a fresh `STATE` every second. Close the serial terminal before connecting the same COM port through the web dashboard's **Board · USB read-only** mode.

Project regeneration must retain the application links for `game.c`, `input.c`, `led.c`, `link.c`, `uart_transport.c`, `timer_app.c` and `common/proto.c`, plus the `common/` include path for Debug and Release. The generated `main.c` calls the application from CubeMX user sections.

## Local play

- At power-on, rotate the encoder to choose 2–6 players, then click its switch. Rotate to choose 10–300 seconds in five-second steps and click again to start. The defaults are 4 players and 60 seconds. For a four-player, 20-second bench game, accept the player count and turn eight detents toward the lower time limit. USB telemetry displays the values during setup.
- A short KY-004 press ends the turn. The outgoing duration uses the press edge, and the next timer begins as soon as the release is debounced. The encoder switch pauses or resumes. Hold KY-004 for two seconds to end the game. Press either switch again to return to setup.
- During play, green means more than 30% remains, yellow means 10–30%, and red means under 10%. Overtime blinks red at 2 Hz. The LED breathes blue while paused, pulses blue in READY, and turns white for three seconds at game end. An offline bridge or cloud connection overlays a short magenta flash every five seconds.
- The firmware closes the game at turn 999 to keep records within the UART range. The first game ID per boot mixes the MCU UID with the CPU cycle counter at start. Further games increment the ID. Cross-power-cycle uniqueness is probabilistic.

## Bench checks

`make -C common test` runs the UART library tests. `make -C stm32/tests test` runs game and integration tests covering the game rules, debounced inputs, LED patterns, command responses, retries, heartbeat, and serial recovery.

Set `BOARD_BENCH_MODE` to `1` in [`board_config.h`](bringup/Inc/board_config.h) and rebuild, or flash the bench HEX. The bench image sends raw encoder counts, cumulative detents, and button events to the ST-Link COM port. It cycles green, yellow, red, blue, white, red blink, and blue breathing every two seconds. The playable image reserves USART2 for dashboard messages.

| Check | Pass condition |
| --- | --- |
| Encoder and key (T02–T04) | Ten clockwise and then ten counterclockwise detents return to the starting count. Twenty taps give twenty `KEY SHORT` lines. A 2.5 s hold gives one `KEY LONG` around 2000 ms and no release event. |
| LED (T05) | The five solid colors are distinct. Red blinks at 2 Hz and the blue fade is smooth. |
| Offline game (T10–T14) | With ESP32 unplugged and the playable build flashed, finish eight 20 s turns, check overtime and the 300 ms lockout, verify a 10 s pause is excluded, and run for 30 minutes. |
| Two-board path (T20–T26) | On a separately powered ESP32 with shared ground, verify web config to READY, physical turns to Firebase, valid commands, the BUSY response, Wi-Fi recovery, bridge reboot, and web offline indication. The RGB build signals READY with a blue pulse. |

Verify the KY-004 polarity and the KY-016 common pin before wiring. The build defaults to an active-low KY-004, a common-cathode LED, and four counts per encoder detent. Use `board_config.h` to select the measured count, encoder direction, key polarity, or a common-anode LED. PB6 and PA4 remain available for a course-required module if the TA asks for one.

## ESP32 integration

USART1 on PA9/PA10 is the ESP32 bridge at **115200, 8N1**. USART2 carries read-only telemetry to the PC. The STM32 accepts `CFG`, `CMD`, `WIFI`, `HELLO` and `ACK,TURN,n`. `CMD,NEXT` advances exactly one turn in RUN. The bridge should forward each web `NEXT` once and acknowledge stored or queued turns.

The STM32 starts a turn's 500 ms retry timer when it queues the transmission and stops after three total sends or the matching ACK. It uses bounded UART and retry queues. The v1.1 ACK carries only a turn number, so the STM32 keeps at most one pending transmission of that number and the bridge should acknowledge promptly. The ESP32 owns the Wi-Fi offline outbox. A bridge left unplugged can miss turns after retries expire. For direct bench injection, use a 3.3 V USB-TTL adapter on PA9/PA10 with crossed TX/RX and shared ground. Try `HELLO,ESP,1.1`, `WIFI,1`, `CFG,4,20`, `CMD,START` and `CMD,NEXT`, each followed by newline.
