// net.cpp — network task: WiFi (2 SSIDs) + NTP + Firebase RTDB over plain REST
//
// Why plain REST instead of a Firebase library: every request body is built by us (bridge.cpp),
// so the JSON is exactly what docs/cloud.md says, and there is no hidden behaviour to debug.
//
//   Auth     Anonymous sign-in via Identity Toolkit, ID token refreshed every 50 min. The refresh
//            token is kept in NVS so the ESP32 keeps the same anonymous UID across reboots.
//   Writes   PUT/PATCH {db}/path.json?auth=<idToken>&print=silent  (keep-alive connection)
//   Streams  Server-Sent Events on /device/config and /device/command. Any put/patch event marks
//            the node dirty; we then GET the node and act on it. Polling is the fallback.
//   Outbox   Uploaded oldest-first; an entry is removed only after the server accepted it.
#ifndef LOOPBACK_TEST

#include "net.h"

#include <Arduino.h>
#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <Preferences.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <WiFiMulti.h>
#include <time.h>

#include "bridge.h"
#include "config.h"
#include "shared.h"

#if __has_include("secrets.h")
#include "secrets.h"
#else
#error "esp32/src/secrets.h is missing: copy esp32/secrets.example.h to esp32/src/secrets.h and fill it in"
#endif

#define LOG(...) Serial.printf(__VA_ARGS__)

// ------------------------------------------------------------------ state (net task only)

static WiFiMulti        wifi_multi;
static WiFiClientSecure rest_tls;
static HTTPClient       http;
static Preferences      prefs;

static String   db_host;            // "turn-timer-default-rtdb.asia-southeast1.firebasedatabase.app"
static String   db_base;            // "https://" + db_host
static String   id_token;
static String   refresh_token;
static String   uid;
static bool     have_token = false;
static uint32_t token_at = 0;
static uint32_t auth_retry_at = 0;

static bool     ntp_started = false;
static bool     cfg_dirty = true;   // fetch /device/config once at boot (initial snapshot)
static bool     cmd_dirty = true;   // and clear out / forward any pending command
static uint32_t last_poll = 0;
static uint32_t upload_retry_at = 0;
static uint32_t sync_retry_at = 0;
static uint32_t head_seq = 0;       // outbox entry currently being retried
static uint8_t  head_fails = 0;

static double   last_cfg_stamp = -1;
static long     last_cfg_players = -1, last_cfg_limit = -1;
static double   last_cmd_ts = -1;

static uint32_t stat_uploads = 0, stat_fail = 0;

// ------------------------------------------------------------------ WiFi + NTP

static void wifi_setup()
{
    WiFi.mode(WIFI_STA);
    WiFi.setAutoReconnect(true);
    wifi_multi.addAP(WIFI_SSID_1, WIFI_PASS_1);
    if (strlen(WIFI_SSID_2) > 0) wifi_multi.addAP(WIFI_SSID_2, WIFI_PASS_2);   // hotspot fallback
}

static bool wifi_ensure()
{
    static uint32_t next_try = 0;
    static bool was_up = false;
    if (WiFi.status() == WL_CONNECTED) {
        if (!was_up) {
            LOG("[wifi] connected to %s, ip %s, rssi %d\n", WiFi.SSID().c_str(),
                WiFi.localIP().toString().c_str(), WiFi.RSSI());
            was_up = true;
            if (!ntp_started) {
                configTzTime(NTP_TZ, NTP_SERVER_1, NTP_SERVER_2);   // SNTP keeps re-syncing itself
                ntp_started = true;
            }
        }
        return true;
    }
    if (was_up) LOG("[wifi] lost connection\n");
    was_up = false;
    g.cloud_up = false;
    if ((int32_t)(millis() - next_try) >= 0) {
        LOG("[wifi] connecting (tries %s%s%s)...\n", WIFI_SSID_1,
            strlen(WIFI_SSID_2) ? " / " : "", WIFI_SSID_2);
        wifi_multi.run(8000);                       // picks the strongest known SSID
        next_try = millis() + 3000;
    }
    return WiFi.status() == WL_CONNECTED;
}

