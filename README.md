# balta_u_pos_system

A small point-of-sale (POS) demonstrator for Zephyr. It stores all of its data
in [baltadb](https://github.com/wmilek/baltadb), a crash-safe key-value storage
stack. It runs on the nRF5340-DK and on `native_sim`, and is operated through a
full-screen text interface in a serial terminal such as `picocom`.

**Status: design stage, no code yet.** The design is in [`DESIGN.md`](DESIGN.md).
It builds on the baltadb branch `claude/gallant-ramanujan-pg7vuj`, which adds the
`seq` container.

Planned features:

- EU VAT scheme: configurable rate slots, zero-rated kept separate from exempt,
  gross prices, VAT computed per rate
- Products: add, edit and delete, with PLU and EAN codes
- Operators with roles and PIN login
- Sales reports: X, Z, by product, by operator, by VAT rate, and a receipt
  journal
- Barcode scanners: USB keyboard-wedge on the PC, and serial on a second UART

This is a demonstration project. It is **not** a fiscal device and does not
meet Polish or any other national fiscal (cash register) requirements.
