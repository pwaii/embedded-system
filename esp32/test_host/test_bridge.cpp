// PC unit tests for the pure parts of the ESP32 bridge (no board needed).
//   cd esp32 && make -C test_host        (or see the g++ line in test_host/Makefile)
// Checks that every UART line becomes exactly the DB write described in docs/cloud.md §2,
// and that the outbox keeps order / drops oldest when full.
#include <stdio.h>
#include <string.h>

#include "bridge.h"
#include "outbox.h"
#include "proto.h"

static int failures = 0, checks = 0;

#define CHECK(cond) do { checks++; if (!(cond)) { failures++; \
    printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); } } while (0)
#define CHECK_STR(a, b) do { checks++; if (strcmp((a), (b)) != 0) { failures++; \
    printf("FAIL %s:%d\n  got:  %s\n  want: %s\n", __FILE__, __LINE__, (a), (b)); } } while (0)

static proto_msg_t parse(const char *line)
{
    proto_msg_t m;
    proto_result_t r = proto_parse_line(line, &m);
    if (r != PP_OK) { printf("FAIL could not parse test line %s (%d)\n", line, (int)r); failures++; }
    return m;
}

static void test_status()
{
    char out[384];
    proto_msg_t m = parse("STATE,9f03c2aa,RUN,4,20,7,3,-2100");
    CHECK(bridge_status_json(&m, "1.0", out, sizeof out));
    CHECK_STR(out, "{\"game_id\":\"9f03c2aa\",\"state\":\"RUN\",\"players\":4,\"limit_s\":20,"
                   "\"turn_no\":7,\"player\":3,\"remaining_ms\":-2100,\"wifi\":true,"
                   "\"fw\":{\"stm\":\"1.0\",\"esp\":\"1.0\"},\"updated_at\":{\".sv\":\"timestamp\"}}");

    m = parse("STATE,-,SETUP,4,60,0,0,60000");
    CHECK(bridge_status_json(&m, nullptr, out, sizeof out));
    CHECK(strstr(out, "\"game_id\":null") != nullptr);
    CHECK(strstr(out, "\"stm\":null") != nullptr);

    // a nasty firmware string can't break the JSON
    CHECK(bridge_status_json(&m, "1\"}x", out, sizeof out));
    CHECK(strstr(out, "\"stm\":\"1__x\"") != nullptr);

    CHECK(!bridge_status_json(&m, "1.0", out, 20));          // too small -> false, no overflow
    m = parse("CFG,3,90");
    CHECK(!bridge_status_json(&m, "1.0", out, sizeof out));  // wrong type
}

static void test_start()
{
    OutboxEntry e;
    proto_msg_t m = parse("START,9f03c2aa,4,20");
    CHECK(bridge_start_entry(&m, "{\"1\":\"Usagi\",\"2\":\"Pinn\"}", 1763359200000LL, &e));
    CHECK(e.op == OP_PATCH);
    CHECK_STR(e.path, "/games/9f03c2aa/meta");
    CHECK_STR(e.body, "{\"players\":4,\"limit_s\":20,\"names\":{\"1\":\"Usagi\",\"2\":\"Pinn\"},"
                      "\"started_at\":1763359200000}");

    CHECK(bridge_start_entry(&m, nullptr, -1, &e));          // no names, no NTP
    CHECK_STR(e.body, "{\"players\":4,\"limit_s\":20,\"names\":null,\"started_at\":null}");

    char huge[600];
    memset(huge, 'x', sizeof huge - 1);
    huge[sizeof huge - 1] = '\0';
    CHECK(bridge_start_entry(&m, huge, 5, &e));              // names too long -> dropped, game kept
    CHECK_STR(e.body, "{\"players\":4,\"limit_s\":20,\"names\":null,\"started_at\":5}");
}

