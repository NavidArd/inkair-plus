# Contributing to Ink Air Plus

Thanks for helping make Ink Air Plus better. Issues, ideas, print reports and pull requests are all welcome.

## Before you open a pull request

- **Print and test what you change.** Say in the pull request what you printed, with which printer and material, and how it went. Photos help a lot.
- **Keep one change per pull request.** A new mount, a fix and a firmware feature are three pull requests.
- **CAD:** add the STEP in `cad/` and the print-ready STL in `print/`, with the same name. Optional parts go in the `optional/` folders.
- **Firmware:** keep it building for the M5Stack CoreInk with the ESP32 board package 2.0.17, and describe how you tested it on hardware.
- **New files** should start with these two lines (as a comment in code, or in the file header where possible):

  <!-- REUSE-IgnoreStart -->
  ```
  SPDX-FileCopyrightText: <year> <your name>
  SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
  ```

  for firmware, or `CC-BY-NC-SA-4.0` as the identifier for CAD, print files and docs.
  <!-- REUSE-IgnoreEnd -->

## License of your contribution

By opening a pull request or otherwise submitting a contribution to this repository, you agree that:

1. **Same license as the project.** Your contribution is licensed to everyone under the license of the folder it goes into: [PolyForm Noncommercial 1.0.0](firmware/LICENSE) for `firmware/`, [CC BY-NC-SA 4.0](LICENSES/CC-BY-NC-SA-4.0.txt) for everything else.
2. **Extra grant to the maintainer.** You also grant Navid (https://github.com/NavidArd), the maintainer of Ink Air Plus, a perpetual, worldwide, non-exclusive, royalty-free and irrevocable license to use, copy, modify, distribute, sublicense and sell your contribution, including as part of commercial Ink Air Plus products, and to release it under other license terms in the future.
3. **It is yours to give.** The contribution is your own work, or you have the right to submit it under these terms, and it does not include anyone else's work under terms that conflict with them.

You keep the copyright to your contribution, and you will be credited in the commit history.

If you do not agree to point 2, say so in your pull request before it is merged, and it will not be merged.
