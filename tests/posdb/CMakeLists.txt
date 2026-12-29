# SPDX-License-Identifier: Apache-2.0
cmake_minimum_required(VERSION 3.20.0)

# The storage configuration and flash geometry of the application on native_sim,
# the only board these tests run on: they need its flash simulator.
set(APP ${CMAKE_CURRENT_LIST_DIR}/../../app)
list(APPEND EXTRA_CONF_FILE ${APP}/storage.conf ${APP}/boards/native_sim.conf)
list(APPEND EXTRA_DTC_OVERLAY_FILE ${APP}/boards/native_sim.overlay)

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
