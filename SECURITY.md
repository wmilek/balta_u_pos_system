# Security

This is a demonstration project, not a product. Only the latest commit on the
default branch gets fixes.

Please report a vulnerability privately, not in a public issue: on the
repository's **Security** tab, choose **Report a vulnerability**.

These weaknesses are known and accepted for a demo ([`DESIGN.md`](DESIGN.md) §6):

- The first operator starts with PIN `1234`, and the demonstration data adds
  operators with documented PINs.
- Someone who can read the flash can recover a short PIN by trying all
  combinations.
- On the nRF5340-DK, PIN salts come from a random source that is not truly random.

Problems in the storage stack belong in
[baltadb](https://github.com/wmilek/baltadb).
