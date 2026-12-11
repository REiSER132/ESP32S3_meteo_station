#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "config.h"

void net_mqtt_init(void);
bool net_is_wifi_connected(void);
bool net_is_mqtt_connected(void);
bool net_is_ntp_synced(void);
int8_t net_get_wifi_rssi(void);
void net_mqtt_publish_telemetry(const sara_state_t *st, const char *mood_name);
