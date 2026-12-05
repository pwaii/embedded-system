// net.h — WiFi + NTP + Firebase (anonymous auth, REST writes, SSE streams, outbox upload)
#pragma once

// Start the network task (pinned to core 0). Call once from setup() after g is initialised.
void net_start();

// Print a one-shot diagnostic block to the USB serial log (type "?" in the serial monitor).
void net_print_status();
