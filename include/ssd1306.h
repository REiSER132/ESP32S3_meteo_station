#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

esp_err_t ssd1306_init(void);
esp_err_t ssd1306_flush(void);
void ssd1306_set_contrast(uint8_t contrast);

void ssd1306_clear(void);
void ssd1306_pixel(int x, int y, bool on);
void ssd1306_hline(int x, int y, int w, bool on);
void ssd1306_vline(int x, int y, int h, bool on);
void ssd1306_line(int x0, int y0, int x1, int y1, bool on);
void ssd1306_rect(int x, int y, int w, int h, bool on);
void ssd1306_fill_rect(int x, int y, int w, int h, bool on);
void ssd1306_circle(int cx, int cy, int r, bool on);
void ssd1306_fill_circle(int cx, int cy, int r, bool on);
void ssd1306_fill_ellipse(int cx, int cy, int rx, int ry, bool on);
void ssd1306_fill_round_rect(int x, int y, int w, int h, int r, bool on);
void ssd1306_char(int x, int y, char c, bool on);
void ssd1306_text(int x, int y, const char *str, bool on);
