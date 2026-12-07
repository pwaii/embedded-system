// main.cpp — ESP32-S3 bridge: UART link to the STM32 (this task) + network task (net.cpp)
//
// Contracts: docs/protocol.md (UART) and docs/cloud.md (Firebase). The ESP32 makes no game
// decisions; it only translates lines <-> database writes (docs/architecture.md §3).
//
// Testing without the STM32: open the USB serial monitor (115200) and type protocol lines,
// e.g.  STATE,-,SETUP,4,60,0,0,60000   — they are handled exactly like lines from the STM32.
// Type  ?  for a status report.
#include <Arduino.h>
#include <sys/time.h>

#include "bridge.h"
#include "config.h"
#include "net.h"
#include "proto.h"
#include "shared.h"

Shared g;

#define LINK Serial1

// ------------------------------------------------------------------ helpers shared with net.cpp

int64_t epoch_ms_or_unknown()
{
    struct timeval tv;
    gettimeofday(&tv, nullptr);
    if (tv.tv_sec < 1700000000) return -1;          // before Nov 2023 => NTP not synced yet
    return (int64_t)tv.tv_sec * 1000 + tv.tv_usec / 1000;
}

void link_queue_line(const char *line)
{
    LineBuf lb;
    size_t n = strnlen(line, PROTO_MAX_LINE);
    memcpy(lb.s, line, n);
    if (n == 0 || lb.s[n - 1] != '\n') {
        if (n >= PROTO_MAX_LINE) return;            // would exceed 64 bytes on the wire
        lb.s[n++] = '\n';
    }
    lb.s[n] = '\0';
    if (xQueueSend(g.uart_tx, &lb, 0) != pdTRUE) Serial.println("[link] tx queue full, line dropped");
}

// ------------------------------------------------------------------ UART output

static void link_send(const char *line)       // line includes '\n'
{
    LINK.print(line);
    Serial.printf("[link] -> STM %s", line);
}

static void link_send_msg(const proto_msg_t *m)
{
    char buf[PROTO_MAX_LINE + 1];
    if (proto_format(m, buf, sizeof buf) > 0) link_send(buf);
}

static void send_hello()
{
    proto_msg_t m = {};
    m.type = PM_HELLO;
    strcpy(m.u.hello.role, "ESP");
    strcpy(m.u.hello.fw, ESP_FW_VERSION);
    link_send_msg(&m);
}

static void send_wifi(bool up)
{
    proto_msg_t m = {};
    m.type = PM_WIFI;
    m.u.wifi.up = up;
    link_send_msg(&m);
}

static void send_ack_turn(uint16_t turn_no)
{
    proto_msg_t m = {};
    m.type = PM_ACK;
    m.u.ack.of = PM_TURN;
    m.u.ack.has_turn = true;
    m.u.ack.turn_no = turn_no;
    link_send_msg(&m);
}

// ERR,<type>,<reason>. For an unknown type we echo the (sanitised) first field, as protocol §2 says.
static void send_err(const char *line, proto_type_t type, proto_err_t reason)
{
    static const char *const REASONS[] = { "PARSE", "RANGE", "BUSY", "UNKNOWN" };
    char tname[12];
    char buf[PROTO_MAX_LINE + 1];

    if (type != PM_INVALID) {
        snprintf(tname, sizeof tname, "%s", proto_type_name(type));
    } else {
        char first[12];
        size_t i = 0;
        while (line[i] && line[i] != ',' && i + 1 < sizeof first) { first[i] = line[i]; i++; }
        first[i] = '\0';
        bridge_safe_token(first, tname, 9);
    }
    snprintf(buf, sizeof buf, "ERR,%s,%s\n", tname, REASONS[reason <= PE_UNKNOWN ? reason : 0]);
    link_send(buf);
}

// ------------------------------------------------------------------ UART input

