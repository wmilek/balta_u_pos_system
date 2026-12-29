# Testing

Three suites, all run by CI on every push, together with a cross-build for the
board.

| Suite | Runs on | What it covers |
|---|---|---|
| `tests/pos_core` | `native_sim`, ztest | The business logic alone: VAT rounding, the cart, check digits, roles, printing |
| `tests/posdb` | `native_sim`, ztest, on the simulated flash | Records, reopening, Z closing, removal of old journals, and a power cut between any two writes of every storage operation |
| `tests/ui` | the whole program on `native_sim`, pytest | Every screen, driven through the terminal and the scanner port as a user would |

## Run them

```sh
west twister -T balta_u_pos_system -p native_sim -p nrf5340dk/nrf5340/cpuapp --integration
```

```sh
pip install pytest pyte
pytest balta_u_pos_system/tests/ui --exe build/sim/zephyr/zephyr.exe
```

Two of the UI tests need limits that can be reached in a test: a period of
three receipts and a logout after ten seconds. `tests/ui/test_ui.py` says how
to build that variant.

## Power cuts

The storage suite does not sample power cuts, it enumerates them: for each
operation, a cut after 0 writes, after 1, after 2, and so on until the
operation gets through, each followed by a reopen and a check of the whole
store. [Crash safety](storage/crash-safety.md#how-this-is-tested) describes
what is checked.

The sweep prints how many cut points each operation has, which is its number
of blob writes: 3 for a sale, 1 for editing a product, 5 for a Z report.

## The largest receipt

A receipt of 40 lines with the longest names and the largest numbers is
encoded and must fit one blob. It comes to 2611 bytes of the 4096 available.

## The UI tests are a user

`tests/ui` starts the firmware as a Linux program and attaches a VT100
emulator ([pyte](https://github.com/selectel/pyte)) to its first
pseudo-terminal and a "scanner" to the second. A test presses keys and reads
the screen:

```python
pos.type("3*1", ENTER)
pos.see("Woda")
pos.scan("2000000000107")
pos.see("Chleb")
```

The recording on the [front page](index.md) is made the same way, by
`docs/tools/record_demo.py`, so the demonstration cannot show anything the
firmware does not do.

## Continuous integration

`.github/workflows/build.yml` installs the tools on the runner, fetches Zephyr
and baltaDB at the pinned revisions, and runs twister for `native_sim` and for
`nrf5340dk/nrf5340/cpuapp`, then the UI tests. `.github/workflows/docs.yml`
builds this site with warnings as errors and publishes it from the default
branch.
