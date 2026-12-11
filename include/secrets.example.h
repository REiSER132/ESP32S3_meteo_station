#pragma once

// Copy this file to `include/secrets.h` and fill in your credentials.
// `include/secrets.h` is listed in `.gitignore` and will never be committed.

#define WIFI_SSID        "your_wifi_ssid"
#define WIFI_PASS        "your_wifi_password"

#define MQTT_BROKER_URI  "mqtt://192.168.1.100:1883"
#define MQTT_USERNAME    ""   // Leave empty if broker requires no auth
#define MQTT_PASSWORD    ""
#define MQTT_CLIENT_ID   "Sara_Meteo_WROOM"
#define MQTT_TOPIC_PUB   "sara/sensors"

// POSIX TZ string (NOTE: sign is inverted in POSIX! UTC+4 = "UTC-4", MSK UTC+3 = "MSK-3")
#define TIMEZONE_POSIX   "UTC-4"
