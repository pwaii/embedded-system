// Copy to esp32/src/secrets.h (git-ignored) and fill in. Never commit secrets.h.
//   cp esp32/secrets.example.h esp32/src/secrets.h
#pragma once

// Primary + fallback networks. The ESP32 joins whichever is in range (strongest first), and
// switches automatically if one disappears. Fallback = phone hotspot for demo day.
// Leave WIFI_SSID_2 as "" if you only have one network. 2.4 GHz only (ESP32 has no 5 GHz).
#define WIFI_SSID_1      "your-wifi"
#define WIFI_PASS_1      "your-password"
#define WIFI_SSID_2      "demo-hotspot"
#define WIFI_PASS_2      "hotspot-password"

// Firebase project settings (Project settings -> General -> Your apps -> Web app config)
// apiKey and databaseURL from the same config the web uses (web/.env.local).
#define FIREBASE_API_KEY "AIza..."
#define FIREBASE_DB_URL  "https://<project>-default-rtdb.asia-southeast1.firebasedatabase.app"
