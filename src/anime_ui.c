#include "anime_ui.h"
#include "ssd1306.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

// Animation state for silky 60 FPS procedural manga eyes, particles & panel swap
typedef struct {
    float gaze_x;
    float gaze_y;
    float target_gaze_x;
    float target_gaze_y;
    uint32_t next_gaze_ms;

    float blink;          // 0.0 = open, 1.0 = closed
    int blink_dir;        // 0 = idle, 1 = closing, -1 = opening
    int double_blink;
    uint32_t next_blink_ms;

    uint32_t caption_idx;
    uint32_t next_caption_ms;

    float swap_pos;       // 0.0 = face left / tel right, 1.0 = tel left / face right
} anim_ctx_t;

static anim_ctx_t s_anim;

// Swap panels every 5 minutes to prevent OLED burn-in
#define PANEL_SWAP_PERIOD_MS  300000U

static const char *const s_happy_captions[] = {
    "Senpai~",
    "Hehe :3",
    "Baka~",
    "Drink H2O",
    "U ok? :3",
    "Nyaa~",
    "Watching",
    "All good!"
};

static uint32_t fast_rand(void) {
    static uint32_t seed = 0x1337BEEF;
    seed = seed * 1664525U + 1013904223U;
    return seed >> 16;
}

void anime_ui_init(void) {
    s_anim.gaze_x = 0.0f;
    s_anim.gaze_y = 0.0f;
    s_anim.target_gaze_x = 0.0f;
    s_anim.target_gaze_y = 0.0f;
    s_anim.next_gaze_ms = 2000;

    s_anim.blink = 0.0f;
    s_anim.blink_dir = 0;
    s_anim.double_blink = 0;
    s_anim.next_blink_ms = 2800;

    s_anim.caption_idx = 0;
    s_anim.next_caption_ms = 7000;

    s_anim.swap_pos = 0.0f;
}

sara_mood_t anime_ui_compute_mood(const sara_state_t *st, int hour, int minute) {
    if (st->ntp_synced) {
        if (hour >= NIGHT_SLEEP_START_H && hour < NIGHT_SLEEP_END_H) {
            return MOOD_SLEEPING;
        }
        if (hour == (NIGHT_SLEEP_START_H - 1) && minute >= 30) {
            return MOOD_DROWSY;
        }
    }

    if (!st->wifi_connected || !st->mqtt_connected) {
        return MOOD_OFFLINE;
    }

    if (st->bmp_ok && fabsf(st->dp_1h_hpa) >= BARO_ALERT_HPA_1H) {
        return MOOD_BARO_ALERT;
    }

    if (st->aht_ok || st->bmp_ok) {
        if (st->temp_c >= TEMP_HOT_C) return MOOD_HOT;
        if (st->temp_c <= TEMP_COLD_C) return MOOD_COLD;
    }
    if (st->aht_ok && st->hum_pct <= HUM_DRY_PCT) {
        return MOOD_DRY;
    }

    return MOOD_HAPPY;
}

const char *anime_ui_mood_name(sara_mood_t mood) {
    switch (mood) {
        case MOOD_HAPPY:      return "happy";
        case MOOD_DROWSY:     return "drowsy";
        case MOOD_SLEEPING:   return "sleeping";
        case MOOD_BARO_ALERT: return "baro_alert";
        case MOOD_HOT:        return "hot";
        case MOOD_COLD:       return "cold";
        case MOOD_DRY:        return "dry";
        case MOOD_OFFLINE:    return "offline";
        default:              return "unknown";
    }
}

// --- Procedural Manga/Anime Eye & Face Primitives (low-wear, hides burn-in!) ---

static void draw_curved_lash_arc(int cx, int cy, int rx, int curve_h, bool curve_down) {
    for (int dx = -rx; dx <= rx; dx++) {
        float t = (float)dx / (float)rx;
        int dy = (int)roundf((1.0f - t * t) * (float)curve_h);
        int y = curve_down ? (cy + dy) : (cy - dy);
        ssd1306_pixel(cx + dx, y, true);
        ssd1306_pixel(cx + dx, y + 1, true);
    }
}

