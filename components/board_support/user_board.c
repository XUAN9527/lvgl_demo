#include "user_board.h"
#include "tca9554.h"
#include "board_lcd.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/i2c.h"
#include "driver/i2c_master.h"
#include "driver/i2c_types.h"
#include "tca9554.h"
#include "esp_lcd_touch_tt21100.h"

static const char *TAG = "BOARD_LCD";

static i2c_master_bus_handle_t tca_bus = NULL;
static i2c_master_dev_handle_t tca_dev = NULL;
static esp_lcd_panel_io_handle_t tp_io = NULL;
static esp_lcd_touch_handle_t tp_handle = NULL;

bool user_board_read_tp(uint16_t *x, uint16_t *y)
{
	if (!tp_handle) return false;

	esp_err_t err = esp_lcd_touch_read_data(tp_handle);
	if (err != ESP_OK) {
		ESP_LOGW(TAG, "esp_lcd_touch_read_data failed: %s", esp_err_to_name(err));
		return false;
	}

	esp_lcd_touch_point_data_t pts[CONFIG_ESP_LCD_TOUCH_MAX_POINTS];
	uint8_t points = 0;
	err = esp_lcd_touch_get_data(tp_handle, pts, &points, CONFIG_ESP_LCD_TOUCH_MAX_POINTS);
	if (err != ESP_OK) {
		ESP_LOGW(TAG, "esp_lcd_touch_get_data failed: %s", esp_err_to_name(err));
		return false;
	}

	if (points == 0) return false;

	/* 取第一个点，并裁剪到屏幕范围以防异常坐标 */
	uint16_t rx = pts[0].x;
	uint16_t ry = pts[0].y;
	if (rx >= LCD_H_RES) {
		ESP_LOGW(TAG, "touch x out of range: %u, clamp to %u", (unsigned int)rx, (unsigned int)(LCD_H_RES - 1));
		rx = LCD_H_RES - 1;
	}
	if (ry >= LCD_V_RES) {
		ESP_LOGW(TAG, "touch y out of range: %u, clamp to %u", (unsigned int)ry, (unsigned int)(LCD_V_RES - 1));
		ry = LCD_V_RES - 1;
	}

	ESP_LOGI(TAG, "touch points=%u x=%u y=%u", (unsigned int)points, (unsigned int)rx, (unsigned int)ry);

	if (x) *x = rx;
	if (y) *y = ry;
	return true;
}

// --- 新增：成功发现IO扩展后，尝试使用 esp_lcd 的 panel IO 创建 TT21100 touch 设备 ---
static esp_err_t user_board_touch_init(void)
{
	esp_lcd_panel_io_i2c_config_t io_cfg = ESP_LCD_TOUCH_IO_I2C_TT21100_CONFIG();
	/* Ensure a valid SCL speed is provided to the underlying I2C helper */
	io_cfg.scl_speed_hz = TCA9554_SCL_SPEED_HZ;
	/* Use the same bus created above */
	if (esp_lcd_new_panel_io_i2c(tca_bus, &io_cfg, &tp_io) == ESP_OK) {
		ESP_LOGI(TAG, "Created panel IO for TT21100 on addr 0x%02x", (unsigned int)io_cfg.dev_addr);

		esp_lcd_touch_config_t touch_cfg = {
			.x_max = LCD_H_RES,
			.y_max = LCD_V_RES,
			.rst_gpio_num = GPIO_NUM_NC,
			.int_gpio_num = GPIO_NUM_NC,
			.levels = { .reset = 0, .interrupt = 0 },
			.flags = { .swap_xy = LCD_SWAP_XY, .mirror_x = LCD_MIRROR_X, .mirror_y = LCD_MIRROR_Y },
			.process_coordinates = NULL,
			.interrupt_callback = NULL,
			.user_data = NULL,
			.driver_data = NULL,
		};

		if (esp_lcd_touch_new_i2c_tt21100(tp_io, &touch_cfg, &tp_handle) == ESP_OK) {
			ESP_LOGI(TAG, "TT21100 touch driver attached");
		} else {
			ESP_LOGW(TAG, "TT21100 driver not detected or init failed at 0x%02x", (unsigned int)io_cfg.dev_addr);
			/* Clean up panel IO if touch init failed */
			if (tp_io) {
				esp_lcd_panel_io_del(tp_io);
				tp_io = NULL;
			}
		}
	} else {
		ESP_LOGW(TAG, "Failed to create panel IO for TT21100 at 0x%02x", (unsigned int)io_cfg.dev_addr);
		return ESP_ERR_NOT_FOUND; // Not critical if touch init fails, so return not found
	}
	return ESP_OK; // Not critical if touch init fails, so return success regardless
}

