#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Write the diagrams of the documentation, docs/_static/diagrams/*.svg.

They are drawn here and not by hand so that all five keep one style. Each is
a card with its own dark background: it reads the same in the light and the
dark theme of the site, and in the README on GitHub.

    python docs/tools/diagrams.py
"""

import os

OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..",
                   "_static", "diagrams")

STYLE = '''<style>
  text { font-family: ui-sans-serif, system-ui, -apple-system, "Segoe UI", Roboto, Helvetica, Arial, sans-serif; font-size: 14px; fill: #dbe4ec; }
  .m { font-family: ui-monospace, "SF Mono", "Cascadia Mono", Menlo, Consolas, "DejaVu Sans Mono", "Liberation Mono", monospace; font-size: 12.5px; }
  .h { font-size: 15px; font-weight: 700; fill: #ffffff; }
  .s { font-size: 12.5px; fill: #93a2b1; }
  .e { font-size: 11px; font-weight: 700; letter-spacing: .09em; fill: #93a2b1; }
  .w { fill: #ffffff; }
  .card { fill: #0f1620; stroke: #243140; }
  .box { fill: #17212c; stroke: #33445a; }
  .in { fill: #0f1620; stroke: #2a394b; }
  .seq { stroke: #3ddbc0; } .kv { stroke: #ffb454; } .log { stroke: #b9a4ff; }
  .tseq { fill: #3ddbc0; } .tkv { fill: #ffb454; } .tlog { fill: #b9a4ff; }
  .hot { fill: #123a37; stroke: #3ddbc0; }
  .hotkv { fill: #3d2c12; stroke: #ffb454; }
  .line { stroke: #7d8da0; stroke-width: 1.5; fill: none; }
  .dash { stroke-dasharray: 5 4; }
</style>
<defs>
  <marker id="a" viewBox="0 0 10 10" refX="9" refY="5" markerWidth="7" markerHeight="7" orient="auto-start-reverse">
    <path d="M0 0L10 5L0 10z" fill="#7d8da0"/>
  </marker>
</defs>'''


def svg(name, h, title, desc, body, w=960):
    out = (f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {w} {h}" '
           f'role="img" aria-labelledby="t d">\n<title id="t">{title}</title>\n'
           f'<desc id="d">{desc}</desc>\n{STYLE}\n'
           f'<rect class="card" x=".5" y=".5" width="{w - 1}" '
           f'height="{h - 1}" rx="14"/>\n{body.strip()}\n</svg>\n')
    with open(os.path.join(OUT, name), "w", encoding="utf-8") as f:
        f.write(out)


def cells(x, y, labels, hot=None, w=46, hot_class="hot"):
    """A row of slots; @hot is the index of the one the example follows."""
    out = ""
    for i, lab in enumerate(labels):
        c = hot_class if i == hot else "in"
        out += (f'<rect class="{c}" x="{x + i * w}" y="{y}" width="{w}" '
                f'height="30"/>\n<text class="m" x="{x + i * w + w / 2}" '
                f'y="{y + 20}" text-anchor="middle">{lab}</text>\n')
    return out


def steps(y, rows):
    """The box at the bottom: what each operation costs."""
    h = 20 + 24 * len(rows)
    out = f'<rect class="in" x="28" y="{y}" width="904" height="{h}" rx="10"/>\n'
    for i, (op, text) in enumerate(rows):
        out += (f'<text class="m w" x="44" y="{y + 26 + 24 * i}">{op}</text>\n'
                f'<text class="s" x="160" y="{y + 26 + 24 * i}">{text}</text>\n')
    return out


# -- the device -------------------------------------------------------------

def device():
    def layer(y, name, text):
        return (f'<rect class="in" x="338" y="{y}" width="314" height="40" rx="7"/>\n'
                f'<text class="m w" x="352" y="{y + 25}">{name}</text>\n'
                f'<text class="s" x="412" y="{y + 25}">{text}</text>\n')

    def level(y, name, text):
        return (f'<text class="m" x="352" y="{y}">{name}</text>'
                f'<text class="s" x="390" y="{y}">{text}</text>\n')

    svg("device.svg", 430,
        "The device: a microcontroller, a flash chip and two serial lines",
        "A serial terminal and a barcode scanner connect by UART to an "
        "nRF5340 microcontroller that runs Zephyr and the firmware layers "
        "ui, pos, posdb and baltaDB. baltaDB stores everything in an 8 MiB "
        "QSPI NOR flash chip. There is no Linux, memory management unit, "
        "file system, SQL engine, screen or clock battery.",
        '''
<text class="e" x="28" y="34">OUTSIDE THE BOARD</text>
<rect class="box" x="28" y="76" width="190" height="112" rx="10"/>
<text class="h" x="44" y="103">Serial terminal</text>
<text class="s" x="44" y="126">picocom, PuTTY, ...</text>
<text class="s" x="44" y="146">80 × 24 text, VT100</text>
<text class="s" x="44" y="166">the only display</text>

<rect class="box" x="28" y="258" width="190" height="92" rx="10"/>
<text class="h" x="44" y="285">Barcode scanner</text>
<text class="s" x="44" y="308">serial, 3.3 V</text>
<text class="s" x="44" y="328">optional</text>

<path class="line" d="M220 132H318" marker-end="url(#a)" marker-start="url(#a)"/>
<text class="s" x="269" y="122" text-anchor="middle">UART0</text>
<text class="s" x="269" y="150" text-anchor="middle">115200</text>
<path class="line" d="M218 304H318" marker-end="url(#a)"/>
<text class="s" x="269" y="294" text-anchor="middle">UART1</text>
<text class="s" x="269" y="322" text-anchor="middle">9600</text>

<text class="e tseq" x="320" y="34">MICROCONTROLLER</text>
<rect class="box seq" x="320" y="48" width="350" height="354" rx="12" stroke-width="1.5"/>
<text class="h" x="338" y="76">nRF5340 · Arm Cortex-M33</text>
<text class="s" x="338" y="97">Zephyr RTOS · firmware 178 KB · RAM 189 KB</text>
''' + layer(112, "ui", "screens, pos shell commands")
        + layer(158, "pos", "cart, VAT, reports, roles")
        + layer(204, "posdb", "tables and records (CBOR)") + '''
<rect class="in seq" x="338" y="256" width="314" height="132" rx="7"/>
<text class="h tseq" x="352" y="280">baltaDB</text>
''' + level(305, "L2", "containers: seq · kvhash · logring")
        + level(327, "L1½", "rootreg: where everything starts")
        + level(349, "L1", "blob_db: crash-atomic blobs")
        + level(371, "L0", "UBI: wear levelling, bad blocks") + '''
<path class="line" d="M672 322H742" marker-end="url(#a)" marker-start="url(#a)"/>
<text class="s" x="707" y="312" text-anchor="middle">QSPI</text>

<text class="e" x="744" y="34">ON THE BOARD</text>
<rect class="box" x="744" y="256" width="188" height="132" rx="10"/>
<text class="h" x="760" y="283">NOR flash chip</text>
<text class="s" x="760" y="306">MX25R64, 8 MiB</text>
<text class="s" x="760" y="326">64 KB erase blocks</text>
<text class="s" x="760" y="352">products, receipts,</text>
<text class="s" x="760" y="370">reports: all of it</text>

<rect class="box dash" x="744" y="76" width="188" height="112" rx="10"/>
<text class="h" x="760" y="103">Not there</text>
<text class="s" x="760" y="126">no Linux, no MMU</text>
<text class="s" x="760" y="146">no file system, no SQL</text>
<text class="s" x="760" y="166">no screen, no clock battery</text>
''')


# -- what is stored where ---------------------------------------------------

def layout():
    def table(x, name, kind, cls, key, note, klass):
        return f'''
<rect class="box {cls}" x="{x}" y="318" width="168" height="124" rx="10" stroke-width="1.5"/>
<text class="h" x="{x + 14}" y="344">{name}</text>
<text class="m t{cls}" x="{x + 14}" y="365">{kind}</text>
<text class="m" x="{x + 14}" y="388">{key}</text>
<text class="s" x="{x + 14}" y="409">{note}</text>
<text class="s" x="{x + 14}" y="428">{klass}</text>
<path class="line" d="M{x + 84} 268V316" marker-end="url(#a)"/>'''

    def journal(x, title, text, dashed=""):
        return f'''
<rect class="box seq{dashed}" x="{x}" y="488" width="290" height="62" rx="10"/>
<text class="h" x="{x + 14}" y="513">{title}</text>
<text class="s" x="{x + 14}" y="534">{text}</text>'''

    body = '''
<rect class="box" x="28" y="64" width="196" height="74" rx="10"/>
<text class="h" x="42" y="90">rootreg</text>
<text class="m" x="42" y="112">('POSD', 0)</text>
<text class="s" x="42" y="130">the only registered key</text>
<path class="line" d="M224 101H292" marker-end="url(#a)"/>

<rect class="box" x="294" y="28" width="320" height="218" rx="10" stroke="#dbe4ec" stroke-width="1.5"/>
<text class="h" x="310" y="54">superblock</text>
<text class="s" x="408" y="54">one CBOR blob</text>
<text class="m" x="310" y="80">version, ready, barcodes_dirty</text>
<text class="m" x="310" y="101">shop: currency, 3 header lines</text>
<text class="m" x="310" y="122">vat[A..G]</text>
<text class="m" x="310" y="143">clock</text>
<text class="m" x="310" y="164">z_next, first_receipt, journal</text>
<text class="m" x="310" y="185">oldest_z, closed_bytes</text>
<text class="m" x="310" y="206">tables[]</text>
<text class="s" x="310" y="230">id, container, class, schema, root</text>

<path class="line" d="M614 160H680" marker-end="url(#a)"/>
<rect class="box seq" x="682" y="112" width="250" height="100" rx="10" stroke-width="1.5"/>
<text class="h" x="696" y="138">open journal</text>
<text class="m tseq" x="696" y="159">seq</text>
<text class="m" x="696" y="181">[number − first_receipt]</text>
<text class="s" x="696" y="201">receipts since the last Z report</text>

<path class="line" d="M454 246V268"/>
<path class="line" d="M112 268H848"/>
'''
    body += table(28, "products", "seq", "seq", "[PLU]", "capacity 10 000", "required")
    body += table(212, "operators", "seq", "seq", "[number]", "capacity 100", "required")
    body += table(396, "zreports", "seq", "seq", "[Z − 1]", "capacity 4000", "required")
    body += table(580, "barcodes", "kvhash", "kv", "EAN → PLU", "rebuilt from products", "derived")
    body += table(764, "audit", "logring", "log", "events in order", "64 KiB, oldest go", "preserve")
    body += '''
<path class="line" d="M480 442V486" marker-end="url(#a)"/>
<text class="s" x="494" y="470">each Z report holds the root of its period's journal</text>'''
    body += journal(28, "journal of period 1",
                    '<tspan class="m tseq">seq</tspan>  closed · receipts 1 to 212')
    body += journal(335, "journal of period 2",
                    '<tspan class="m tseq">seq</tspan>  closed · receipts 213 to 540')
    body += journal(642, "... one per closed period",
                    "the oldest are removed past 4 MiB", " dash")
    svg("layout.svg", 578,
        "What the POS stores, and in which baltaDB container",
        "The root registry holds one key that leads to the superblock. The "
        "superblock holds the shop settings, the VAT rates, the open sales "
        "period and a directory of tables: products, operators and Z "
        "reports in seq containers, the barcode index in a kvhash and the "
        "audit trail in a logring. Receipts are in one seq per sales "
        "period: the open one is named by the superblock, each closed one "
        "by its Z report.", body)


# -- seq --------------------------------------------------------------------

def seq():
    svg("seq.svg", 404,
        "A seq container on flash: root blob, leaf blobs, one blob per record",
        "The products table as a baltaDB seq. The root blob holds a header "
        "and the ids of up to 40 leaf blobs. A leaf holds 255 slots of 8 "
        "bytes. The slot of PLU 21 names the blob that holds the product "
        "record, a CBOR array. Reading a product takes three reads; "
        "changing one takes one write; appending takes three.",
        '''
<text class="e tseq" x="28" y="34">THE PRODUCTS TABLE, AND WHERE PLU 21 IS</text>

<rect class="box seq" x="28" y="52" width="262" height="216" rx="10" stroke-width="1.5"/>
<text class="h" x="42" y="78">root blob</text>
<text class="s" x="124" y="78">the table's id</text>
<text class="m" x="42" y="104">'CSEQ'  version 2</text>
<text class="m" x="42" y="124">depth 2</text>
<text class="m" x="42" y="144">capacity 10 000</text>
<text class="m" x="42" y="164">len 31</text>
<text class="s" x="42" y="192">ids of the leaf blobs</text>
''' + cells(42, 204, ["0", "1", "2", "...", "39"], hot=0) + '''
<path class="line" d="M65 234V252H310V112H346" marker-end="url(#a)"/>

<rect class="box seq" x="348" y="52" width="262" height="216" rx="10" stroke-width="1.5"/>
<text class="h" x="362" y="78">leaf blob 0</text>
<text class="s" x="452" y="78">PLU 0 to 254</text>
<text class="m" x="362" y="104">255 slots of 8 bytes</text>
<text class="s" x="362" y="128">a slot is empty, holds up to</text>
<text class="s" x="362" y="146">7 bytes itself, or names a blob</text>
''' + cells(362, 164, ["1", "2", "...", "21", "..."], hot=3) + '''
<text class="s" x="362" y="232">every POS record is longer than</text>
<text class="s" x="362" y="250">7 bytes: one blob per record</text>

<path class="line" d="M523 194V208H632V112H668" marker-end="url(#a)"/>

<rect class="box seq" x="670" y="52" width="262" height="216" rx="10" stroke-width="1.5"/>
<text class="h" x="684" y="78">element blob</text>
<text class="s" x="790" y="78">one record</text>
<text class="m" x="684" y="104">CBOR array, 8 fields</text>
<text class="m w" x="684" y="132">[ 21,</text>
<text class="m w" x="684" y="151">  "Ser żółty", "",</text>
<text class="m w" x="684" y="170">  3999, 2, 1,</text>
<text class="m w" x="684" y="189">  true, 1798540200 ]</text>
<text class="s" x="684" y="232">PLU, name, barcode, price,</text>
<text class="s" x="684" y="250">VAT slot, unit, active, changed</text>
''' + steps(290, [
            ("get(21)", "root → leaf 21 / 255 = 0 → slot 21 mod 255 = 21 → "
             "record: 3 reads, no write"),
            ("set(21, ...)", "the record blob is replaced where it is: 1 "
             "atomic write, root and leaf untouched"),
            ("append(...)", "leaf names a reserved id → record written there "
             "→ root gets the new length: 3 writes"),
        ]))


# -- kvhash -----------------------------------------------------------------

def kvhash():
    svg("kvhash.svg", 416,
        "A kvhash container on flash: directory, sub-directories, buckets",
        "The barcode index as a baltaDB kvhash with two levels of 16. A "
        "CRC-32 of the barcode chooses one of 16 sub-directories and one of "
        "its 16 buckets. A bucket blob holds packed entries of key length, "
        "value length, barcode and PLU. A lookup takes three reads; a "
        "change rewrites one bucket.",
        '''
<text class="e tkv" x="28" y="34">THE BARCODE INDEX, AND WHERE 2000000000107 IS</text>

<rect class="in" x="28" y="52" width="904" height="60" rx="10"/>
<text class="m w" x="44" y="78">h = CRC-32("2000000000107")</text>
<text class="s" x="44" y="99">the upper 16 bits choose the sub-directory, the lower 16 bits the bucket in it</text>
<text class="m" x="560" y="78">(h &gt;&gt; 16) mod 16</text>
<text class="m" x="748" y="78">(h &amp; 0xffff) mod 16</text>

<rect class="box kv" x="28" y="134" width="262" height="170" rx="10" stroke-width="1.5"/>
<text class="h" x="42" y="160">directory blob</text>
<text class="s" x="152" y="160">the table's id</text>
<text class="m" x="42" y="186">'KVHA'  version 3</text>
<text class="m" x="42" y="206">depth 2, 16 children</text>
<text class="s" x="42" y="234">ids of the sub-directories</text>
''' + cells(42, 246, ["0", "...", "9", "...", "15"], hot=2, hot_class="hotkv") + '''
<path class="line" d="M157 276V290H310V196H346" marker-end="url(#a)"/>

<rect class="box kv" x="348" y="134" width="262" height="170" rx="10" stroke-width="1.5"/>
<text class="h" x="362" y="160">sub-directory blob</text>
<text class="m" x="362" y="186">16 children</text>
<text class="s" x="362" y="214">ids of the buckets; a bucket</text>
<text class="s" x="362" y="232">is made when first used</text>
''' + cells(362, 246, ["0", "...", "4", "...", "15"], hot=2, hot_class="hotkv") + '''
<path class="line" d="M477 276V290H632V196H668" marker-end="url(#a)"/>

<rect class="box kv" x="670" y="134" width="262" height="170" rx="10" stroke-width="1.5"/>
<text class="h" x="684" y="160">bucket blob</text>
<text class="s" x="776" y="160">up to about 39 entries</text>
<text class="s" x="684" y="186">entries packed end to end:</text>
<text class="m" x="684" y="206">key len, value len, key, value</text>
<text class="m w" x="684" y="236">13 2 "2000000000107" 10</text>
<text class="m" x="684" y="256">13 2 "5901234123457" 87</text>
<text class="m" x="684" y="276">8  2 "96385074"      412</text>
<text class="s" x="684" y="296">value: the PLU, 2 bytes</text>
''' + steps(326, [
            ("get(code)", "directory → sub-directory → bucket, searched from "
             "its start: 3 reads"),
            ("set, del", "rewrite one bucket: 1 write. A first entry also "
             "writes the sub-directory that names the bucket."),
        ]))


# -- logring ----------------------------------------------------------------

def logring():
    def record(x, label, text):
        return (f'<rect class="box log" x="{x}" y="92" width="140" height="92" '
                f'rx="10" stroke-width="1.5"/>\n'
                f'<text class="m" x="{x + 12}" y="116">next · len</text>\n'
                f'<path class="line" d="M{x} 126H{x + 140}" stroke="#4a4470"/>\n'
                f'<text class="m w" x="{x + 12}" y="148">{label}</text>\n'
                f'<text class="s" x="{x + 12}" y="168">{text}</text>\n')

    svg("logring.svg", 336,
        "A logring container on flash: a root blob and a chain of record blobs",
        "The audit trail as a baltaDB logring. A 56-byte root blob holds "
        "the capacity, the size, and the ids of the oldest record and of a "
        "waypoint near the end. Each record is its own blob with a 10-byte "
        "header that names the next record's reserved id. Appending takes "
        "one write; when the log is over its capacity the oldest records "
        "are released.",
        '''
<text class="e tlog" x="28" y="34">THE AUDIT TRAIL</text>

<rect class="box log" x="28" y="52" width="210" height="172" rx="10" stroke-width="1.5"/>
<text class="h" x="42" y="78">root blob</text>
<text class="s" x="124" y="78">56 bytes</text>
<text class="m" x="42" y="104">'CLOG'</text>
<text class="m" x="42" y="124">capacity 64 KiB</text>
<text class="m" x="42" y="144">live bytes, count</text>
<text class="m" x="42" y="164">head: the oldest</text>
<text class="m" x="42" y="184">waypoint: near the end</text>
<text class="s" x="42" y="210">written every 32nd append</text>

<path class="line" d="M238 138H276" marker-end="url(#a)"/>
''' + record(278, "start", "oldest record") + '''
<path class="line" d="M418 138H444" marker-end="url(#a)"/>
''' + record(446, "login, 1", "operator 1") + '''
<path class="line" d="M586 138H612" marker-end="url(#a)"/>
''' + record(614, "Z report, 7", "newest record") + '''
<path class="line dash" d="M754 138H780" marker-end="url(#a)"/>
<rect class="box log dash" x="782" y="92" width="150" height="92" rx="10"/>
<text class="h" x="796" y="124">reserved id</text>
<text class="s" x="796" y="146">nothing written yet:</text>
<text class="s" x="796" y="164">the end of the log</text>

<text class="s" x="278" y="210">each record is a blob of its own: a 10-byte header, then one CBOR event</text>
''' + steps(246, [
            ("append", "write the record at the reserved id, with the next "
             "reserved id in its header: 1 write"),
            ("full", "the write of the root also releases the oldest "
             "records, so the log never refuses an event"),
        ]))


if __name__ == "__main__":
    os.makedirs(OUT, exist_ok=True)
    for draw in (device, layout, seq, kvhash, logring):
        draw()
    print(f"{os.path.normpath(OUT)}: {len(os.listdir(OUT))} diagrams")