// ------------------------------------------------------------------ Anonymous auth

static bool auth_post(const String &url, const String &body, const char *ctype, JsonDocument &out)
{
    WiFiClientSecure tls;
    tls.setInsecure();                              // no CA bundle on the device (class project)
    HTTPClient h;
    if (!h.begin(tls, url)) return false;
    h.setTimeout(REST_TIMEOUT_MS);
    h.addHeader("Content-Type", ctype);
    int code = h.POST(body);
    String resp = h.getString();
    h.end();
    if (code != 200) {
        LOG("[auth] HTTP %d %s\n", code, resp.substring(0, 160).c_str());
        if (resp.indexOf("ADMIN_ONLY_OPERATION") >= 0 || resp.indexOf("OPERATION_NOT_ALLOWED") >= 0)
            LOG("[auth] -> enable Anonymous sign-in: Firebase console > Authentication > Sign-in method\n");
        if (resp.indexOf("API_KEY_INVALID") >= 0 || resp.indexOf("API key not valid") >= 0)
            LOG("[auth] -> FIREBASE_API_KEY in secrets.h is wrong\n");
        return false;
    }
    return deserializeJson(out, resp) == DeserializationError::Ok;
}

static bool auth_sign_up()
{
    JsonDocument d;
    String url = String("https://identitytoolkit.googleapis.com/v1/accounts:signUp?key=") + FIREBASE_API_KEY;
    if (!auth_post(url, "{\"returnSecureToken\":true}", "application/json", d)) return false;
    id_token = d["idToken"].as<String>();
    refresh_token = d["refreshToken"].as<String>();
    uid = d["localId"].as<String>();
    return id_token.length() > 0;
}

static bool auth_refresh()
{
    JsonDocument d;
    String url = String("https://securetoken.googleapis.com/v1/token?key=") + FIREBASE_API_KEY;
    if (!auth_post(url, String("grant_type=refresh_token&refresh_token=") + refresh_token,
                   "application/x-www-form-urlencoded", d)) return false;
    id_token = d["id_token"].as<String>();
    refresh_token = d["refresh_token"].as<String>();
    uid = d["user_id"].as<String>();
    return id_token.length() > 0;
}

static void streams_close_all();   // below

static bool auth_ensure()
{
    if (have_token && millis() - token_at < TOKEN_REFRESH_MS) return true;
    if ((int32_t)(millis() - auth_retry_at) < 0) return false;

    // Free the other TLS sessions first: an extra handshake on top of three open ones is the
    // most likely moment to run out of heap.
    streams_close_all();
    rest_tls.stop();

    bool ok = false;
    if (refresh_token.length() > 0) ok = auth_refresh();
    if (!ok) ok = auth_sign_up();
    if (!ok) {
        have_token = false;
        g.cloud_up = false;
        auth_retry_at = millis() + 5000;
        return false;
    }
    have_token = true;
    token_at = millis();
    prefs.putString("rt", refresh_token);           // same anonymous UID after reboot
    LOG("[auth] signed in anonymously, uid %s\n", uid.c_str());
    return true;                                    // streams reopen with the new token
}

// ------------------------------------------------------------------ REST

