/* Minimal TCA9554 driver using IDF i2c_master APIs (moved into board_support)
 * This avoids depending on esp_peripherals/i2c_bus ADF helpers.
 */
#include <stdint.h>
#include <string.h>
#include "esp_err.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/i2c.h"
#include "driver/i2c_master.h"
#include "driver/i2c_types.h"
#include "include/tca9554.h"
#include "esp_lcd_touch_tt21100.h"

/* Define error codes if not already defined (should be in esp_err.h) */
#ifndef ESP_FAIL
#define ESP_FAIL -1
#endif

#ifndef ESP_ERR_INVALID_ARG
#define ESP_ERR_INVALID_ARG 0x102
#endif

#ifndef ESP_ERR_NOT_FOUND
#define ESP_ERR_NOT_FOUND 0x105
#endif

#ifndef I2C_CLK_SRC_APB
#define I2C_CLK_SRC_APB 0  /* Use APB clock source */
#endif

static const char *TAG = "TCA9554";

static uint16_t tca9554_addr = 0;
static i2c_master_bus_handle_t tca_bus = NULL;
static i2c_master_dev_handle_t tca_dev = NULL;
/* Touch related handles (use esp_lcd touch API for TT21100) */
static i2c_master_dev_handle_t tp_dev = NULL;  // legacy/raw device handle (not used for TT21100)
static esp_lcd_panel_io_handle_t tp_io = NULL;
static esp_lcd_touch_handle_t tp_handle = NULL;  // TT21100 touch handle
static bool tca_owns_i2c_port = false;

#define TCA9554_INPUT_PORT              0x00
#define TCA9554_OUTPUT_PORT             0x01
#define TCA9554_POLARITY_INVERSION_PORT 0x02
#define TCA9554_CONFIGURATION_PORT      0x03

/* TT21100 I2C address (driver defines same constant as ESP_LCD_TOUCH_IO_I2C_TT21100_ADDRESS) */
#define TT21100_I2C_ADDR                 0x24  // 触摸芯片地址

bool tca9554_read_tp(uint16_t *x, uint16_t *y)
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
	if (rx >= 320) {
		ESP_LOGW(TAG, "touch x out of range: %u, clamp to 319", (unsigned int)rx);
		rx = 319;
	}
	if (ry >= 240) {
		ESP_LOGW(TAG, "touch y out of range: %u, clamp to 239", (unsigned int)ry);
		ry = 239;
	}

	ESP_LOGI(TAG, "touch points=%u x=%u y=%u", (unsigned int)points, (unsigned int)rx, (unsigned int)ry);

	if (x) *x = rx;
	if (y) *y = ry;
	return true;
}

static esp_err_t tca9554_write_reg(uint8_t reg_addr, uint8_t data)
{
	uint8_t buf[2] = { reg_addr, data };
	if (!tca_dev) {
		ESP_LOGE(TAG, "Device handle is NULL");
		return ESP_FAIL;
	}
	esp_err_t ret = i2c_master_transmit(tca_dev, buf, sizeof(buf), 500);
	if (ret != ESP_OK) {
		ESP_LOGE(TAG, "Write reg 0x%02x failed: %s", reg_addr, esp_err_to_name(ret));
	}
	return ret;
}

static esp_err_t tca9554_read_reg(uint8_t reg_addr, uint8_t *out)
{
	if (!tca_dev || !out) {
		ESP_LOGE(TAG, "Invalid parameters: dev=%p, out=%p", tca_dev, out);
		return ESP_FAIL;
	}
	esp_err_t ret = i2c_master_transmit_receive(tca_dev, &reg_addr, 1, out, 1, 500);
	if (ret != ESP_OK) {
		ESP_LOGE(TAG, "Read reg 0x%02x failed: %s", reg_addr, esp_err_to_name(ret));
	}
	return ret;
}

