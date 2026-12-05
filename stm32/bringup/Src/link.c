#include "link.h"

#include <string.h>

enum { STATE_MS = 1000, RETRY_MS = 500, MAX_SENDS = 3, BRIDGE_TIMEOUT_MS = 12000 };

static bool write_message(link_t *link, link_port_t port, const proto_msg_t *message)
{
    char line[PROTO_MAX_LINE + 1];
    int length = proto_format(message, line, sizeof(line));
    return length > 0 && link->write(link->write_context, port, line, (uint8_t)length);
}

static void remove_outgoing(link_t *link, uint8_t index)
{
    --link->outgoing_count;
    memmove(&link->outgoing[index], &link->outgoing[index + 1],
            (link->outgoing_count - index) * sizeof(link->outgoing[0]));
}

static void queue_bridge(link_t *link, const proto_msg_t *message)
{
    if (link->outgoing_count == LINK_OUTGOING_CAPACITY) {
        /* Keep lifecycle and turn records ahead of redundant snapshots. */
        if (message->type == PM_STATE) {
            return;
        }
        for (uint8_t i = 0; i < link->outgoing_count; ++i) {
            if (link->outgoing[i].type == PM_STATE) {
                remove_outgoing(link, i);
                break;
            }
        }
    }
    if (link->outgoing_count < LINK_OUTGOING_CAPACITY) {
        link->outgoing[link->outgoing_count++] = *message;
    }
}

static void broadcast(link_t *link, const proto_msg_t *message, uint32_t now_ms)
{
    queue_bridge(link, message);
    if (link->usb_telemetry) {
        write_message(link, LINK_USB, message);
    }
    if (message->type == PM_STATE) {
        link->last_state_ms = now_ms;
    }
}

static void send_hello(link_t *link)
{
    const proto_msg_t message = {.type = PM_HELLO, .u.hello = {"STM", PROTO_VERSION}};
    queue_bridge(link, &message);
}

static void send_snapshot(link_t *link, uint32_t now_ms)
{
    proto_msg_t state = game_snapshot(link->game, now_ms);
    broadcast(link, &state, now_ms);
}

void link_init(link_t *link, game_t *game, link_write_fn write, void *context,
               bool usb_telemetry, uint32_t now_ms)
{
    memset(link, 0, sizeof(*link));
    link->game = game;
    link->write = write;
    link->write_context = context;
    link->usb_telemetry = usb_telemetry;
    proto_rx_init(&link->rx);
    send_hello(link);
    send_snapshot(link, now_ms);
}

void link_publish(link_t *link, const game_events_t *events, uint32_t now_ms)
{
    for (uint8_t i = 0; i < events->count; ++i) {
        broadcast(link, &events->messages[i], now_ms);
    }
}

static void remove_pending(link_t *link, uint8_t index)
{
    --link->pending_count;
    memmove(&link->pending[index], &link->pending[index + 1],
            (link->pending_count - index) * sizeof(link->pending[0]));
}

static uint8_t pending_index(const link_t *link, uint16_t turn_no)
{
    for (uint8_t i = 0; i < link->pending_count; ++i) {
        if (link->pending[i].message.u.turn.turn_no == turn_no) {
            return i;
        }
    }
    return link->pending_count;
}

static void reply_err(link_t *link, proto_type_t type, proto_err_t reason)
{
    const proto_msg_t message = {.type = PM_ERR, .u.err = {type, reason}};
    queue_bridge(link, &message);
}

static void reply_game(link_t *link, proto_type_t type, const game_events_t *events, uint32_t now_ms)
{
    if (events->result == GAME_OK) {
        const proto_msg_t message = {.type = PM_ACK, .u.ack = {.of = type}};
        queue_bridge(link, &message);
        link_publish(link, events, now_ms);
    } else {
        reply_err(link, type, events->result == GAME_BUSY ? PE_BUSY : PE_RANGE);
    }
}