// Returns the HTTP status, or a negative value on a network error.
// resp/etag_out may be NULL. if_match (an ETag) makes the request conditional (412 if changed).
static int rest(const char *method, const char *path, const char *body, String *resp,
                const char *if_match = nullptr, String *etag_out = nullptr)
{
    String url = db_base + path + ".json?auth=" + id_token;
    bool is_write = strcmp(method, "GET") != 0;
    if (is_write && !if_match) url += "&print=silent";   // 204, no echo of the data

    http.setReuse(true);
    if (!http.begin(rest_tls, url)) return -100;
    http.setTimeout(REST_TIMEOUT_MS);
    http.setConnectTimeout(REST_TIMEOUT_MS);
    if (body) http.addHeader("Content-Type", "application/json");
    if (etag_out) http.addHeader("X-Firebase-ETag", "true");
    if (if_match) http.addHeader("if-match", if_match);
    const char *want[] = { "ETag" };
    if (etag_out) http.collectHeaders(want, 1);

    int code = body ? http.sendRequest(method, (uint8_t *)body, strlen(body)) : http.sendRequest(method);
    if (code > 0) {
        // Firebase answers print=silent writes with 204 and no Content-Length on a keep-alive
        // connection: getString() would wait for a body until the server closes the socket.
        String r = code == HTTP_CODE_NO_CONTENT ? String() : http.getString();
        if (resp) *resp = r;
        if (etag_out) *etag_out = http.header("ETag");
        if (code == 401 && (r.indexOf("expired") >= 0 || r.indexOf("invalid") >= 0 || r.indexOf("Invalid") >= 0)) {
            LOG("[rest] token rejected, refreshing\n");
            have_token = false;
        }
        if (code >= 400) LOG("[rest] %s %s -> %d %s\n", method, path, code, r.substring(0, 120).c_str());
    } else {
        LOG("[rest] %s %s -> network error %d (%s)\n", method, path, code, http.errorToString(code).c_str());
    }
    http.end();

    if (code >= 200 && code < 300) { g.cloud_up = true; stat_uploads++; }
    else if (code < 0 || code >= 500) { g.cloud_up = false; stat_fail++; }
    return code;
}

// ------------------------------------------------------------------ SSE streams

class SseStream {
public:
    SseStream(const char *path, bool *dirty) : path_(path), dirty_(dirty) {}

    bool connected() { return state_ != IDLE && tls_.connected(); }

    void close(uint32_t backoff_ms = 0)
    {
        if (state_ != IDLE) tls_.stop();
        state_ = IDLE;
        retry_at_ = millis() + backoff_ms;
    }

    void forget_redirect() { redirect_.clear(); }

    // Call every loop. Connects when allowed, then consumes whatever bytes are available.
    void service()
    {
        if (state_ == IDLE) {
            if ((int32_t)(millis() - retry_at_) >= 0) open();
            return;
        }
        if (!tls_.connected()) {
            LOG("[stream %s] disconnected\n", path_);
            close(2000);
            return;
        }
        uint8_t buf[256];
        int budget = 2048;                          // don't starve the rest of the loop
        while (budget > 0 && tls_.available() > 0) {
            int n = tls_.read(buf, sizeof buf);
            if (n <= 0) break;
            budget -= n;
            last_byte_ = millis();
            for (int i = 0; i < n && state_ != IDLE; i++) on_byte((char)buf[i]);
        }
        if (state_ != IDLE && millis() - last_byte_ > STREAM_IDLE_MS) {
            LOG("[stream %s] silent too long, reconnecting\n", path_);
            close(0);
        }
    }

private:
    enum State { IDLE, STATUS, HEADERS, BODY };
    enum Chunk { CH_SIZE, CH_DATA, CH_DATA_END };

    const char *path_;
    bool       *dirty_;
    WiFiClientSecure tls_;
    State    state_ = IDLE;
    uint32_t retry_at_ = 0, last_byte_ = 0;
    String   line_, event_, location_, redirect_;
    int      http_code_ = 0;
    bool     chunked_ = false;
    Chunk    chunk_state_ = CH_SIZE;
    long     chunk_left_ = 0;

