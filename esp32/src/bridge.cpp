// bridge.cpp — see bridge.h
#include "bridge.h"

#include <stdio.h>
#include <string.h>

#include "config.h"

void bridge_safe_token(const char *s, char *out, size_t outlen)
{
    size_t i = 0;
    if (outlen == 0) return;
    for (; s && *s && i + 1 < outlen; s++) {
        char c = *s;
        bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                  c == '.' || c == '_' || c == '-';
        out[i++] = ok ? c : '_';
    }
    out[i] = '\0';
}

// "1763359200000" or "null"
static void fmt_time(char *dst, size_t n, int64_t ms)
{
    if (ms < 0) snprintf(dst, n, "null");
    else        snprintf(dst, n, "%lld", (long long)ms);
}

static void fmt_gid(char *dst, uint32_t id)
{
    snprintf(dst, 9, "%08lx", (unsigned long)id);
}

static bool fits(int n, size_t len) { return n > 0 && (size_t)n < len; }

bool bridge_status_json(const proto_msg_t *m, const char *fw_stm, char *out, size_t outlen)
{
    char gid[16];
    char stm[16];
    if (m->type != PM_STATE) return false;

    if (m->u.state.has_game) {
        char hex[9];
        fmt_gid(hex, m->u.state.game_id);
        snprintf(gid, sizeof gid, "\"%s\"", hex);
    } else {
        snprintf(gid, sizeof gid, "null");
    }
    if (fw_stm && *fw_stm) {
        char tok[12];
        bridge_safe_token(fw_stm, tok, sizeof tok);
        snprintf(stm, sizeof stm, "\"%s\"", tok);
    } else {
        snprintf(stm, sizeof stm, "null");
    }

    int n = snprintf(out, outlen,
                     "{\"game_id\":%s,\"state\":\"%s\",\"players\":%u,\"limit_s\":%u,"
                     "\"turn_no\":%u,\"player\":%u,\"remaining_ms\":%ld,\"wifi\":true,"
                     "\"fw\":{\"stm\":%s,\"esp\":\"" ESP_FW_VERSION "\"},"
                     "\"updated_at\":{\".sv\":\"timestamp\"}}",
                     gid, proto_state_name(m->u.state.state),
                     (unsigned)m->u.state.players, (unsigned)m->u.state.limit_s,
                     (unsigned)m->u.state.turn_no, (unsigned)m->u.state.player,
                     (long)m->u.state.remaining_ms, stm);
    return fits(n, outlen);
}

bool bridge_start_entry(const proto_msg_t *m, const char *names_json, int64_t now_ms, OutboxEntry *e)
{
    char gid[9], t[24];
    if (m->type != PM_START) return false;
    fmt_gid(gid, m->u.start.game_id);
    fmt_time(t, sizeof t, now_ms);
    if (!names_json || !*names_json) names_json = "null";

    memset(e, 0, sizeof(*e));
    e->op = OP_PATCH;
    if (!fits(snprintf(e->path, sizeof e->path, "/games/%s/meta", gid), sizeof e->path)) return false;
    int n = snprintf(e->body, sizeof e->body,
                     "{\"players\":%u,\"limit_s\":%u,\"names\":%s,\"started_at\":%s}",
                     (unsigned)m->u.start.players, (unsigned)m->u.start.limit_s, names_json, t);
    if (fits(n, sizeof e->body)) return true;

    // names too long for the entry: keep the game, drop the names (web falls back to "Player N")
    n = snprintf(e->body, sizeof e->body,
                 "{\"players\":%u,\"limit_s\":%u,\"names\":null,\"started_at\":%s}",
                 (unsigned)m->u.start.players, (unsigned)m->u.start.limit_s, t);
    return fits(n, sizeof e->body);
}

bool bridge_turn_entry(const proto_msg_t *m, int64_t now_ms, OutboxEntry *e)
{
    char gid[9], t[24];
    if (m->type != PM_TURN) return false;
    fmt_gid(gid, m->u.turn.game_id);
    fmt_time(t, sizeof t, now_ms);

    memset(e, 0, sizeof(*e));
    e->op = OP_PUT;   // key = turn_no, so a retransmitted TURN overwrites itself (protocol §6.3)
    if (!fits(snprintf(e->path, sizeof e->path, "/games/%s/turns/t%03u", gid,
                       (unsigned)m->u.turn.turn_no), sizeof e->path)) return false;
    int n = snprintf(e->body, sizeof e->body,
                     "{\"turn_no\":%u,\"player\":%u,\"duration_ms\":%lu,\"overtime_ms\":%lu,\"ended_at\":%s}",
                     (unsigned)m->u.turn.turn_no, (unsigned)m->u.turn.player,
                     (unsigned long)m->u.turn.duration_ms, (unsigned long)m->u.turn.overtime_ms, t);
    return fits(n, sizeof e->body);
}

bool bridge_end_entry(const proto_msg_t *m, int64_t now_ms, OutboxEntry *e)
{
    char gid[9], t[24];
    if (m->type != PM_END) return false;
    fmt_gid(gid, m->u.end.game_id);
    fmt_time(t, sizeof t, now_ms);

    memset(e, 0, sizeof(*e));
    e->op = OP_PATCH;
    if (!fits(snprintf(e->path, sizeof e->path, "/games/%s/meta", gid), sizeof e->path)) return false;
    int n = snprintf(e->body, sizeof e->body,
                     "{\"ended_at\":%s,\"end_reason\":\"%s\",\"total_turns\":%u}",
                     t, m->u.end.reason == PR_RESET ? "RESET" : "USER", (unsigned)m->u.end.total_turns);
    return fits(n, sizeof e->body);
}

bool bridge_hello_entry(const proto_msg_t *m, OutboxEntry *e)
{
    char tok[12];
    if (m->type != PM_HELLO || strcmp(m->u.hello.role, "STM") != 0) return false;
    bridge_safe_token(m->u.hello.fw, tok, sizeof tok);

    memset(e, 0, sizeof(*e));
    e->op = OP_PATCH;
    snprintf(e->path, sizeof e->path, "/device/status/fw");
    int n = snprintf(e->body, sizeof e->body, "{\"stm\":\"%s\",\"esp\":\"" ESP_FW_VERSION "\"}", tok);
    return fits(n, sizeof e->body);
}

bool bridge_cfg_valid(long players, long limit_s)
{
    return players >= 2 && players <= 6 && limit_s >= 10 && limit_s <= 300 && limit_s % 5 == 0;
}

bool bridge_cmd_from_name(const char *name, proto_cmd_t *out)
{
    static const proto_cmd_t all[] = { PC_START, PC_PAUSE, PC_RESUME, PC_END, PC_RESET, PC_NEXT };
    if (!name) return false;
    for (size_t i = 0; i < sizeof all / sizeof all[0]; i++) {
        if (strcmp(name, proto_cmd_name(all[i])) == 0) { *out = all[i]; return true; }
    }
    return false;
}