static esp_err_t user_board_gpio_init(i2c_master_bus_handle_t bus, i2c_master_dev_handle_t dev)
{
	esp_err_t ret;

	// init IO expander (tca9554_init will create/configure the new-driver I2C bus)
	esp_tca9554_config_t pca_cfg = {
		.i2c_port = 1,                  /* use I2C port 1 to share with camera */
		.i2c_scl = GPIO_NUM_18,
		.i2c_sda = GPIO_NUM_17,
		.interrupt_output = -1,
	};
	ret = tca9554_init(&pca_cfg, &tca_bus, &tca_dev);
	if (ret != ESP_OK) {
		ESP_LOGE(TAG, "tca9554_init failed: %s", esp_err_to_name(ret));
		return ret;
	}

	// configure LCD control pins through expander
	tca9554_set_io_config(LCD_CTRL_GPIO, TCA9554_IO_OUTPUT);
	tca9554_set_io_config(LCD_RST_GPIO, TCA9554_IO_OUTPUT);
	tca9554_set_io_config(LCD_CS_GPIO, TCA9554_IO_OUTPUT);
	tca9554_set_io_config(TP_INT_PIN_BIT, TCA9554_IO_INPUT);
	
	// Ensure all control pins start in a known state
	tca9554_set_output_state(LCD_CTRL_GPIO, TCA9554_IO_LOW);
	tca9554_set_output_state(LCD_RST_GPIO, TCA9554_IO_LOW);
	tca9554_set_output_state(LCD_CS_GPIO, TCA9554_IO_HIGH); // CS high = inactive
	vTaskDelay(10 / portTICK_PERIOD_MS);
	
	// Perform LCD reset sequence
	tca9554_set_output_state(LCD_RST_GPIO, TCA9554_IO_LOW);
	vTaskDelay(10 / portTICK_PERIOD_MS);
	tca9554_set_output_state(LCD_RST_GPIO, TCA9554_IO_HIGH);
	vTaskDelay(100 / portTICK_PERIOD_MS); // Wait for LCD to reset
	
	// Set control pin high and CS low to activate LCD
	tca9554_set_output_state(LCD_CTRL_GPIO, TCA9554_IO_HIGH);
	tca9554_set_output_state(LCD_CS_GPIO, TCA9554_IO_LOW); // CS low = active
	vTaskDelay(10 / portTICK_PERIOD_MS);
	
	// Enable LCD backlight (assume LCD_CTRL_GPIO controls backlight)
	// Keep LCD_CTRL_GPIO high for backlight ON
	tca9554_set_output_state(LCD_CTRL_GPIO, TCA9554_IO_HIGH);

	return ret;
}

esp_err_t user_board_init(void)
{
	esp_err_t ret;
	
	ret = user_board_gpio_init(tca_bus, tca_dev);
	if (ret != ESP_OK) {
		ESP_LOGE(TAG, "user_board_gpio_init failed: %s", esp_err_to_name(ret));
		return ret;
	}

	ret = user_board_touch_init();
	if (ret != ESP_OK) {
		ESP_LOGW(TAG, "user_board_touch_init failed: %s", esp_err_to_name(ret));
		return ret;
	}

	return ret;
}

esp_err_t user_board_deinit(void)
{
	// Clean up touch driver and panel IO
	if (tp_handle) {
		esp_lcd_touch_del(tp_handle);
		tp_handle = NULL;
	}
	if (tp_io) {
		esp_lcd_panel_io_del(tp_io);
		tp_io = NULL;
	}

	// Clean up TCA9554 device and bus
	tca9554_deinit();

	return ESP_OK;
}