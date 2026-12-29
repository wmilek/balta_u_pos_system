# SPDX-License-Identifier: Apache-2.0
target_sources(app PRIVATE
  demo.c
  scr_admin.c
  scr_login.c
  scr_products.c
  scr_reports.c
  scr_sale.c
  shell_cmds.c
  term.c
  ui.c
  widgets.c
)
target_include_directories(app PRIVATE .)
