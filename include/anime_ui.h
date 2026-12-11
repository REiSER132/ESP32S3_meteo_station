#pragma once

#include "config.h"

typedef enum {
    MOOD_HAPPY = 0,
    MOOD_DROWSY,
    MOOD_SLEEPING,
    MOOD_BARO_ALERT,
    MOOD_HOT,
    MOOD_COLD,
    MOOD_DRY,
    MOOD_OFFLINE,
} sara_mood_t;

void anime_ui_init(void);
sara_mood_t anime_ui_compute_mood(const sara_state_t *st, int hour, int minute);
const char *anime_ui_mood_name(sara_mood_t mood);
void anime_ui_render(const sara_state_t *st, int hour, int minute, int second, uint32_t now_ms);
