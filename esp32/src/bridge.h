// bridge.h — UART message -> Firebase write, exactly as in docs/cloud.md §2
//
// Pure functions (snprintf only, no Arduino) so they are unit-tested on a PC:
//   g++ -std=c++17 -I../common -Isrc test/host/test_bridge.cpp src/bridge.cpp src/outbox.cpp ../common/proto.c
//
// Time arguments are Unix epoch milliseconds from NTP, or a negative value if NTP has not synced
// yet; in that case the field is written as null (cloud.md: "or null if never synced").
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "outbox.h"
#include "proto.h"

// STATE -> body for PUT /device/status. fw_stm may be NULL (no HELLO from the STM32 yet).
// Returns false if the message is not a STATE or the buffer is too small.
bool bridge_status_json(const proto_msg_t *m, const char *fw_stm, char *out, size_t outlen);

// START -> PATCH /games/<id>/meta {players, limit_s, names, started_at}
// names_json is the raw JSON of /device/config/names (object), or NULL/"" for null.
bool bridge_start_entry(const proto_msg_t *m, const char *names_json, int64_t now_ms, OutboxEntry *e);

// TURN -> PUT /games/<id>/turns/tNNN {turn_no, player, duration_ms, overtime_ms, ended_at}
bool bridge_turn_entry(const proto_msg_t *m, int64_t now_ms, OutboxEntry *e);

// END -> PATCH /games/<id>/meta {ended_at, end_reason, total_turns}
bool bridge_end_entry(const proto_msg_t *m, int64_t now_ms, OutboxEntry *e);

// HELLO,STM,<fw> -> PATCH /device/status/fw {stm}
bool bridge_hello_entry(const proto_msg_t *m, OutboxEntry *e);

// Copy s into out keeping only [A-Za-z0-9._-] (anything else becomes '_'), so a firmware string
// from the UART can never break the JSON we build.
void bridge_safe_token(const char *s, char *out, size_t outlen);

// Validate CFG values against docs/protocol.md §3 (players 2-6, limit 10-300 step 5).
bool bridge_cfg_valid(long players, long limit_s);

// Map a command string from /device/command/cmd to proto_cmd_t. Returns false if unknown.
bool bridge_cmd_from_name(const char *name, proto_cmd_t *out);