    void open()
    {
        String host = db_host;
        String target = String(path_) + ".json?auth=" + id_token;
        if (redirect_.length()) {                   // https://host/path?query from a 307
            int s = redirect_.indexOf("://");
            int p = redirect_.indexOf('/', s + 3);
            host = redirect_.substring(s + 3, p);
            target = redirect_.substring(p);
        }
        tls_.setInsecure();
        if (!tls_.connect(host.c_str(), 443)) {
            LOG("[stream %s] connect to %s failed\n", path_, host.c_str());
            close(3000);
            return;
        }
        tls_.print(String("GET ") + target + " HTTP/1.1\r\nHost: " + host +
                   "\r\nAccept: text/event-stream\r\nCache-Control: no-cache\r\nConnection: keep-alive\r\n\r\n");
        state_ = STATUS;
        line_ = ""; event_ = ""; location_ = "";
        http_code_ = 0; chunked_ = false; chunk_state_ = CH_SIZE; chunk_left_ = 0;
        last_byte_ = millis();
    }

    // Collect one header/SSE line; returns true when `line_` holds a full line (without CR/LF).
    bool take_line(char c)
    {
        if (c == '\r') return false;
        if (c == '\n') return true;
        if (line_.length() < 200) line_ += c;       // we only need event names / short headers
        return false;
    }

    void on_byte(char c)
    {
        if (state_ == BODY) {
            if (!chunked_) { on_sse_byte(c); return; }
            switch (chunk_state_) {                 // Transfer-Encoding: chunked
            case CH_SIZE:
                if (take_line(c)) {
                    chunk_left_ = strtol(line_.c_str(), nullptr, 16);
                    line_ = "";
                    if (chunk_left_ == 0) { LOG("[stream %s] server ended stream\n", path_); close(1000); return; }
                    chunk_state_ = CH_DATA;
                }
                return;
            case CH_DATA:
                on_sse_byte(c);
                if (--chunk_left_ == 0) chunk_state_ = CH_DATA_END;
                return;
            case CH_DATA_END:                       // the CRLF after each chunk
                if (c == '\n') chunk_state_ = CH_SIZE;
                return;
            }
            return;
        }

        if (!take_line(c)) return;
        String l = line_;
        line_ = "";
        if (state_ == STATUS) {                     // "HTTP/1.1 200 OK"
            int sp = l.indexOf(' ');
            http_code_ = sp > 0 ? l.substring(sp + 1).toInt() : 0;
            state_ = HEADERS;
            return;
        }
        // HEADERS
        if (l.length() == 0) { headers_done(); return; }
        String lower = l;
        lower.toLowerCase();
        if (lower.startsWith("transfer-encoding:") && lower.indexOf("chunked") > 0) chunked_ = true;
        if (lower.startsWith("location:")) { location_ = l.substring(9); location_.trim(); }
    }

    void headers_done()
    {
        if (http_code_ == 200) {
            LOG("[stream %s] listening\n", path_);
            state_ = BODY;
            return;
        }
        if ((http_code_ == 307 || http_code_ == 302) && location_.length()) {
            LOG("[stream %s] redirected\n", path_);
            redirect_ = location_;
            close(0);
            return;
        }
        LOG("[stream %s] HTTP %d\n", path_, http_code_);
        if (http_code_ == 401) have_token = false;
        redirect_.clear();
        close(5000);
    }

    void on_sse_byte(char c)
    {
        if (!take_line(c)) return;
        String l = line_;
        line_ = "";
        if (l.startsWith("event:")) { event_ = l.substring(6); event_.trim(); return; }
        if (l.length() != 0) return;                // "data: ..." — we re-read the node instead
        // blank line = end of one event
        if (event_ == "put" || event_ == "patch") *dirty_ = true;
        else if (event_ == "auth_revoked") { have_token = false; close(0); }
        else if (event_ == "cancel") { LOG("[stream %s] cancelled by rules\n", path_); close(10000); }
        event_ = "";
    }
};

static SseStream stream_cfg("/device/config", &cfg_dirty);
static SseStream stream_cmd("/device/command", &cmd_dirty);

