# Contributing

Changes reach the default branch only through a pull request:

1. Work on a branch, or on a fork.
2. Run the tests; see *Test* in [`README.md`](README.md). Add tests for changed
   behavior, and update [`DESIGN.md`](DESIGN.md) when the design changes.
3. Open a pull request. It can be merged once the `build` check passes and every
   review conversation is resolved.

Start each new source file with an `SPDX-License-Identifier: Apache-2.0` line.
Contributions are licensed under the [Apache License 2.0](LICENSE).

The rules for the default branch are kept in
[`.github/rulesets/default-branch.json`](.github/rulesets/default-branch.json).
GitHub does not read that file by itself: after changing it, import it under
*Settings > Rules > Rulesets*.
