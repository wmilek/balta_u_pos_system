# SPDX-License-Identifier: Apache-2.0
cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(pos_core_test LANGUAGES C)

add_subdirectory(../../app/src/pos pos)
target_sources(app PRIVATE src/main.c)
