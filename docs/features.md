# What it does

## Sales

- A receipt holds up to 40 lines. A line is a product by PLU, by barcode or
  from a search by name.
- Quantity as `3*code`. Goods sold by weight ask for kilograms, to the gram.
- Lines can be voided, and a whole receipt cancelled. Both are recorded.
- Payment in cash, with change, or by card.
- A receipt carries its own copies of names, prices and rates. Editing or
  deleting a product, or changing a rate, never changes past receipts or
  reports.

## EU VAT

- Seven rate slots, A to G. Each has a kind, a rate, a label and an active
  flag.
- Kinds: standard, reduced, super-reduced, zero-rated, exempt. Zero-rated and
  exempt sales both carry no VAT but are reported apart.
- A new store starts with a build-time preset: Poland (A 23 %, B 8 %, C 5 %,
  D 0 %, E exempt) or Germany (19 %, 7 %, 0 %, exempt). All rates can be
  edited.
- Prices are gross, as in retail.
- VAT is computed once per rate on the receipt total, not per line, so
  rounding errors do not add up over many lines:

  ```
  vat = round_half_up(gross * rate / (10000 + rate))     rate in basis points
  net = gross - vat
  ```

- All arithmetic is in integers: cents, basis points, thousandths of a unit.
- A product refers to a letter, not a percentage, so a changed rate applies
  from the next sale.
- A rate cannot be switched off while a product uses it. Its kind and
  percentage cannot change while the open period has receipts, so each letter
  has one rate per Z report.

## Products

- PLU 1 to 9999, a name of up to 32 bytes of UTF-8, an optional barcode of up
  to 20 characters, a gross price, a unit (piece or kg) and a VAT letter.
- EAN-13, EAN-8 and UPC-A codes are checked against their check digit. UPC-A
  is stored as the EAN-13 it is equivalent to. Any other code is taken as it
  is, so a shop's own labels work.
- Two products cannot share a barcode.

## Operators

| Role | May do |
|---|---|
| admin | Everything, including operators, VAT rates and settings |
| manager | Sales, products, all reports, Z closing |
| cashier | Sales, X report of their own sales |

- PIN of 4 to 8 digits, stored as a salted SHA-256 hash.
- After 3 wrong PINs the operator is locked out, at first for 30 seconds and
  twice as long after each further wrong PIN, up to an hour. The count is
  stored, so switching the device off does not shorten it.
- The operator is logged out after 5 minutes without a key. With items on the
  open receipt the screen is locked instead, and that operator's PIN opens it.
- The last active admin can be neither deleted, demoted nor switched off.
- A new store has operator 1 "Admin" with PIN `1234`, which must be changed at
  first login.

## Reports

| Report | Shows |
|---|---|
| X | The open period so far: receipts, cancellations, totals per VAT rate and per payment method. Changes nothing. |
| Z | The same, and closes the period. Z reports are numbered and kept. |
| By product | Quantity and value per product, for the open period or a closed one |
| By operator | Receipts and value per operator |
| Receipts | Every stored receipt, with reprint |
| Z reports | Every Z report made |

Receipt numbers run on across periods and have no gaps.

## Barcode scanners

1. **USB keyboard-wedge scanner** on the PC that runs the terminal. It types
   the code followed by Enter, so it works in the sale screen with no setup.
2. **Serial scanner** on the second UART. On the DK: D0 (RX) at 9600 baud. A
   code ends with CR, LF or both; a prefix and a suffix to strip are
   configurable.

A scan outside the sale screen fills the barcode field in the product editor,
or jumps to the product in the list.

## Audit trail

Starts, logins and logouts, wrong PINs, PIN changes, Z reports, and changes to
products, VAT rates, operators, the clock and the settings are recorded with
time and operator. The trail holds 64 KiB; beyond that the oldest events go.

```{raw} html
:file: _screens/audit.html
```

## Limits

| | |
|---|---|
| Products | 9999 |
| Operators | 99 |
| Lines on a receipt | 40 |
| Largest receipt total | 999 999.99 |
| Receipts between two Z reports | 5000 |
| Z reports | 4000: about 11 years at one a day |
| Stored receipts | 4 MiB. The oldest closed periods make room; their Z reports stay. |
