/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Copyright (c) 2026 by Francois Retief
 * Authors: Francois Retief
 *
 * UART for the co-simulation guest. The SiFive UART TX register is the
 * first word. Renode records each written byte.
 */

#include <stdint.h>

#define UART ((volatile uint32_t *)0x10000000u)
#define UART_TXDATA 0u
#define UART_TXCTRL 2u
#define UART_TXEN   1u

void fds_board_puts(const char *text)
{
	UART[UART_TXCTRL] = UART_TXEN;
	while (*text != '\0') {
		UART[UART_TXDATA] = (uint8_t)*text;
		text++;
	}
}
