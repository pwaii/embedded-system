// shared.h — state shared between the two FreeRTOS tasks
//
//   link task (Arduino loop, core 1): UART <-> STM32. Never touches the network, so it always
//       answers within milliseconds (ACK,TURN, WIFI heartbeat) even when WiFi is slow or down.
//   net task  (core 0):               WiFi, NTP, Firebase auth / REST / streams, outbox upload.
//
// Everything below except the queue and cloud_up must be accessed with g.lock held.
#pragma once

#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/semphr.h>

#include "config.h"
#include "outbox.h"
#include "proto.h"

struct LineBuf { char s[PROTO_MAX_LINE + 1]; };   // one UART line including '\n'

struct Shared {
    SemaphoreHandle_t lock;

    Outbox   outbox;                     // START / TURN / END / HELLO writes (link -> net)
    char     status_body[384];           // latest /device/status JSON (only the newest matters)
    bool     status_dirty;
    char     fw_stm[12];                 // from HELLO,STM,<fw>; "" until heard
    char     names_json[NAMES_JSON_LEN]; // /device/config/names as raw JSON (net -> link)

    QueueHandle_t uart_tx;               // LineBuf: CFG / CMD lines to send (net -> link)
    volatile bool cloud_up;              // true = Firebase reachable  -> WIFI,1
    volatile bool resend_cfg;            // STM32 (re)booted: send it the web config again
};

extern Shared g;

static inline void shared_lock()   { xSemaphoreTake(g.lock, portMAX_DELAY); }
static inline void shared_unlock() { xSemaphoreGive(g.lock); }

// Unix epoch ms from NTP, or -1 if the clock has not been synced yet.
int64_t epoch_ms_or_unknown();

// Queue a line for the link task to send to the STM32 (adds '\n' if missing). Never blocks.
void link_queue_line(const char *line);