static void draw_ellipse_outline(int cx, int cy, int rx, int ry, bool on) {
    if (rx <= 0 || ry <= 0) return;
    int steps = (rx + ry) * 3;
    if (steps < 16) steps = 16;
    for (int i = 0; i < steps; i++) {
        float a = (2.0f * 3.1415926f * (float)i) / (float)steps;
        int x = cx + (int)roundf(cosf(a) * (float)rx);
        int y = cy + (int)roundf(sinf(a) * (float)ry);
        ssd1306_pixel(x, y, on);
    }
}

// Hollow/outlined kawaii anime eye: thick curved upper eyelash, sleek lower lash,
// bright iris ring with dual specular sparkles — avoids large solid white slabs!
static void draw_anime_eye(int cx, int cy, int rx, int ry, float gx, float gy,
                           float lid_close, bool is_right, bool teary, bool sparkle) {
    int wing_dir = is_right ? 1 : -1;

    if (lid_close >= 0.90f) {
        // Happy closed-eye arc
        draw_curved_lash_arc(cx, cy + 2, rx - 1, 3, false);
        int wx = cx + wing_dir * rx;
        ssd1306_pixel(wx, cy + 1, true);
        ssd1306_pixel(wx + wing_dir, cy, true);
        return;
    }

    int top_y = cy - ry;
    int bot_y = cy + ry;
    int lid_y = top_y + (int)roundf(lid_close * (float)(ry * 2 - 2));

    // 1. Sleek lower lash arc (always visible below lid)
    for (int dx = -rx + 2; dx <= rx - 2; dx++) {
        float t = (float)dx / (float)rx;
        int ly = cy + (int)roundf(sqrtf(fmaxf(0.0f, 1.0f - t * t)) * (float)ry);
        if (ly > lid_y + 1) {
            ssd1306_pixel(cx + dx, ly, true);
            if (teary) {
                ssd1306_pixel(cx + dx, ly - 1, true);
            }
        }
    }

    // 2. Iris ring + glossy anime highlights (clipped cleanly below upper eyelid!)
    int px = cx + (int)roundf(gx * 3.5f);
    int py = cy + 1 + (int)roundf(gy * 2.5f);
    int irx = rx - 4;
    int iry = ry - 4;

    // Draw iris outer ring + crescent bottom glow
    for (int dy = -iry; dy <= iry; dy++) {
        int y = py + dy;
        if (y <= lid_y + 1 || y >= bot_y) continue;
        for (int dx = -irx; dx <= irx; dx++) {
            float nx = (float)dx / (float)irx;
            float ny = (float)dy / (float)iry;
            float d2 = nx * nx + ny * ny;
            // Ring edge (0.55..1.0) or subtle bottom crescent glow
            bool on_ring = (d2 <= 1.0f && d2 >= 0.52f);
            bool on_glow = (d2 <= 0.52f && ny > 0.35f && (dx + dy) % 2 == 0);
            if (on_ring || on_glow) {
                ssd1306_pixel(px + dx, y, true);
            }
        }
    }

    // Big upper-left specular shine (clipped below lid)
    int hl_x = px - 2;
    int hl_y = py - 3;
    for (int dy = -2; dy <= 2; dy++) {
        if (hl_y + dy <= lid_y + 1) continue;
        for (int dx = -2; dx <= 2; dx++) {
            if (dx * dx + dy * dy <= 4) {
                ssd1306_pixel(hl_x + dx, hl_y + dy, true);
            }
        }
    }

    // Tiny lower-right sparkle catchlight
    if (py + 3 > lid_y + 1 && py + 3 < bot_y) {
        ssd1306_pixel(px + 2, py + 2, true);
        ssd1306_pixel(px + 3, py + 2, true);
        ssd1306_pixel(px + 2, py + 3, true);
    }
    if (sparkle && py - 1 > lid_y + 1) {
        ssd1306_pixel(px + 3, py - 2, true);
    }

    // 3. Thick curved upper eyelash (sweeps down smoothly during blink / drowsy!)
    if (lid_close <= 0.05f) {
        // Full open curved manga upper lash (3px thick at center, tapered at ends)
        for (int dx = -rx; dx <= rx; dx++) {
            float t = (float)dx / (float)rx;
            int uy = cy - (int)roundf(sqrtf(fmaxf(0.0f, 1.0f - t * t)) * (float)ry);
            ssd1306_pixel(cx + dx, uy, true);
            ssd1306_pixel(cx + dx, uy + 1, true);
            if (fabsf(t) < 0.72f) {
                ssd1306_pixel(cx + dx, uy + 2, true);
            }
        }
        // Cute outer eyelash wing
        int wx = cx + wing_dir * rx;
        ssd1306_pixel(wx, cy - 3, true);
        ssd1306_pixel(wx + wing_dir, cy - 4, true);
        ssd1306_pixel(wx + wing_dir * 2, cy - 5, true);
        ssd1306_pixel(wx + wing_dir, cy - 5, true);
    } else {
        // Straight/slightly curved closing upper lid bar
        ssd1306_hline(cx - rx, lid_y, rx * 2 + 1, true);
        ssd1306_hline(cx - rx + 1, lid_y + 1, rx * 2 - 1, true);
        int wx = cx + wing_dir * rx;
        ssd1306_pixel(wx + wing_dir, lid_y - 1, true);
    }
}