static void streams_close_all()
{
    stream_cfg.close(0); stream_cfg.forget_redirect();
    stream_cmd.close(0); stream_cmd.forget_redirect();
}

// ------------------------------------------------------------------ /device/config -> CFG

static void sync_config()
{
    String resp;
    int code = rest("GET", "/device/config", nullptr, &resp);
    if (code != 200) { cfg_dirty = true; return; }  // retry on a later loop
    cfg_dirty = false;

    JsonDocument d;
    if (deserializeJson(d, resp) != DeserializationError::Ok || d.isNull()) return;

    // cache names for START -> /games/<id>/meta/names
    char names[NAMES_JSON_LEN];
    JsonVariant nv = d["names"];
    if (nv.isNull() || measureJson(nv) >= sizeof names) strcpy(names, "null");
    else serializeJson(nv, names, sizeof names);
    shared_lock();
    strcpy(g.names_json, names);
    shared_unlock();

    long players = d["players"] | 0L;
    long limit_s = d["limit_s"] | 0L;
    double stamp = d["updated_at"] | 0.0;
    if (!bridge_cfg_valid(players, limit_s)) {
        LOG("[cfg] ignoring invalid config players=%ld limit_s=%ld\n", players, limit_s);
        return;
    }
    // Send on every real save from the web (updated_at changes), not on every stream reconnect.
    if (stamp == last_cfg_stamp && players == last_cfg_players && limit_s == last_cfg_limit) return;
    last_cfg_stamp = stamp; last_cfg_players = players; last_cfg_limit = limit_s;

    char line[PROTO_MAX_LINE];
    snprintf(line, sizeof line, "CFG,%ld,%ld", players, limit_s);
    link_queue_line(line);
}

// ------------------------------------------------------------------ /device/command -> CMD

static void sync_command()
{
    String resp, etag;
    int code = rest("GET", "/device/command", nullptr, &resp, nullptr, &etag);
    if (code != 200) { cmd_dirty = true; return; }
    cmd_dirty = false;

    JsonDocument d;
    if (deserializeJson(d, resp) != DeserializationError::Ok || d.isNull()) return;   // no command

    const char *name = d["cmd"] | "";
    double ts = d["ts"] | 0.0;
    proto_cmd_t cmd;
    if (bridge_cmd_from_name(name, &cmd)) {
        if (ts == 0 || ts != last_cmd_ts) {         // never forward the same command twice
            char line[PROTO_MAX_LINE];
            snprintf(line, sizeof line, "CMD,%s", proto_cmd_name(cmd));
            link_queue_line(line);
            last_cmd_ts = ts;
        }
    } else {
        LOG("[cmd] unknown command '%s', deleting\n", name);
    }

    // Consume it so a rebooting ESP32 never replays it (cloud.md §3). if-match: only delete the
    // command we just read — if the web wrote a newer one meanwhile we get 412 and read again.
    int del = rest("DELETE", "/device/command", nullptr, nullptr, etag.length() ? etag.c_str() : nullptr);
    if (del == 412) cmd_dirty = true;
    else if (del < 200 || del >= 300) cmd_dirty = true;
}

// ------------------------------------------------------------------ uploads

static void upload_status()
{
    char body[sizeof g.status_body];
    bool dirty;
    shared_lock();
    dirty = g.status_dirty;
    if (dirty) { memcpy(body, g.status_body, sizeof body); g.status_dirty = false; }
    shared_unlock();
    if (!dirty) return;

    int code = rest("PUT", "/device/status", body, nullptr);
    if (code < 0 || code >= 500 || code == 401) {
        shared_lock();
        g.status_dirty = true;                      // retry (with whatever is newest by then)
        shared_unlock();
        upload_retry_at = millis() + RETRY_BACKOFF_MS;
    }
}

