// config.h — pins, timings and sizes for the ESP32-S3 bridge (see docs/architecture.md §5)
#pragma once

#define ESP_FW_VERSION       "1.0"

// UART to STM32 (docs/protocol.md §1): RX=GPIO18 <- STM32 PA9, TX=GPIO17 -> STM32 PA10
#define LINK_RX_PIN          18
#define LINK_TX_PIN          17
#define LINK_BAUD            115200
#define LINK_RX_BUFFER       2048      // bytes; generous so a slow network never drops UART data

// Timings (ms)
#define WIFI_HEARTBEAT_MS    5000      // WIFI,<0|1> every 5 s (protocol §5)
#define REST_TIMEOUT_MS      4000      // one Firebase REST request
#define STREAM_IDLE_MS       70000     // Firebase sends keep-alive every ~30 s; reconnect if silent longer
#define POLL_FALLBACK_MS     3000      // poll config/command this often while a stream is down
#define POLL_SAFETY_MS       30000     // ...and this often even when streams look fine
#define TOKEN_REFRESH_MS     (50UL * 60UL * 1000UL)   // ID tokens live 60 min; refresh at 50
#define RETRY_BACKOFF_MS     2000      // wait after a failed upload before retrying

// Outbox (docs/cloud.md §2): RAM ring buffer of pending writes, flushed in order when online
#define OUTBOX_CAPACITY      128
#define OUTBOX_PATH_LEN      48
#define OUTBOX_BODY_LEN      288       // START with 6 names x 16 chars is ~230 bytes

// Cached /device/config/names JSON copied into /games/<id>/meta at START
#define NAMES_JSON_LEN       200

// NTP (Thailand, UTC+7)
#define NTP_TZ               "ICT-7"
#define NTP_SERVER_1         "pool.ntp.org"
#define NTP_SERVER_2         "time.google.com"