static void draw_dizzy_eye(int cx, int cy, int r, float phase) {
    ssd1306_circle(cx, cy, r, true);
    for (float a = 0.0f; a < 11.0f; a += 0.35f) {
        float rad = (a / 11.0f) * (float)(r - 1);
        int x = cx + (int)roundf(cosf(a + phase) * rad);
        int y = cy + (int)roundf(sinf(a + phase) * rad);
        ssd1306_pixel(x, y, true);
    }
}

static void draw_blush(int lx, int rx, int y) {
    for (int i = 0; i < 3; i++) {
        ssd1306_line(lx + i * 3, y + 2, lx + i * 3 + 1, y, true);
        ssd1306_line(rx + i * 3, y + 2, rx + i * 3 + 1, y, true);
    }
}

static void draw_cat_mouth(int cx, int cy, bool open_happy) {
    ssd1306_pixel(cx - 4, cy, true);
    ssd1306_pixel(cx - 3, cy + 1, true);
    ssd1306_pixel(cx - 2, cy + 1, true);
    ssd1306_pixel(cx - 1, cy, true);
    ssd1306_pixel(cx,     cy - 1, true);
    ssd1306_pixel(cx + 1, cy, true);
    ssd1306_pixel(cx + 2, cy + 1, true);
    ssd1306_pixel(cx + 3, cy + 1, true);
    ssd1306_pixel(cx + 4, cy, true);
    if (open_happy) {
        ssd1306_hline(cx - 2, cy + 2, 5, true);
        ssd1306_hline(cx - 1, cy + 3, 3, true);
    }
}

static void draw_wifi_bars(int x, int y, bool connected, int8_t rssi) {
    if (!connected) {
        ssd1306_line(x, y + 1, x + 6, y + 6, true);
        ssd1306_line(x + 6, y + 1, x, y + 6, true);
        return;
    }
    int bars = 1;
    if (rssi > -80) bars = 2;
    if (rssi > -68) bars = 3;
    if (rssi > -55) bars = 4;

    for (int i = 0; i < 4; i++) {
        int h = (i + 1) * 2 - 1;
        int bx = x + i * 2;
        int by = y + (7 - h);
        if (i < bars) {
            ssd1306_vline(bx, by, h, true);
        } else {
            ssd1306_pixel(bx, y + 6, true);
        }
    }
}

// --- Main Render Pipeline (60 FPS) ---

