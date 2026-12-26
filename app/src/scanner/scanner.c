/*
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>

#include <zephyr/device.h>
#include <zephyr/drivers/uart.h>
#include <zephyr/kernel.h>

#include "pos.h"
#include "scanner.h"

static const struct device *const uart = DEVICE_DT_GET(DT_ALIAS(pos_scanner));

static scanner_fn on_code;
static char line[64];
static size_t len;
static bool too_long;

static void byte_in(uint8_t c)
{
	if (c != '\r' && c != '\n') {
		if (len < sizeof(line) - 1) {
			line[len++] = (char)c;
		} else {
			too_long = true;
		}
		return;
	}
	/* Part of an overlong line is no code. */
	if (len > 0 && !too_long) {
		line[len] = '\0';
		pos_scan_strip(line, CONFIG_POS_SCANNER_PREFIX,
			       CONFIG_POS_SCANNER_SUFFIX);
		on_code(line);
	}
	len = 0;
	too_long = false;
}

static void isr(const struct device *dev, void *user_data)
{
	uint8_t buf[16];
	int n;

	ARG_UNUSED(user_data);
	uart_irq_update(dev);
	while (uart_irq_rx_ready(dev) > 0) {
		n = uart_fifo_read(dev, buf, sizeof(buf));
		if (n <= 0) {
			break;
		}
		for (int i = 0; i < n; i++) {
			byte_in(buf[i]);
		}
	}
}

int scanner_start(scanner_fn fn)
{
	int rc;

	if (!device_is_ready(uart)) {
		return -ENODEV;
	}
	on_code = fn;
	rc = uart_irq_callback_user_data_set(uart, isr, NULL);
	if (rc == 0) {
		uart_irq_rx_enable(uart);
	}
	return rc;
}