static void test_turn_end_hello()
{
    OutboxEntry e;
    proto_msg_t m = parse("TURN,9f03c2aa,7,3,62100,2100");
    CHECK(bridge_turn_entry(&m, 1763359650000LL, &e));
    CHECK(e.op == OP_PUT);
    CHECK_STR(e.path, "/games/9f03c2aa/turns/t007");
    CHECK_STR(e.body, "{\"turn_no\":7,\"player\":3,\"duration_ms\":62100,\"overtime_ms\":2100,"
                      "\"ended_at\":1763359650000}");

    m = parse("TURN,0000000a,123,1,500,0");
    CHECK(bridge_turn_entry(&m, -1, &e));
    CHECK_STR(e.path, "/games/0000000a/turns/t123");
    CHECK(strstr(e.body, "\"ended_at\":null") != nullptr);

    m = parse("END,9f03c2aa,24,USER");
    CHECK(bridge_end_entry(&m, 1763360400000LL, &e));
    CHECK(e.op == OP_PATCH);
    CHECK_STR(e.path, "/games/9f03c2aa/meta");
    CHECK_STR(e.body, "{\"ended_at\":1763360400000,\"end_reason\":\"USER\",\"total_turns\":24}");

    m = parse("END,9f03c2aa,3,RESET");
    CHECK(bridge_end_entry(&m, -1, &e));
    CHECK_STR(e.body, "{\"ended_at\":null,\"end_reason\":\"RESET\",\"total_turns\":3}");

    m = parse("HELLO,STM,1.0");
    CHECK(bridge_hello_entry(&m, &e));
    CHECK_STR(e.path, "/device/status/fw");
    CHECK_STR(e.body, "{\"stm\":\"1.0\",\"esp\":\"1.0\"}");
    m = parse("HELLO,ESP,1.0");
    CHECK(!bridge_hello_entry(&m, &e));                      // only the STM32's HELLO is stored
}

static void test_cfg_cmd()
{
    CHECK(bridge_cfg_valid(4, 20));
    CHECK(bridge_cfg_valid(2, 10));
    CHECK(bridge_cfg_valid(6, 300));
    CHECK(!bridge_cfg_valid(1, 20));
    CHECK(!bridge_cfg_valid(7, 20));
    CHECK(!bridge_cfg_valid(4, 22));
    CHECK(!bridge_cfg_valid(4, 5));
    CHECK(!bridge_cfg_valid(4, 305));

    proto_cmd_t c;
    CHECK(bridge_cmd_from_name("PAUSE", &c) && c == PC_PAUSE);
    CHECK(bridge_cmd_from_name("NEXT", &c) && c == PC_NEXT);
    CHECK(bridge_cmd_from_name("RESET", &c) && c == PC_RESET);
    CHECK(!bridge_cmd_from_name("pause", &c));
    CHECK(!bridge_cmd_from_name("", &c));
    CHECK(!bridge_cmd_from_name(nullptr, &c));
}

static Outbox q;   // big: keep off the stack

static void test_outbox()
{
    OutboxEntry e = {}, got;
    outbox_init(&q);
    CHECK(!outbox_peek(&q, &got));

    for (int i = 0; i < 3; i++) { snprintf(e.path, sizeof e.path, "/p%d", i); outbox_push(&q, &e); }
    CHECK(outbox_count(&q) == 3);
    CHECK(outbox_peek(&q, &got));
    CHECK_STR(got.path, "/p0");                              // FIFO
    CHECK(!outbox_pop_if(&q, got.seq + 1));                  // wrong seq -> nothing removed
    CHECK(outbox_pop_if(&q, got.seq));
    CHECK(outbox_peek(&q, &got));
    CHECK_STR(got.path, "/p1");

    // fill past capacity: oldest are dropped, order kept
    outbox_init(&q);
    for (int i = 0; i < OUTBOX_CAPACITY + 5; i++) {
        snprintf(e.path, sizeof e.path, "/t%d", i);
        outbox_push(&q, &e);
    }
    CHECK(outbox_count(&q) == OUTBOX_CAPACITY);
    CHECK(q.dropped == 5);
    CHECK(outbox_peek(&q, &got));
    CHECK_STR(got.path, "/t5");

    // an upload in flight whose entry got dropped by a push must not pop the next one
    uint32_t inflight = got.seq;
    outbox_push(&q, &e);                                     // drops /t5
    CHECK(!outbox_pop_if(&q, inflight));
    CHECK(outbox_peek(&q, &got));
    CHECK_STR(got.path, "/t6");
}

int main()
{
    test_status();
    test_start();
    test_turn_end_hello();
    test_cfg_cmd();
    test_outbox();
    printf("%s: %d checks, %d failures\n", failures ? "FAILED" : "OK", checks, failures);
    return failures ? 1 : 0;
}
