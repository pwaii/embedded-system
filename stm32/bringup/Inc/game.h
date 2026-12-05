#ifndef GAME_H
#define GAME_H

#include "proto.h"

typedef enum { GAME_OK, GAME_BUSY, GAME_RANGE } game_result_t;
typedef enum { GAME_EDIT_PLAYERS, GAME_EDIT_LIMIT } game_setup_field_t;

typedef struct {
    game_result_t result;
    uint8_t count;
    proto_msg_t messages[3];
} game_events_t;

typedef struct {
    proto_state_t state;
    game_setup_field_t setup_field;
    uint8_t players;
    uint16_t limit_s;
    uint32_t game_id;
    uint32_t next_game_id;
    uint16_t turn_no;
    uint8_t player;
    uint32_t running_since_ms;
    uint32_t elapsed_ms;
    uint32_t last_turn_end_ms;
    uint32_t pressed_elapsed_ms;
    bool turn_lockout;
    bool press_pending;
    bool pressed_while_running;
} game_t;

/* The board supplies the first ID for this boot. Each game consumes one ID. */
void game_init(game_t *game, uint32_t first_game_id);
proto_msg_t game_snapshot(const game_t *game, uint32_t now_ms);

/* The caller handles ACK/ERR, UART output and periodic STATE heartbeats. */
game_events_t game_configure(game_t *game, uint8_t players, uint16_t limit_s, uint32_t now_ms);
game_events_t game_command(game_t *game, proto_cmd_t command, uint32_t now_ms);
game_events_t game_rotate(game_t *game, int32_t detents, uint32_t now_ms);
game_events_t game_encoder_press(game_t *game, uint32_t now_ms);

/* Capture a candidate edge, cancel it on bounce, and resolve a stable press
 * once on release (short) or at the hold threshold (long). */
void game_ky_press(game_t *game, uint32_t pressed_at_ms);
void game_ky_cancel(game_t *game);
game_events_t game_ky_resolve(game_t *game, bool long_press, uint32_t now_ms);

#endif
