#include <stdbool.h>
#include "lvgl.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "board_lcd.h"
#include "user_board.h"
#include "esp_system.h"
#include "esp_random.h"
#include "esp_log.h"

LV_FONT_DECLARE(lv_font_montserrat_32);

// LVGL 显存缓冲区
#define BUF_HEIGHT 40
static lv_disp_draw_buf_t draw_buf;
static lv_color_t buf1[LCD_H_RES * BUF_HEIGHT];
static lv_color_t buf2[LCD_V_RES * BUF_HEIGHT];

// --- 文字内容库 ---
static const char * phrases[] = {"Hello LVGL", "S3-Korvo V3", "Touch Worked!", "32px Sharp Font"};
static int phrase_idx = 0;

// --- 触摸读取回调 ---
void my_touchpad_read(lv_indev_drv_t *drv, lv_indev_data_t *data) {
    uint16_t x = 0, y = 0;
    bool touched = user_board_read_tp(&x, &y);

    if (touched) {
        data->state = LV_INDEV_STATE_PR;
        data->point.x = x;
        data->point.y = y;
   		ESP_LOGI("MAIN", "touch read: %d, x=%u y=%u", touched, (unsigned int)x, (unsigned int)y);
    } else {
        data->state = LV_INDEV_STATE_REL;
    }
}

// --- 修复点 2：将 Lambda 表达式改为标准 C 回调函数 ---
static void release_event_cb(lv_event_t * e) {
    lv_obj_t * label = (lv_obj_t *)lv_event_get_user_data(e);
    lv_obj_set_style_transform_zoom(label, 256, 0); // 恢复 1:1 大小
}

static void screen_click_event_cb(lv_event_t * e) {
    ESP_LOGI("EVENT", "Screen Clicked!");
    lv_obj_t * label = (lv_obj_t *)lv_event_get_user_data(e);
    
    // 1. 切换文字
    phrase_idx = (phrase_idx + 1) % 4;
    lv_label_set_text(label, phrases[phrase_idx]);

    // 2. 使用高对比度颜色（纯红或纯蓝），确保能看见
    if(phrase_idx % 2 == 0) {
        lv_obj_set_style_text_color(label, lv_palette_main(LV_PALETTE_RED), 0);
    } else {
        lv_obj_set_style_text_color(label, lv_palette_main(LV_PALETTE_BLUE), 0);
    }

    // 3. 暂时注销缩放，看看文字是否回来
    // lv_obj_set_style_transform_zoom(label, 300, 0); 

    // 4. 强制重绘
    lv_obj_invalidate(label);
}

// --- 刷新回调 ---
void my_flush_cb(lv_disp_drv_t *drv, const lv_area_t *area, lv_color_t *color_map) {
    board_lcd_draw_bitmap(area->x1, area->y1, area->x2 - area->x1 + 1, area->y2 - area->y1 + 1, color_map);
    lv_disp_flush_ready(drv);
}

void app_main(void)
{
	static esp_lcd_panel_handle_t panel;

    lv_init();
	user_board_init();
    board_lcd_init(panel, NULL);

    // 2. 注册显示驱动
    lv_disp_draw_buf_init(&draw_buf, buf1, buf2, LCD_H_RES * BUF_HEIGHT);
    static lv_disp_drv_t disp_drv;
    lv_disp_drv_init(&disp_drv);
    disp_drv.flush_cb = my_flush_cb;
    disp_drv.draw_buf = &draw_buf;
    disp_drv.hor_res = LCD_H_RES;
    disp_drv.ver_res = LCD_V_RES;
    lv_disp_drv_register(&disp_drv);

    // 3. 注册输入驱动
    static lv_indev_drv_t indev_drv;
    lv_indev_drv_init(&indev_drv);
    indev_drv.type = LV_INDEV_TYPE_POINTER;
    indev_drv.read_cb = my_touchpad_read;
    lv_indev_drv_register(&indev_drv);

    // 4. 构建 UI
    // 设置背景色
    lv_obj_set_style_bg_color(lv_scr_act(), lv_color_make(244, 247, 250), 0);
    lv_obj_set_style_bg_opa(lv_scr_act(), LV_OPA_COVER, 0);

    // 创建 Label
    lv_obj_t *label = lv_label_create(lv_scr_act());
    
    // --- 关键修改：设置 Label 的大小和对齐 ---
    lv_obj_set_size(label, 300, 50);             // 给 Label 一个固定的容器大小
    lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0); // 文字在容器内居中
    lv_obj_set_style_text_font(label, &lv_font_montserrat_32, 0);
    lv_obj_set_style_text_color(label, lv_color_make(44, 62, 80), 0);
    lv_label_set_text(label, phrases[0]);
    lv_obj_center(label);                       // 容器在屏幕居中

    // 设置 Label 为可点击（或者保持点击屏幕也可以，但我建议点 Label 更直观）
    lv_obj_add_flag(label, LV_OBJ_FLAG_CLICKABLE);
    
    // 绑定点击事件到 Label 
    lv_obj_add_event_cb(label, screen_click_event_cb, LV_EVENT_CLICKED, label);
    
    // 暂时注释掉释放事件，排除干扰
    // lv_obj_add_event_cb(label, release_event_cb, LV_EVENT_RELEASED, label);

    // 5. 任务循环
    while (1) {
        lv_tick_inc(10); 
        lv_timer_handler();
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}