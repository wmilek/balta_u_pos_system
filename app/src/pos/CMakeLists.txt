# SPDX-License-Identifier: Apache-2.0
target_sources(app PRIVATE
  pos_auth.c
  pos_barcode.c
  pos_cart.c
  pos_print.c
  pos_report.c
  pos_text.c
  pos_vat.c
)
target_include_directories(app PRIVATE .)
