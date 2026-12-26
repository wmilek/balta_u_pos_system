# SPDX-License-Identifier: Apache-2.0
cmake_minimum_required(VERSION 3.20.0)

# The application's storage configuration and board geometry.
set(APP ${CMAKE_CURRENT_LIST_DIR}/../../app)
list(APPEND EXTRA_CONF_FILE ${APP}/storage.conf ${APP}/boards/${BOARD}.conf)
list(APPEND EXTRA_DTC_OVERLAY_FILE ${APP}/boards/${BOARD}.overlay)

find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(posdb_test LANGUAGES C)

add_subdirectory(${APP}/src/pos pos)
add_subdirectory(${APP}/src/posdb posdb)
target_sources(app PRIVATE
  src/util.c
  src/test_records.c
  src/test_posdb.c
  src/test_powercut.c
  src/test_capacity.c
)