static void handle_line(const char *line, const char *source)
{
    proto_msg_t m;
    proto_result_t r = proto_parse_line(line, &m);
    OutboxEntry e;

    if (r == PP_EMPTY) return;
    Serial.printf("[link] <- %s %s\n", source, line);
    if (r == PP_TOO_LONG) return;                                   // drop silently
    if (r != PP_OK) {
        if (m.type == PM_ACK || m.type == PM_ERR) return;           // never answer a reply
        send_err(line, m.type, proto_err_from_result(r));
        return;
    }

    switch (m.type) {
    case PM_HELLO:
        if (strcmp(m.u.hello.role, "STM") != 0) break;
        shared_lock();
        bridge_safe_token(m.u.hello.fw, g.fw_stm, sizeof g.fw_stm);
        if (bridge_hello_entry(&m, &e)) outbox_push(&g.outbox, &e);
        shared_unlock();
        g.resend_cfg = true;               // a rebooted STM32 starts from defaults
        break;

    case PM_STATE: {
        char body[sizeof g.status_body];
        shared_lock();
        if (bridge_status_json(&m, g.fw_stm, body, sizeof body)) {
            memcpy(g.status_body, body, sizeof body);
            g.status_dirty = true;                                  // not queued: newest wins
        }
        shared_unlock();
        break;
    }

    case PM_START:
        shared_lock();
        if (bridge_start_entry(&m, g.names_json, epoch_ms_or_unknown(), &e)) outbox_push(&g.outbox, &e);
        shared_unlock();
        break;

    case PM_TURN:
        if (bridge_turn_entry(&m, epoch_ms_or_unknown(), &e)) {
            shared_lock();
            outbox_push(&g.outbox, &e);
            shared_unlock();
        }
        send_ack_turn(m.u.turn.turn_no);   // ACK once queued, also for duplicates (protocol §6.3)
        break;

    case PM_END:
        if (bridge_end_entry(&m, epoch_ms_or_unknown(), &e)) {
            shared_lock();
            outbox_push(&g.outbox, &e);
            shared_unlock();
        }
        break;

    case PM_ACK:
    case PM_ERR:
        break;                             // already logged; STATE is the source of truth (§6.5)

    default:                               // CFG/CMD/WIFI are ESP32 -> STM32 only
        break;
    }
}

#ifndef LOOPBACK_TEST
// ------------------------------------------------------------------ normal firmware

static proto_rx_t rx_link;   // bytes from the STM32
static proto_rx_t rx_usb;    // bytes typed in the USB serial monitor (test injection)

void setup()
{
    Serial.begin(115200);
    delay(300);
    Serial.println("\n[boot] Board Game Turn Timer — ESP32-S3 bridge fw " ESP_FW_VERSION);

    LINK.setRxBufferSize(LINK_RX_BUFFER);
    LINK.begin(LINK_BAUD, SERIAL_8N1, LINK_RX_PIN, LINK_TX_PIN);
    // Hold RX idle-high while the STM32 is in reset and PA9 floats; a low line reads as 0x00.
    gpio_pullup_en((gpio_num_t)LINK_RX_PIN);

    g.lock = xSemaphoreCreateMutex();
    g.uart_tx = xQueueCreate(16, sizeof(LineBuf));
    outbox_init(&g.outbox);
    g.status_dirty = false;
    g.fw_stm[0] = '\0';
    strcpy(g.names_json, "null");
    g.cloud_up = false;
    g.resend_cfg = false;

    proto_rx_init(&rx_link);
    proto_rx_init(&rx_usb);

    send_hello();        // STM32 answers HELLO,STM,... and a full STATE (protocol §5)
    net_start();
}

void loop()
{
    static bool     last_up = false;
    static uint32_t last_hb = 0;

    while (LINK.available()) {
        char c = (char)LINK.read();
        // Noise while the STM32 resets arrives as control bytes. A leading 0x00 would end the
        // C string early, so the line after it (HELLO,STM at boot) looked empty and was dropped.
        if ((unsigned char)c < 0x20 && c != '\n' && c != '\r') {
            Serial.printf("[link] ignored control byte 0x%02x from STM\n", (unsigned char)c);
            continue;
        }
        if (proto_rx_push(&rx_link, c)) handle_line(rx_link.buf, "STM");
    }
    while (Serial.available()) {
        if (proto_rx_push(&rx_usb, (char)Serial.read())) {
            if (strcmp(rx_usb.buf, "?") == 0) net_print_status();
            else handle_line(rx_usb.buf, "USB");
        }
    }

    LineBuf lb;
    while (xQueueReceive(g.uart_tx, &lb, 0) == pdTRUE) link_send(lb.s);

    bool up = g.cloud_up;
    if (up != last_up || millis() - last_hb >= WIFI_HEARTBEAT_MS) {   // on change + every 5 s
        send_wifi(up);
        last_up = up;
        last_hb = millis();
    }

    vTaskDelay(1);
}

#else
// ------------------------------------------------------------------ week-1 loopback test
// Build with:  pio run -e loopback -t upload   and put a jumper wire from GPIO17 to GPIO18.
// Every second it sends "PING,<n>" on Serial1 and prints what comes back.

void net_start() {}
void net_print_status() {}

void setup()
{
    Serial.begin(115200);
    delay(300);
    LINK.begin(LINK_BAUD, SERIAL_8N1, LINK_RX_PIN, LINK_TX_PIN);
    Serial.println("\n[loopback] jumper GPIO17 -> GPIO18, expecting echoes");
}

void loop()
{
    static uint32_t n = 0, last = 0;
    static String got;
    if (millis() - last >= 1000) {
        last = millis();
        LINK.printf("PING,%lu\n", (unsigned long)++n);
    }
    while (LINK.available()) {
        char c = (char)LINK.read();
        if (c == '\n') { Serial.printf("[loopback] echo OK: %s\n", got.c_str()); got = ""; }
        else got += c;
    }
}
#endif
