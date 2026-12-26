/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * A serial barcode scanner on the UART that the devicetree alias
 * "pos-scanner" names. It sends each code as text and ends it with CR, LF or
 * both.
 */

#ifndef SCANNER_H_
#define SCANNER_H_

/** Called in interrupt context with each complete code, without the
 *  configured prefix and suffix. */
typedef void (*scanner_fn)(const char *code);

int scanner_start(scanner_fn fn);

#endif /* SCANNER_H_ */
