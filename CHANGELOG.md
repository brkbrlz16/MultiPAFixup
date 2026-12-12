# Changelog

## 1.1.0 (November 2026)
* Speaker EQ: writes the three biquad filters per channel (`0x20`–`0x22`, `0x40`–`0x42`) as full 20-byte blocks.
  Windows' EQ is a ~100 Hz high-pass (speaker protection) plus two small dips (~700 Hz, ~8 kHz).
  If a block fails to read back, every EQ filter is restored to the flat power-on default.
* `EnableExtras` (default `true`): also writes `0xD8` (de-pop circuit) and `0xD9` (under-voltage options), as the
  Windows driver does. **Removes the short start-up crack** on the author's machine.
* New switches `EnableEQ` and `EnableExtras` in the personality (`Enable` unchanged).
* `Status` now reports the number of registers written, including the wider blocks.

## 1.0.0 (November 2026)
* First public name/structure (renamed from the internal `HWSPProbe`).
* On boot (+1 s) and wake (+0.8 s) writes seven registers (`0x07`, `0x02`, `0x06`, `0x0E`, `0x10`, `0x18`, `0x05`),
  only if they differ, verifies by read-back, retries up to 8 times. No dumps, no GPIO.

## Pre-release history (internal probe builds)
* 0.1 – read-only 256-register dumps at boot / before sleep / after wake.
* 0.2 – dry-run, then write of six byte registers with read-back verification.
* 0.3 – added `0x07` and (failing, 4-byte) coefficient writes. The failure led to the 20-byte block format in 1.1.
* 0.4 – slimmed down: write-if-different, retries, no dumps.