void anime_ui_render(const sara_state_t *st, int hour, int minute, int second, uint32_t now_ms) {
    ssd1306_clear();

    sara_mood_t mood = anime_ui_compute_mood(st, hour, minute);
    float t_sec = (float)now_ms * 0.001f;

    // Smooth Left <-> Right panel swap every 5 minutes (prevents OLED burn-in!)
    float swap_target = ((now_ms / PANEL_SWAP_PERIOD_MS) & 1U) ? 1.0f : 0.0f;
    s_anim.swap_pos += (swap_target - s_anim.swap_pos) * 0.12f;
    if (fabsf(swap_target - s_anim.swap_pos) < 0.005f) {
        s_anim.swap_pos = swap_target;
    }

    // Subtle anti-burn-in pixel shift (+/- 1 px every 2 minutes)
    static const int8_t shift_x_tbl[4] = {0, 1, 0, -1};
    static const int8_t shift_y_tbl[4] = {0, 0, 1, 0};
    uint32_t shift_idx = (now_ms / 120000U) & 3U;
    int sx_off = shift_x_tbl[shift_idx];
    int sy_off = shift_y_tbl[shift_idx];

    // Panel X origins smoothly interpolated during swap:
    // swap=0: face [0..71], divider 72, telemetry [74..127]
    // swap=1: telemetry [0..53], divider 55, face [56..127]
    int face_x0 = (int)roundf(s_anim.swap_pos * 56.0f) + sx_off;
    int tel_x0  = (int)roundf((1.0f - s_anim.swap_pos) * 74.0f) + sx_off;
    int div_x   = (int)roundf(72.0f - s_anim.swap_pos * 17.0f) + sx_off;

    // Update smooth organic blinking
    if (s_anim.blink_dir == 0 && now_ms >= s_anim.next_blink_ms) {
        s_anim.blink_dir = 1;
        s_anim.double_blink = (fast_rand() % 4 == 0) ? 1 : 0;
    }
    if (s_anim.blink_dir == 1) {
        s_anim.blink += 0.24f;
        if (s_anim.blink >= 1.0f) {
            s_anim.blink = 1.0f;
            s_anim.blink_dir = -1;
        }
    } else if (s_anim.blink_dir == -1) {
        s_anim.blink -= 0.18f;
        if (s_anim.blink <= 0.0f) {
            s_anim.blink = 0.0f;
            if (s_anim.double_blink) {
                s_anim.double_blink = 0;
                s_anim.blink_dir = 1;
            } else {
                s_anim.blink_dir = 0;
                s_anim.next_blink_ms = now_ms + 2200 + (fast_rand() % 3500);
            }
        }
    }

    // Update smooth eye gaze target (glances toward telemetry panel whichever side it's on!)
    if (now_ms >= s_anim.next_gaze_ms) {
        uint32_t r = fast_rand() % 10;
        if (r < 4) {
            s_anim.target_gaze_x = 0.0f;
            s_anim.target_gaze_y = 0.0f;
        } else if (r < 7) {
            s_anim.target_gaze_x = (swap_target > 0.5f) ? -1.0f : 1.0f;
            s_anim.target_gaze_y = ((int)(fast_rand() % 3) - 1) * 0.5f;
        } else {
            s_anim.target_gaze_x = ((int)(fast_rand() % 3) - 1) * 0.9f;
            s_anim.target_gaze_y = ((int)(fast_rand() % 3) - 1) * 0.6f;
        }
        s_anim.next_gaze_ms = now_ms + 1800 + (fast_rand() % 2800);
    }
    s_anim.gaze_x += (s_anim.target_gaze_x - s_anim.gaze_x) * 0.12f;
    s_anim.gaze_y += (s_anim.target_gaze_y - s_anim.gaze_y) * 0.12f;

    // Rotate cheeky daytime captions
    if (now_ms >= s_anim.next_caption_ms) {
        s_anim.caption_idx = (s_anim.caption_idx + 1) % (sizeof(s_happy_captions) / sizeof(s_happy_captions[0]));
        s_anim.next_caption_ms = now_ms + 7500;
    }

    int bob_y = (int)roundf(sinf(t_sec * (mood == MOOD_SLEEPING ? 1.4f : 2.6f)) * 1.3f);
    int jitter_x = (mood == MOOD_COLD) ? ((now_ms / 45) % 2 ? 1 : -1) : 0;

    int face_cx = face_x0 + 35 + jitter_x;
    int eye_lx  = face_x0 + 19 + jitter_x;
    int eye_rx  = face_x0 + 51 + jitter_x;
    int eye_y   = 23 + bob_y + sy_off;
    int mouth_y = 42 + bob_y + sy_off;

    const char *caption = s_happy_captions[s_anim.caption_idx];

    // =====================================================
    // ANIME FACE PANEL (72 px wide, starts at face_x0)
    // =====================================================
    switch (mood) {
        case MOOD_SLEEPING: {
            draw_curved_lash_arc(eye_lx, eye_y + 2, 10, 4, true);
            draw_curved_lash_arc(eye_rx, eye_y + 2, 10, 4, true);
            draw_blush(face_x0 + 8, face_x0 + 54, eye_y + 11);

            int mr = (sinf(t_sec * 1.4f) > 0.2f) ? 2 : 1;
            ssd1306_circle(face_cx, mouth_y, mr, true);

            float z1 = fmodf(t_sec * 10.0f, 22.0f);
            float z2 = fmodf(t_sec * 10.0f + 11.0f, 22.0f);
            int zx1 = face_x0 + 56 + (int)(sinf(t_sec * 3.0f) * 2.0f);
            int zy1 = 18 - (int)z1;
            int zx2 = face_x0 + 62 - (int)(sinf(t_sec * 3.0f) * 2.0f);
            int zy2 = 20 - (int)z2;
            if (zy1 >= 0 && zy1 < 20) ssd1306_char(zx1, zy1, 'Z', true);
            if (zy2 >= 0 && zy2 < 20) ssd1306_char(zx2, zy2, 'z', true);

            caption = "Zzz...";
            break;
        }

        case MOOD_DROWSY: {
            float lid = 0.50f + s_anim.blink * 0.50f;
            draw_anime_eye(eye_lx, eye_y, 11, 12, s_anim.gaze_x * 0.4f, 0.3f, lid, false, false, false);
            draw_anime_eye(eye_rx, eye_y, 11, 12, s_anim.gaze_x * 0.4f, 0.3f, lid, true, false, false);
            ssd1306_circle(face_cx, mouth_y, 2, true);
            caption = "Go sleep!";
            break;
        }

        case MOOD_BARO_ALERT: {
            draw_dizzy_eye(eye_lx, eye_y, 10, t_sec * 6.0f);
            draw_dizzy_eye(eye_rx, eye_y, 10, -t_sec * 6.0f);
            ssd1306_line(eye_lx - 8, eye_y - 11, eye_lx + 6, eye_y - 14, true);
            ssd1306_line(eye_rx + 8, eye_y - 11, eye_rx - 6, eye_y - 14, true);
            for (int dx = -6; dx <= 6; dx++) {
                int my = mouth_y + 1 + (int)roundf(sinf((float)dx * 0.9f + t_sec * 8.0f) * 1.5f);
                ssd1306_pixel(face_cx + dx, my, true);
            }
            int sy = 6 + ((int)(t_sec * 18.0f) % 14);
            ssd1306_fill_circle(face_x0 + 65, sy, 2, true);
            ssd1306_pixel(face_x0 + 65, sy - 3, true);
            caption = "BARO ALERT";
            break;
        }

        case MOOD_HOT: {
            float lid = 0.42f + s_anim.blink * 0.58f;
            draw_anime_eye(eye_lx, eye_y, 11, 11, 0.0f, 0.3f, lid, false, false, false);
            draw_anime_eye(eye_rx, eye_y, 11, 11, 0.0f, 0.3f, lid, true, false, false);
            draw_ellipse_outline(face_cx, mouth_y + 1, 4, 3, true);
            int sy1 = 4 + ((int)(t_sec * 22.0f) % 18);
            ssd1306_fill_circle(face_x0 + 64, sy1, 2, true);
            ssd1306_pixel(face_x0 + 64, sy1 - 3, true);
            caption = "Atsui~!";
            break;
        }

        case MOOD_COLD: {
            ssd1306_line(eye_lx - 8, eye_y - 6, eye_lx + 6, eye_y, true);
            ssd1306_line(eye_lx + 6, eye_y, eye_lx - 8, eye_y + 6, true);
            ssd1306_line(eye_lx - 8, eye_y - 5, eye_lx + 5, eye_y, true);

            ssd1306_line(eye_rx + 8, eye_y - 6, eye_rx - 6, eye_y, true);
            ssd1306_line(eye_rx - 6, eye_y, eye_rx + 8, eye_y + 6, true);
            ssd1306_line(eye_rx + 8, eye_y - 5, eye_rx - 5, eye_y, true);

            for (int dx = -6; dx <= 6; dx++) {
                int my = mouth_y + ((dx % 2) ? 1 : -1);
                ssd1306_pixel(face_cx + dx, my, true);
            }
            for (int i = 0; i < 4; i++) {
                int fx = face_x0 + ((i * 19 + 5) % 68);
                int fy = ((int)(t_sec * (14.0f + i * 3.0f)) + i * 17) % 52;
                ssd1306_pixel(fx, fy, true);
                ssd1306_pixel(fx + 1, fy, true);
                ssd1306_pixel(fx, fy + 1, true);
            }
            caption = "Samui~!";
            break;
        }

        case MOOD_DRY: {
            float lid = 0.35f + s_anim.blink * 0.65f;
            draw_anime_eye(eye_lx, eye_y, 11, 11, s_anim.gaze_x, 0.0f, lid, false, false, false);
            draw_anime_eye(eye_rx, eye_y, 11, 11, s_anim.gaze_x, 0.0f, lid, true, false, false);
            ssd1306_hline(face_cx - 4, mouth_y, 9, true);
            caption = "Dry air!";
            break;
        }

        case MOOD_OFFLINE: {
            draw_anime_eye(eye_lx, eye_y, 11, 12, 0.0f, 0.2f, s_anim.blink, false, true, false);
            draw_anime_eye(eye_rx, eye_y, 11, 12, 0.0f, 0.2f, s_anim.blink, true, true, false);
            ssd1306_line(eye_lx - 8, eye_y - 11, eye_lx + 5, eye_y - 14, true);
            ssd1306_line(eye_rx + 8, eye_y - 11, eye_rx - 5, eye_y - 14, true);
            int ty = eye_y + 12 + ((int)(t_sec * 20.0f) % 14);
            ssd1306_fill_circle(eye_lx - 4, ty, 1, true);
            ssd1306_fill_circle(eye_rx + 4, ty, 1, true);
            draw_curved_lash_arc(face_cx, mouth_y + 2, 5, 2, false);
            caption = st->wifi_connected ? "MQTT..?" : "No WiFi!";
            break;
        }

        case MOOD_HAPPY:
        default: {
            draw_anime_eye(eye_lx, eye_y, 11, 13, s_anim.gaze_x, s_anim.gaze_y, s_anim.blink, false, false, true);
            draw_anime_eye(eye_rx, eye_y, 11, 13, s_anim.gaze_x, s_anim.gaze_y, s_anim.blink, true, false, true);
            draw_blush(face_x0 + 7, face_x0 + 54, eye_y + 12);

            bool grin = ((now_ms / 4000) % 3 == 0);
            draw_cat_mouth(face_cx, mouth_y, grin);

            if ((now_ms / 1500) % 2 == 0) {
                int sx = face_x0 + 64;
                int sy = 6 + (int)roundf(sinf(t_sec * 5.0f) * 2.0f) + sy_off;
                ssd1306_hline(sx - 2, sy, 5, true);
                ssd1306_vline(sx, sy - 2, 5, true);
            }
            break;
        }
    }

    int cap_len = 0;
    while (caption[cap_len] != '\0') cap_len++;
    int cap_x = face_x0 + (72 - cap_len * 6) / 2;
    ssd1306_text(cap_x, 55 + sy_off, caption, true);

    // =====================================================
    // VERTICAL DIVIDER
    // =====================================================
    ssd1306_vline(div_x, 0, 64, true);

    // =====================================================
    // TELEMETRY PANEL (54 px wide, starts at tel_x0)
    // =====================================================
    char line[16];
    int rx = tel_x0 + 1;

    // Row 0: Clean Clock HH:MM + 60 FPS alive heartbeat
    if (st->ntp_synced) {
        char sep = ((now_ms / 500) % 2 == 0) ? ':' : ' ';
        snprintf(line, sizeof(line), "%02d%c%02d", hour, sep, minute);
    } else {
        snprintf(line, sizeof(line), "S.A.R.A");
    }
    ssd1306_text(rx + 2, 1 + sy_off, line, true);
    ssd1306_hline(tel_x0, 9 + sy_off, 54, true);

    int hb_y = 2 + sy_off + (int)roundf((sinf(t_sec * 8.0f) + 1.0f) * 2.0f);
    ssd1306_fill_rect(tel_x0 + 49, hb_y, 3, 2, true);

    // Row 1: Temperature
    if (st->aht_ok || st->bmp_ok) {
        snprintf(line, sizeof(line), "T:%4.1fC", st->temp_c);
    } else {
        snprintf(line, sizeof(line), "T:--.-C");
    }
    ssd1306_text(rx, 11 + sy_off, line, true);

    // Row 2: Humidity
    if (st->aht_ok) {
        snprintf(line, sizeof(line), "H:%4.1f%%", st->hum_pct);
    } else {
        snprintf(line, sizeof(line), "H:--.-%%");
    }
    ssd1306_text(rx, 20 + sy_off, line, true);

    // Row 3: Pressure (mmHg / hPa alternating every 6s)
    if (st->bmp_ok) {
        if ((now_ms / 6000) % 2 == 0) {
            snprintf(line, sizeof(line), "P:%3.0fmm", st->press_mmhg);
        } else {
            snprintf(line, sizeof(line), "%4.0fhPa", st->press_hpa);
        }
    } else {
        snprintf(line, sizeof(line), "P:---mm");
    }
    ssd1306_text(rx, 29 + sy_off, line, true);

    // Row 4: 1-Hour Barometric Delta (Headache Oracle!)
    if (st->bmp_ok) {
        snprintf(line, sizeof(line), "dP:%+4.1f", st->dp_1h_hpa);
    } else {
        snprintf(line, sizeof(line), "dP:----");
    }
    ssd1306_text(rx, 38 + sy_off, line, true);

    // Row 5: Alternates Dew Point / BMP Temp / Live FPS
    uint32_t sub_page = (now_ms / 5000) % 3;
    if (sub_page == 0 && st->aht_ok) {
        snprintf(line, sizeof(line), "D:%4.1fC", st->dew_point_c);
    } else if (sub_page == 1 && st->bmp_ok) {
        snprintf(line, sizeof(line), "B:%4.1fC", st->temp_bmp_c);
    } else {
        snprintf(line, sizeof(line), "FPS:%2lu", (unsigned long)st->fps);
    }
    ssd1306_text(rx, 47 + sy_off, line, true);

    // Row 6: Status bar (Wi-Fi RSSI bars + MQTT + live pulse)
    ssd1306_hline(tel_x0, 54 + sy_off, 54, true);
    draw_wifi_bars(rx, 56 + sy_off, st->wifi_connected, st->wifi_rssi);
    ssd1306_text(tel_x0 + 12, 56 + sy_off, st->mqtt_connected ? "MQ:OK" : "MQ:--", true);

    int pulse_x = tel_x0 + 45 + (int)((now_ms / 80) % 8);
    ssd1306_fill_rect(pulse_x, 60 + sy_off, 2, 2, true);

    (void)second;
}