esp_err_t tca9554_init(esp_tca9554_config_t *cfg)
{
	esp_err_t ret;
	ESP_LOGI(TAG, "init cfg port=%d scl=%d sda=%d", cfg->i2c_port, cfg->i2c_scl, cfg->i2c_sda);


	/* basic argument validation */
	if (!cfg) {
		ESP_LOGE(TAG, "null configuration pointer");
		return ESP_ERR_INVALID_ARG;
	}

	/* validate port number */
	if (cfg->i2c_port < 0 || cfg->i2c_port >= I2C_NUM_MAX) {
		ESP_LOGE(TAG, "invalid I2C port %d", cfg->i2c_port);
		return ESP_ERR_INVALID_ARG;
	}

	/* Clear previous state if any */
	if (tca_dev) {
		i2c_master_bus_rm_device(tca_dev);
		tca_dev = NULL;
	}
	if (tca_bus && tca_owns_i2c_port) {
		/* Only delete the bus if we created it */
		i2c_del_master_bus(tca_bus);
		tca_bus = NULL;
		tca_owns_i2c_port = false;
	} else if (tca_bus) {
		/* We don't delete the bus here as it might be shared */
		tca_bus = NULL;
	}
	tca9554_addr = 0;

	// Always create a new I2C bus for TCA9554 (skip get_bus_handle to avoid error log)
	ESP_LOGI(TAG, "Creating new I2C bus on port %d", cfg->i2c_port);
	i2c_master_bus_config_t bus_cfg = {
		.i2c_port = cfg->i2c_port,
		.sda_io_num = cfg->i2c_sda,
		.scl_io_num = cfg->i2c_scl,
		.glitch_ignore_cnt = 7,
		.intr_priority = 0,
		.trans_queue_depth = 0,
		.clk_source = I2C_CLK_SRC_XTAL,
		.flags = {.enable_internal_pullup = 1},
	};
	ret = i2c_new_master_bus(&bus_cfg, &tca_bus);
	if (ret != ESP_OK) {
		ESP_LOGE(TAG, "i2c_new_master_bus failed: %s", esp_err_to_name(ret));
		return ret;
	}
	tca_owns_i2c_port = true;
	ESP_LOGI(TAG, "Created new I2C bus on port %d", cfg->i2c_port);

	// 探测并添加 TCA9554 设备
	ESP_LOGI(TAG, "Scanning I2C bus for other devices...");
	for (int i = 0x01; i < 0x7F; i++) {
		esp_err_t res = i2c_master_probe(tca_bus, i, 100);
		if (res == ESP_OK) {
			ESP_LOGW(TAG, "Found active device at address: 0x%02x", (unsigned int)i);
		}
	}

	// 探测并添加 TCA9554 设备
    const uint16_t addrs[] = { 0x20 };
    for (size_t i = 0; i < sizeof(addrs)/sizeof(addrs[0]); ++i) {
        if (i2c_master_probe(tca_bus, addrs[i], 100) == ESP_OK) {
            tca9554_addr = addrs[i];
            i2c_device_config_t dev_cfg = {
                .dev_addr_length = I2C_ADDR_BIT_LEN_7,
                .device_address = tca9554_addr,
                .scl_speed_hz = 100000,
            };
			i2c_master_bus_add_device(tca_bus, &dev_cfg, &tca_dev);
			ESP_LOGI(TAG, "TCA9554 found at 0x%02x", (unsigned int)tca9554_addr);

			// --- 新增：成功发现IO扩展后，尝试使用 esp_lcd 的 panel IO 创建 TT21100 touch 设备 ---
			{
				esp_lcd_panel_io_i2c_config_t io_cfg = ESP_LCD_TOUCH_IO_I2C_TT21100_CONFIG();
				/* Ensure a valid SCL speed is provided to the underlying I2C helper */
				io_cfg.scl_speed_hz = 100000;
				/* Use the same bus created above */
				if (esp_lcd_new_panel_io_i2c(tca_bus, &io_cfg, &tp_io) == ESP_OK) {
					ESP_LOGI(TAG, "Created panel IO for TT21100 on addr 0x%02x", (unsigned int)io_cfg.dev_addr);

					esp_lcd_touch_config_t touch_cfg = {
						.x_max = 320,
						.y_max = 240,
						.rst_gpio_num = GPIO_NUM_NC,
						.int_gpio_num = GPIO_NUM_NC,
						.levels = { .reset = 0, .interrupt = 0 },
						.flags = { .swap_xy = 0, .mirror_x = 0, .mirror_y = 0 },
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
				}
			}
            return ESP_OK;
        }
    }
    return ESP_ERR_NOT_FOUND;
}

esp_err_t tca9554_deinit()
{
	if (tp_handle) { esp_lcd_touch_del(tp_handle); tp_handle = NULL; }
	if (tp_io) { esp_lcd_panel_io_del(tp_io); tp_io = NULL; }
	if (tp_dev) { i2c_master_bus_rm_device(tp_dev); tp_dev = NULL; }
	if (tca_dev) { i2c_master_bus_rm_device(tca_dev); tca_dev = NULL; }
	if (tca_bus && tca_owns_i2c_port) { i2c_del_master_bus(tca_bus); tca_bus = NULL; }
    return ESP_OK;
}

esp_tca9554_io_level_t tca9554_get_input_state(esp_tca9554_gpio_num_t gpio_num)
{
	uint8_t data = 0;
	if (gpio_num < TCA9554_GPIO_NUM_MAX) {
		if (tca9554_read_reg(TCA9554_INPUT_PORT, &data) != ESP_OK) return TCA9554_LEVEL_ERROR;
	} else {
		ESP_LOGE(TAG, "gpio num error");
		return TCA9554_LEVEL_ERROR;
	}
	return (data & gpio_num) ? TCA9554_IO_HIGH : TCA9554_IO_LOW;
}

esp_tca9554_io_level_t tca9554_get_output_state(esp_tca9554_gpio_num_t gpio_num)
{
	uint8_t data = 0;
	if (gpio_num < TCA9554_GPIO_NUM_MAX) {
		if (tca9554_read_reg(TCA9554_OUTPUT_PORT, &data) != ESP_OK) return TCA9554_LEVEL_ERROR;
	} else {
		ESP_LOGE(TAG, "gpio num error");
		return TCA9554_LEVEL_ERROR;
	}
	return (data & gpio_num) ? TCA9554_IO_HIGH : TCA9554_IO_LOW;
}

esp_err_t tca9554_set_output_state(esp_tca9554_gpio_num_t gpio_num, esp_tca9554_io_level_t level)
{
	if (gpio_num >= TCA9554_GPIO_NUM_MAX) {
		ESP_LOGE(TAG, "gpio num error");
		return ESP_ERR_INVALID_ARG;
	}
	uint8_t data = 0;
	if (tca9554_read_reg(TCA9554_OUTPUT_PORT, &data) != ESP_OK) return ESP_FAIL;
	if (level == TCA9554_IO_HIGH) data |= gpio_num; else data &= ~gpio_num;
	return tca9554_write_reg(TCA9554_OUTPUT_PORT, data);
}

esp_err_t tca9554_set_polarity_inversion(esp_tca9554_gpio_num_t gpio_num, esp_tca9554_io_polarity_t polarity)
{
	if (gpio_num >= TCA9554_GPIO_NUM_MAX) {
		ESP_LOGE(TAG, "gpio num error");
		return ESP_ERR_INVALID_ARG;
	}
	uint8_t data = 0;
	if (tca9554_read_reg(TCA9554_POLARITY_INVERSION_PORT, &data) != ESP_OK) return ESP_FAIL;
	if (polarity == TCA9554_IO_INVERTED) data |= gpio_num; else data &= ~gpio_num;
	return tca9554_write_reg(TCA9554_POLARITY_INVERSION_PORT, data);
}

esp_tca9554_io_config_t tca9554_get_io_config(esp_tca9554_gpio_num_t gpio_num)
{
	if (gpio_num >= TCA9554_GPIO_NUM_MAX) {
		ESP_LOGE(TAG, "gpio num error");
		return TCA9554_IO_RETAINED;
	}
	uint8_t data = 0;
	if (tca9554_read_reg(TCA9554_CONFIGURATION_PORT, &data) != ESP_OK) return TCA9554_IO_RETAINED;
	return (data & gpio_num) ? TCA9554_IO_INPUT : TCA9554_IO_OUTPUT;
}

esp_err_t tca9554_set_io_config(esp_tca9554_gpio_num_t gpio_num, esp_tca9554_io_config_t io_config)
{
	if (gpio_num >= TCA9554_GPIO_NUM_MAX) {
		ESP_LOGE(TAG, "gpio num error");
		return ESP_ERR_INVALID_ARG;
	}
	uint8_t data = 0;
	if (tca9554_read_reg(TCA9554_CONFIGURATION_PORT, &data) != ESP_OK) return ESP_FAIL;
	if (io_config == TCA9554_IO_INPUT) data |= gpio_num; else data &= ~gpio_num;
	return tca9554_write_reg(TCA9554_CONFIGURATION_PORT, data);
}

void tca9554_read_all()
{
	for (int i = 0; i < 4; i++) {
		uint8_t reg_val = 0;
		if (tca9554_read_reg(i, &reg_val) == ESP_OK) {
			ESP_LOGI(TAG, "REG:%02x, %02x", i, reg_val);
		} else {
			ESP_LOGW(TAG, "REG:%02x read failed", i);
		}
	}
}