static void upload_outbox()
{
    OutboxEntry e;
    shared_lock();
    bool have = outbox_peek(&g.outbox, &e);
    shared_unlock();
    if (!have) return;

    int code = rest(e.op == OP_PUT ? "PUT" : "PATCH", e.path, e.body, nullptr);
    bool done = code >= 200 && code < 300;

    if (!done && code >= 400 && code < 500) {
        // Rejected by the server (bad data / rules). Retry a few times in case it was an expired
        // token, then drop it so one bad entry can't block every turn behind it.
        if (head_seq != e.seq) { head_seq = e.seq; head_fails = 0; }
        if (++head_fails >= 3) {
            LOG("[outbox] dropping rejected write %s %s\n", e.path, e.body);
            done = true;
        }
    }
    if (done) {
        shared_lock();
        outbox_pop_if(&g.outbox, e.seq);
        shared_unlock();
        head_fails = 0;
    } else {
        upload_retry_at = millis() + RETRY_BACKOFF_MS;
    }
}

// ------------------------------------------------------------------ task

void net_print_status()
{
    shared_lock();
    uint16_t pending = outbox_count(&g.outbox);
    uint32_t dropped = g.outbox.dropped;
    shared_unlock();
    int64_t now = epoch_ms_or_unknown();
    LOG("---- bridge status ----\n");
    LOG("wifi      %s %s rssi %d\n", WiFi.status() == WL_CONNECTED ? "up" : "DOWN",
        WiFi.SSID().c_str(), WiFi.RSSI());
    LOG("ntp       %s\n", now < 0 ? "not synced" : "synced");
    LOG("auth      %s uid %s\n", have_token ? "ok" : "none", uid.c_str());
    LOG("cloud_up  %d   streams cfg=%d cmd=%d\n", g.cloud_up, stream_cfg.connected(), stream_cmd.connected());
    LOG("outbox    %u pending, %lu dropped   uploads ok %lu / failed %lu\n", pending,
        (unsigned long)dropped, (unsigned long)stat_uploads, (unsigned long)stat_fail);
    LOG("heap      %lu free\n", (unsigned long)ESP.getFreeHeap());
}

static void net_task(void *)
{
    String url = FIREBASE_DB_URL;
    if (url.endsWith("/")) url.remove(url.length() - 1);
    int s = url.indexOf("://");
    db_host = s >= 0 ? url.substring(s + 3) : url;
    db_base = "https://" + db_host;

    rest_tls.setInsecure();
    prefs.begin("fb", false);
    refresh_token = prefs.getString("rt", "");
    wifi_setup();

    for (;;) {
        if (!wifi_ensure() || !auth_ensure()) {
            g.cloud_up = false;
            streams_close_all();
            vTaskDelay(pdMS_TO_TICKS(200));
            continue;
        }

        stream_cfg.service();
        stream_cmd.service();

        // Fallback polling: often while a stream is down, rarely otherwise (belt and braces).
        uint32_t every = (stream_cfg.connected() && stream_cmd.connected()) ? POLL_SAFETY_MS : POLL_FALLBACK_MS;
        if (millis() - last_poll >= every) { cfg_dirty = cmd_dirty = true; last_poll = millis(); }

        if (g.resend_cfg) {                         // HELLO,STM: forget what we sent before
            g.resend_cfg = false;
            last_cfg_stamp = -1;
            cfg_dirty = true;
        }

        if ((int32_t)(millis() - sync_retry_at) >= 0) {
            if (cmd_dirty) sync_command();          // commands first: the user is waiting
            if (cfg_dirty) sync_config();
            if (cmd_dirty || cfg_dirty) sync_retry_at = millis() + RETRY_BACKOFF_MS;   // a sync failed
        }

        if ((int32_t)(millis() - upload_retry_at) >= 0) {
            upload_status();
            upload_outbox();
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}

void net_start()
{
    xTaskCreatePinnedToCore(net_task, "net", 20480, nullptr, 1, nullptr, 0);
}

#endif  // LOOPBACK_TEST
