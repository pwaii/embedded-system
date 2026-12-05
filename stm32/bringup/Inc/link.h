#ifndef LINK_H
#define LINK_H

#include "game.h"

typedef enum { LINK_BRIDGE, LINK_USB } link_port_t;
typedef bool (*link_write_fn)(void *context, link_port_t port, const char *line, uint8_t length);

enum { LINK_OUTGOING_CAPACITY = 20, LINK_PENDING_CAPACITY = 8 };

typedef struct {
    proto_msg_t message;
    uint32_t sent_at_ms;
    uint8_t attempts;
} link_pending_t;

typedef struct {
    game_t *game;
    link_write_fn write;
    void *write_context;
    proto_rx_t rx;
    proto_msg_t outgoing[LINK_OUTGOING_CAPACITY];
    link_pending_t pending[LINK_PENDING_CAPACITY];
    uint8_t outgoing_count;
    uint8_t pending_count;
    uint32_t last_state_ms;
    uint32_t last_bridge_ms;
    bool seen_bridge;
    bool wifi_up;
    bool usb_telemetry;
    bool rx_carriage_return;
} link_t;

void link_init(link_t *link, game_t *game, link_write_fn write, void *context,
               bool usb_telemetry, uint32_t now_ms);
void link_publish(link_t *link, const game_events_t *events, uint32_t now_ms);
void link_receive(link_t *link, char byte, uint32_t now_ms);
void link_rx_lost(link_t *link);
bool link_online(const link_t *link, uint32_t now_ms);
void link_service(link_t *link, uint32_t now_ms);

#endif
