# SPDX-License-Identifier: Apache-2.0
cmake_minimum_required(VERSION 3.20.0)
# Shared with tests/posdb.
list(APPEND EXTRA_CONF_FILE ${CMAKE_CURRENT_LIST_DIR}/storage.conf)

find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(balta_pos LANGUAGES C)

# One directory per layer (DESIGN.md section 3). Each may only include headers
# of the layers below it; posdb/ alone includes baltadb and zcbor headers.
add_subdirectory(src/pos)
add_subdirectory(src/posdb)
add_subdirectory(src/scanner)
add_subdirectory(src/ui)
target_sources(app PRIVATE src/main.c)
