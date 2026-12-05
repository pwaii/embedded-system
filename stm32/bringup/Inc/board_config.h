#ifndef BOARD_CONFIG_H
#define BOARD_CONFIG_H

/* Confirm these settings against the actual modules during the bench run. */
#ifndef BOARD_ENCODER_COUNTS_PER_DETENT
#define BOARD_ENCODER_COUNTS_PER_DETENT 4
#endif
#ifndef BOARD_ENCODER_SIGN
#define BOARD_ENCODER_SIGN 1
#endif
#ifndef BOARD_KY_ACTIVE_LOW
#define BOARD_KY_ACTIVE_LOW 1
#endif
#ifndef BOARD_RGB_COMMON_ANODE
#define BOARD_RGB_COMMON_ANODE 0
#endif

/* Bench builds use USART2 for diagnostics and automatically cycle the RGB LED. */
#ifndef BOARD_BENCH_MODE
#define BOARD_BENCH_MODE 0
#endif

#endif