static void receive_message(link_t *link, const proto_msg_t *message, uint32_t now_ms)
{
    if (message->type == PM_HELLO && strcmp(message->u.hello.role, "ESP") != 0) {
        return;
    }
    if (now_ms - link->last_bridge_ms >= BRIDGE_TIMEOUT_MS) {
        link->wifi_up = false;
    }
    link->seen_bridge = true;
    link->last_bridge_ms = now_ms;

    switch (message->type) {
    case PM_HELLO:
        link->wifi_up = false;
        send_hello(link);
        send_snapshot(link, now_ms);
        break;
    case PM_CFG: {
        game_events_t events = game_configure(link->game, message->u.cfg.players, message->u.cfg.limit_s, now_ms);
        reply_game(link, PM_CFG, &events, now_ms);
        break;
    }
    case PM_CMD: {
        game_events_t events = game_command(link->game, message->u.cmd.cmd, now_ms);
        reply_game(link, PM_CMD, &events, now_ms);
        break;
    }
    case PM_WIFI:
        link->wifi_up = message->u.wifi.up;
        break;
    case PM_ACK:
        if (message->u.ack.of == PM_TURN && message->u.ack.has_turn) {
            uint8_t index = pending_index(link, message->u.ack.turn_no);
            if (index < link->pending_count) {
                remove_pending(link, index);
            }
        }
        break;
    case PM_ERR:
        break;
    default:
        reply_err(link, message->type, PE_UNKNOWN);
        break;
    }
}

void link_receive(link_t *link, char byte, uint32_t now_ms)
{
    if (byte == '\r' && !link->rx_carriage_return) {
        link->rx_carriage_return = true;
        return;
    }
    /* Only printable ASCII and an optional CR immediately before LF. */
    if (byte != '\n' && (link->rx_carriage_return || (unsigned char)byte < 32U ||
                         (unsigned char)byte > 126U)) {
        link->rx.overflow = true;
        return;
    }
    link->rx_carriage_return = false;
    if (!proto_rx_push(&link->rx, byte)) {
        return;
    }

    proto_msg_t message;
    proto_result_t result = proto_parse_line(link->rx.buf, &message);
    if (result == PP_OK) {
        receive_message(link, &message, now_ms);
    } else if (result != PP_EMPTY && result != PP_TOO_LONG &&
               message.type != PM_ACK && message.type != PM_ERR &&
               strncmp(link->rx.buf, "ACK,", 4) != 0 && strncmp(link->rx.buf, "ERR,", 4) != 0) {
        reply_err(link, message.type, proto_err_from_result(result));
    }
}

void link_rx_lost(link_t *link)
{
    proto_rx_init(&link->rx);
    link->rx.overflow = true;
    link->rx_carriage_return = false;
}

bool link_online(const link_t *link, uint32_t now_ms)
{
    return link->seen_bridge && link->wifi_up && now_ms - link->last_bridge_ms < BRIDGE_TIMEOUT_MS;
}

static void service_pending(link_t *link, uint32_t now_ms)
{
    for (uint8_t i = 0; i < link->pending_count;) {
        link_pending_t *pending = &link->pending[i];
        if (now_ms - pending->sent_at_ms >= RETRY_MS) {
            if (pending->attempts >= MAX_SENDS) {
                remove_pending(link, i);
                continue;
            }
            if (write_message(link, LINK_BRIDGE, &pending->message)) {
                pending->attempts++;
                pending->sent_at_ms = now_ms;
            }
        }
        ++i;
    }
}

void link_service(link_t *link, uint32_t now_ms)
{
    if (link->seen_bridge && now_ms - link->last_bridge_ms >= BRIDGE_TIMEOUT_MS) {
        link->seen_bridge = false;
        link->wifi_up = false;
    }
    if (now_ms - link->last_state_ms >= STATE_MS) {
        send_snapshot(link, now_ms);
    }
    service_pending(link, now_ms);

    while (link->outgoing_count) {
        const proto_msg_t *message = &link->outgoing[0];
        bool turn = message->type == PM_TURN;
        /* ACK,TURN,n has no game ID. Keep at most one outstanding n. */
        if (turn && (link->pending_count == LINK_PENDING_CAPACITY ||
                     pending_index(link, message->u.turn.turn_no) < link->pending_count)) {
            break;
        }
        if (!write_message(link, LINK_BRIDGE, message)) {
            break;
        }
        if (turn) {
            link->pending[link->pending_count++] = (link_pending_t){*message, now_ms, 1};
        }
        remove_outgoing(link, 0);
    }
}
