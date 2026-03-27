#ifndef __USER_BOARD_H
#define __USER_BOARD_H

#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"

esp_err_t user_board_init(void);
bool user_board_read_tp(uint16_t *x, uint16_t *y);

#endif /* __USER_BOARD_H */