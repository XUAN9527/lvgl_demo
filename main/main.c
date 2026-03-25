#include "lvgl.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "board_lcd.h"

// 双缓冲，每块 40 行
#define BUF_HEIGHT 40
static lv_disp_draw_buf_t draw_buf;
static lv_color_t buf1[320 * BUF_HEIGHT];
static lv_color_t buf2[320 * BUF_HEIGHT];

static esp_lcd_panel_handle_t panel; // LCD panel handle 全局保存

// flush 回调
void my_flush_cb(lv_disp_drv_t *drv, const lv_area_t *area, lv_color_t *color_map)
{
    int w = area->x2 - area->x1 + 1;
    int h = area->y2 - area->y1 + 1;

    // 同步写入 LCD
    board_lcd_draw_bitmap(area->x1, area->y1, w, h, color_map);

    // 通知 LVGL 已经刷新完成
    lv_disp_flush_ready(drv);
}

void app_main(void)
{
    lv_init();

    // 初始化 LCD
    board_lcd_init(&panel, NULL);

    // 初始化双缓冲
    lv_disp_draw_buf_init(&draw_buf, buf1, buf2, 320 * BUF_HEIGHT);

    // LVGL 显示驱动配置
    lv_disp_drv_t disp_drv;
    lv_disp_drv_init(&disp_drv);

    disp_drv.flush_cb = my_flush_cb;
    disp_drv.draw_buf = &draw_buf;
    disp_drv.hor_res = 320;
    disp_drv.ver_res = 240;

    lv_disp_drv_register(&disp_drv);

	// 1. 设置背景颜色和不透明度
	lv_obj_set_style_bg_color(lv_scr_act(), lv_color_make(244, 247, 250), 0);
	lv_obj_set_style_bg_opa(lv_scr_act(), LV_OPA_COVER, 0);

	// 清理屏幕（可选，视具体逻辑而定）
	lv_obj_clean(lv_scr_act());

	// 2. 创建 Label
	lv_obj_t *label = lv_label_create(lv_scr_act());

	// 3. 设置 32 号字体
	// 注意：必须先在 lv_conf.h 中开启 LV_FONT_MONTSERRAT_32
	lv_obj_set_style_text_font(label, &lv_font_montserrat_32, 0);

	// 4. 设置文字颜色（你选的深蓝灰非常专业）
	lv_obj_set_style_text_color(label, lv_color_make(44, 62, 80), 0);

	// 5. 设置内容并居中
	lv_label_set_text(label, "Hello LVGL");
	lv_obj_center(label); 

	// 立即刷新（通常由定时器自动处理，手动调用也可以）
	lv_refr_now(NULL);

    // LVGL 定时器循环
    while (1)
    {
        lv_timer_handler();
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}