/*
 * SPDX-License-Identifier: Apache-2.0
 */

#include "ui.h"

int main(void)
{
	/* This thread is the user interface and the only one that touches the
	 * store. The shell thread and the scanner only send it events. */
	ui_run();
	return 0;
}
