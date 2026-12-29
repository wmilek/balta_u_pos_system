# SPDX-License-Identifier: Apache-2.0
target_sources_ifdef(CONFIG_POS_SCANNER_UART app PRIVATE scanner.c)
target_include_directories(app PRIVATE .)
