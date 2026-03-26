#include "lvgl.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "board_lcd.h"
#include "esp_system.h"
#include "esp_random.h"  // 修复点 1：必须包含此头文件

// LVGL 显存缓冲区
#define BUF_HEIGHT 40
static lv_disp_draw_buf_t draw_buf;
static lv_color_t buf1[320 * BUF_HEIGHT];
static lv_color_t buf2[320 * BUF_HEIGHT];

static esp_lcd_panel_handle_t panel;

// --- 文字内容库 ---
static const char * phrases[] = {"Hello LVGL", "S3-Korvo V3", "Touch Worked!", "32px Sharp Font"};
static int phrase_idx = 0;

// --- 触摸读取回调 ---
void my_touchpad_read(lv_indev_drv_t * drv, lv_indev_data_t * data) {
    uint16_t x, y;
    if (board_lcd_read_tp(&x, &y) == ESP_OK) {
        data->state = LV_INDEV_STATE_PR;
        data->point.x = x;
        data->point.y = y;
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
    lv_obj_t * label = (lv_obj_t *)lv_event_get_user_data(e);
    
    // 切换文字
    phrase_idx = (phrase_idx + 1) % 4;
    lv_label_set_text(label, phrases[phrase_idx]);

    // 随机变色反馈
    lv_color_t random_col = lv_color_make(esp_random()%150, esp_random()%150, esp_random()%150);
    lv_obj_set_style_text_color(label, random_col, 0);
    
    // 缩放动画 (放大)
    lv_obj_set_style_transform_zoom(label, 300, 0); 
}

// --- 刷新回调 ---
void my_flush_cb(lv_disp_drv_t *drv, const lv_area_t *area, lv_color_t *color_map) {
    board_lcd_draw_bitmap(area->x1, area->y1, area->x2 - area->x1 + 1, area->y2 - area->y1 + 1, color_map);
    lv_disp_flush_ready(drv);
}

void app_main(void)
{
    lv_init();

    // 1. 硬件初始化
    board_lcd_init(&panel, NULL);

    // 2. 注册显示驱动
    lv_disp_draw_buf_init(&draw_buf, buf1, buf2, 320 * BUF_HEIGHT);
    static lv_disp_drv_t disp_drv;
    lv_disp_drv_init(&disp_drv);
    disp_drv.flush_cb = my_flush_cb;
    disp_drv.draw_buf = &draw_buf;
    disp_drv.hor_res = 320;
    disp_drv.ver_res = 240;
    lv_disp_drv_register(&disp_drv);

    // 3. 注册输入驱动
    static lv_indev_drv_t indev_drv;
    lv_indev_drv_init(&indev_drv);
    indev_drv.type = LV_INDEV_TYPE_POINTER;
    indev_drv.read_cb = my_touchpad_read;
    lv_indev_drv_register(&indev_drv);

    // 4. 构建 UI
    lv_obj_set_style_bg_color(lv_scr_act(), lv_color_make(244, 247, 250), 0);
    lv_obj_set_style_bg_opa(lv_scr_act(), LV_OPA_COVER, 0);

    lv_obj_t *label = lv_label_create(lv_scr_act());
    lv_obj_set_style_text_font(label, &lv_font_montserrat_32, 0);
    lv_obj_set_style_text_color(label, lv_color_make(44, 62, 80), 0);
    lv_label_set_text(label, phrases[0]);
    lv_obj_center(label); 

    // 设置屏幕可点击
    lv_obj_add_flag(lv_scr_act(), LV_OBJ_FLAG_CLICKABLE);
    
    // 绑定点击事件 (切换文字)
    lv_obj_add_event_cb(lv_scr_act(), screen_click_event_cb, LV_EVENT_CLICKED, label);
    
    // 绑定释放事件 (恢复缩放)
    lv_obj_add_event_cb(lv_scr_act(), release_event_cb, LV_EVENT_RELEASED, label);

    // 5. 任务循环
    while (1) {
        lv_timer_handler();
		lv_tick_inc(pdMS_TO_TICKS(10)); // 告诉 LVGL 过去了 10 毫秒
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}