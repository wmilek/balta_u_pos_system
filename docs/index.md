---
hide-toc: true
---

<p class="pos-eyebrow">Embedded firmware · Zephyr RTOS · Arm Cortex-M33</p>

# A point of sale that runs on a microcontroller

<div class="pos-hero">
<p class="pos-lead">
Balta µPOS is <strong>firmware for an nRF5340 microcontroller</strong>: a
complete cash-register program with products, EU VAT, operators, receipts and
daily closings. It takes 178 KB of flash, has no Linux, file system or SQL
engine under it, and keeps everything it knows in an 8 MiB flash chip through
<a href="https://wmilek.github.io/baltadb">baltaDB</a>. Cut the power at any
moment: no stored receipt is lost.
</p>
<div class="pos-actions">
<a class="pos-primary" href="getting-started.html">Build and run it</a>
<a href="storage/index.html">How the data is stored</a>
<a href="https://wmilek.github.io/baltadb">baltaDB documentation ↗</a>
<a href="https://github.com/wmilek/balta_u_pos_system">Source on GitHub ↗</a>
</div>
<ul class="pos-specs">
<li><b>Cortex-M33</b><span>nRF5340 DK, application core</span></li>
<li><b>178 KB</b><span>the whole firmware: kernel, drivers, database, interface</span></li>
<li><b>189 KB</b><span>RAM: static buffers and stacks</span></li>
<li><b>8 MiB</b><span>NOR flash chip that holds all data</span></li>
<li><b>80 × 24</b><span>text over a UART is the display</span></li>
</ul>
</div>

## See it run

This is the firmware itself, recorded on Zephyr's `native_sim` board, where the
same code runs as a Linux program on a simulated copy of the board's flash
chip. In 48 seconds: power on, a sale with a scanned barcode, a power cut in
the middle of the next receipt, and the closing of the day.

<div data-pos-demo>
<noscript>
<img src="_static/demo/pos-demo.gif" width="836" height="672"
     alt="Recording of the firmware's text screen: login, a sale of three
          items paid in cash, a power cut during the next receipt, the first
          receipt found intact after restart, and a Z report.">
</noscript>
</div>
<script src="_static/demo/demo.js"></script>
<script src="_static/demo/demo-player.js"></script>
<p class="pos-demo-note">
Nothing here is drawn by hand: <code>docs/tools/record_demo.py</code> drives
the program through its two serial ports and stores what it sends back. The
<a href="tour.html">tour</a> shows the other screens.
</p>

## What is in the box

<figure class="pos-figure">
<img src="_static/diagrams/device.svg" width="960" height="430"
     alt="A serial terminal and a barcode scanner connect by UART to an
          nRF5340 microcontroller that runs Zephyr and the firmware layers
          ui, pos, posdb and baltaDB. baltaDB stores everything in an 8 MiB
          QSPI NOR flash chip.">
<figcaption>
One microcontroller, one flash chip, two serial lines. A terminal program on a
PC is the screen and the keyboard; the board has neither.
</figcaption>
</figure>

<div class="pos-cards">
<div class="pos-card">
<h3>Sized for a microcontroller</h3>
<p>Whole firmware: 178 KB of the 1 MB internal flash. RAM: 189 KB of static
buffers and stacks; the application never calls <code>malloc</code>. Money is
integer cents, and no code uses floating point.</p>
<p><a href="device.html">The device and its memory</a></p>
</div>
<div class="pos-card">
<h3>A database without a file system</h3>
<p>Five tables and a journal of receipts per sales period, built from three
baltaDB containers: <code>seq</code>, <code>kvhash</code> and
<code>logring</code>. Records are CBOR.</p>
<p><a href="storage/schema.html">Database schema</a> ·
<a href="storage/containers.html">Tables on baltaDB</a></p>
</div>
<div class="pos-card">
<h3>Power loss is a tested input</h3>
<p>A sale is one atomic append. Everything longer is written in an order that
is safe to interrupt, and the tests cut the power between every two writes of
every operation.</p>
<p><a href="storage/crash-safety.html">Crash safety</a></p>
</div>
<div class="pos-card">
<h3>A real register's functions</h3>
<p>Seven EU VAT rate slots, PLU and barcode, goods by weight, three roles with
PIN and lockout, X and Z reports, reprint of any stored receipt, an audit
trail.</p>
<p><a href="features.html">What it does</a></p>
</div>
</div>

:::{important}
This is a demonstration. It is **not** a fiscal device and does not meet the
cash-register rules of Poland or any other country.
:::

## Where things are

| | |
|---|---|
| This project | [github.com/wmilek/balta_u_pos_system](https://github.com/wmilek/balta_u_pos_system) |
| baltaDB, the storage stack | [documentation](https://wmilek.github.io/baltadb) · [repository](https://github.com/wmilek/baltadb) |
| The containers the tables use | [`seq`](https://wmilek.github.io/baltadb/impl/l2_seq.html) · [`kvhash`](https://wmilek.github.io/baltadb/impl/l2_kvhash.html) · [`logring`](https://wmilek.github.io/baltadb/impl/l2_logring.html) |
| Zephyr RTOS | [zephyrproject.org](https://www.zephyrproject.org/) |

```{toctree}
:hidden:
:caption: The device

device
getting-started
tour
features
```

```{toctree}
:hidden:
:caption: How it works

architecture
storage/index
storage/schema
storage/containers
storage/crash-safety
testing
design
```

```{toctree}
:hidden:
:caption: Elsewhere

baltaDB documentation <https://wmilek.github.io/baltadb>
baltaDB on GitHub <https://github.com/wmilek/baltadb>
This project on GitHub <https://github.com/wmilek/balta_u_pos_system>
```
