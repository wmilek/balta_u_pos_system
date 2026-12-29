# SPDX-License-Identifier: Apache-2.0


def pytest_addoption(parser):
    parser.addoption("--exe", default="build/zephyr/zephyr.exe",
                     help="the application built for native_sim")
    parser.addoption("--exe-small", default=None,
                     help="the same with 3 receipts per period and logout "
                          "after 10 s")
