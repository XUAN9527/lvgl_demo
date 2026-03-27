// Board LCD helper (IDF-only)
#pragma once

#include <stdbool.h>
#include "esp_err.h"
#include "driver/gpio.h"
#include "esp_lcd_panel_io.h"

// Korvo2 v3 LCD configuration from board_def.h
#define LCD_CLK_GPIO                GPIO_NUM_1
#define LCD_MOSI_GPIO               GPIO_NUM_0
#define LCD_DC_GPIO                 GPIO_NUM_2
#define LCD_CTRL_GPIO               BIT(1)  // TCA9554_GPIO_NUM_1
#define LCD_RST_GPIO                BIT(2)  // TCA9554_GPIO_NUM_2
#define LCD_CS_GPIO                 BIT(3)  // TCA9554_GPIO_NUM_3
#define LCD_H_RES                   320
#define LCD_V_RES                   240
#define LCD_SWAP_XY                 (false)
#define LCD_MIRROR_X                (true)
#define LCD_MIRROR_Y                (true)
#define LCD_COLOR_INV               (false)

// 1. 定义触摸中断引脚（对应 TCA9554 的 P4）
#define TP_INT_PIN_BIT   			BIT(4)

/**
 * Initialize the LCD panel and return a panel handle.
 * @param out_panel_handle: pointer to receive created `esp_lcd_panel_handle_t`.
 * @param cb: optional callback passed to esp_lcd panel io config (may be NULL).
 */
esp_err_t board_lcd_init(esp_lcd_panel_handle_t out_panel_handle, void *cb);
void board_lcd_draw_bitmap(int x, int y, int w, int h, const void *data);