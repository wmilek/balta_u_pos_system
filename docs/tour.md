# A tour of the screens

The interface is 80 columns by 24 rows of text, sent over a UART. It uses
plain letter and control keys, because serial terminals do not pass function
keys reliably. `ui/term.c` keeps a copy of the screen and sends only the cells
that changed, so it stays quick at 115200 baud.

Every screen below was captured from the running firmware by
`docs/tools/record_demo.py`.

## Log in

Operator number and PIN. The PIN is never shown. After three wrong PINs the
operator is locked out for a time that doubles with each further failure.

```{raw} html
:file: _screens/login.html
```

## Main menu

The entries depend on the role. A cashier sees only Sale, Reports, Change my
PIN and Log out.

```{raw} html
:file: _screens/menu.html
```

## Sale

Type a PLU or scan a barcode. `3*1` sells three of product 1. Goods sold by
weight ask for the kilograms. `/` searches by name, `-` voids a line, and Esc
cancels the receipt, which is recorded as cancelled.

```{raw} html
:file: _screens/sale.html
```

Enter on the empty line pays, in cash with change or by card:

```{raw} html
:file: _screens/payment.html
```

## Receipt

A printed receipt is drawn on the screen. The VAT table is worked out once
per rate on the receipt total, not per line.

```{raw} html
:file: _screens/receipt.html
```

```{raw} html
:file: _screens/receipt-end.html
```

## Products

A paged list in PLU order, with search. A scanned barcode jumps to its
product.

```{raw} html
:file: _screens/products.html
```

A product has a PLU, a name, an optional barcode, a price with VAT, a unit and
a VAT rate letter:

```{raw} html
:file: _screens/product-edit.html
```

## Reports

The X report shows the sales since the last Z report and changes nothing. The
Z report prints the same and closes the period.

```{raw} html
:file: _screens/x-report.html
```

```{raw} html
:file: _screens/x-report-end.html
```

Every stored receipt can be looked up and shown again, cancelled ones
included:

```{raw} html
:file: _screens/receipts.html
```

## VAT rates and operators

For admins only.

```{raw} html
:file: _screens/vat.html
```

```{raw} html
:file: _screens/operators.html
```

## Storage

**Settings › Storage** shows how full the store is: the open period, the flash
budget for receipts, and the Z reports.

```{raw} html
:file: _screens/storage.html
```
