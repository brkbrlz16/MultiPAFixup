# Analysis: how the MultiPA amp problem was found and fixed

This document records the investigation so it can be checked, reproduced, or adapted to another machine.
Everything below was measured on one Huawei MateBook 16 (AMD Ryzen 7 5800H), macOS Tahoe 26.7.1.

## 1. Starting point

* Codec: Conexant CX11970 (also listed as CX8400). Headphone jack worked on every OS; speakers were silent on
  Linux (any distro/kernel, with pin changes and verbs) and unreliable on macOS.
* On macOS, speakers were enabled via a custom AppleALC layout-id + SimpleHDA, built from a Linux codec dump.
* Speakers sometimes failed after reboot/shutdown, and **always** failed after S3 sleep. A warm reboot from
  Windows (or sometimes a cold boot) restored them.

Hypothesis: the codec is fine; something *after* it (a smart amplifier) loses its state.

## 2. Evidence gathered

* **Windows Device Manager:** *Huawei MultiPA I2C Device*, ACPI `\_SB.I2CD.HWSP`, hardware ID
  `ACPI\VEN_HWSP&DEV_0001&SUBSYS_1EC9324C`, with a per-device file named
  `MULTIPA_DEV_0001_SUBSYS_1EC9324C_FULLFRE_RT9119_config.dat` (the source of the "RT9119" name).
* **Decompiled DSDT:** the `HWSP` device defines only resources: an I2C connection (slave `0x1A`, 400 kHz),
  GPIOs (pins 30, 4 and 8/131 depending on a board-ID check) and an interrupt (GPIO 115). It has no
  initialisation method and no `_PSx` methods, so nothing in ACPI programs the amp.
* **macOS ioreg:** VoodooI2C already creates a `VoodooI2CDeviceNub` named `HWSP` (`i2cAddress` = 26,
  `sclHz` = 400000, `gpioPin` = 115) with **no driver attached**.
* **Windows `MultiPADriver.sys`** (disassembled with `objdump`): source file names `PowerManager.cpp` and
  `SpbI2c.cpp`; strings `POWER_SEQ_ON`, `POWER_SEQ_OFF`, `GpioReadWrite`, "Poweron, PA Gpio / MasterDev register /
  SlaveDev register is configured"; work items `PA_POWERON_WORKITEM_CONTEXT` and
  `POWERON_BY_CODEC_WORKITEM_CONTEXT`; fault-interrupt handling (over-current / under-voltage). The power-on
  path executes a *sequence loaded from the `.dat`* made of 20-byte steps (apply register block, or set a GPIO
  channel, each with an optional delay). Conclusion: the Windows driver re-programs the amp on every power-up.
* The `.dat` itself contains several tables of register records. A first decode of the format matched values
  later observed in the amp (for example register `0x02` = 6, `0x06` = 8, `0x10` = `0x21`, `0x07` = `0x200`), but
  the format was **not** fully decoded; the working values were taken from the amp instead.

## 3. Method: read-only register dumps

A probe kext attached to the `HWSP` nub and read all 256 register addresses (8-bit register address, 4 bytes per
read, raw wire order) in four states. All reads succeeded in every state (`ok=256/256`), so the amp has power and a
working bus even when it is "dead".

| Dump | State | Speakers |
|---|---|---|
| A | macOS boot after a *warm reboot from Windows* | working |
| B | macOS after a *cold boot* | dead |
| P | immediately *before* S3 sleep (after a warm reboot from Windows) | working |
| W | ~2.5 s *after* wake from S3 | dead |

Findings:

* **A ≈ P**: identical apart from a handful of registers that drift between readings (live measurements or
  status, e.g. around `0xE2`–`0xE7`).
* **B ≈ W**: identical to each other. They equal the amp's **power-on default** state.
* **A vs B** (the actual configuration written by Windows):

| Register | Default (B/W) | Configured (A/P) |
|---|---|---|
| `0x02` | `05` | `06` |
| `0x05` | `41` | `01` |
| `0x06` | `00` | `08` |
| `0x07` (16-bit) | `07FF` | `0200` |
| `0x0E` | `03` | `01` |
| `0x10` | `24` | `21` |
| `0x18` | `00` | `18` |
| `0x20`–`0x22`, `0x40`–`0x42` (32-bit words) | `00800000` each | `007ED20D`, `007EC228`, `00782258` |
| `0xC1`–`0xC4`, `0xD4`–`0xD9`, `0xDF`–`0xE7` | (differs) | (differs) |

Conclusion: **S3 sleep and cold boot reset the amp to defaults; only a Windows-style initialisation (or leftover
state from a recent Windows session) configures it.**

Reading-format note: low registers behave as byte registers with auto-increment, `0x07` as a 16-bit register, and
the coefficient area as 32-bit words, so a 4-byte read at `N` shows a "sliding window" over neighbouring
registers. Compare dumps register by register, and remember a single read can span several registers.

## 4. Experiments

| Build | What it did | Result |
|---|---|---|
| probe v0.1 | read-only dumps at boot / pre-sleep / wake | produced dumps A, B, P, W |
| v0.2 | dry-run, then write the 6 byte registers (`0x02,0x06,0x0E,0x10,0x18`, then `0x05`) with read-back | all verified; wake restored the amp, speakers worked after wake |
| v0.3 (extended) | additionally wrote `0x07` and the six coefficient words | `0x07` verified; **all six coefficient writes read back as unchanged (mismatch)**; speakers worked at boot and after sleep |
| v0.4 / 1.0 | only the 7 registers that work, write-if-different, retries, no dumps | boot `OK`, wake `OK`; speakers work at cold boot and after sleep |

The coefficient write format is therefore unknown (or those registers are locked/need a prior step). They are left
at defaults.

## 5. Why the kext only needs I2C

The amp answered I2C normally in the dead state, so it is powered; the register replay alone was enough to restore
sound. The Windows sequences also toggle GPIOs, but they were not needed here and their pin/channel mapping was not
established, so they are not used.

## 6. Open questions

* Exact meaning of each register (no datasheet was used).
* Format of the coefficient writes, and the effect of the unreplicated registers (`0xC1`–`0xC4`, `0xD4`–`0xD9`,
  `0xDF`–`0xE7`) on sound quality.
* Cause of the short crack before sound starts; Windows does not exhibit it. A candidate is that Windows brings the
  amp up and down around streams (idle power-down), whereas this kext leaves it on.
* Whether other Huawei models (other `SUBSYS_` IDs) use the same values.

## 7. Adapting to another machine

1. Confirm the same hardware: ACPI `HWSP0001`, a `VoodooI2CDeviceNub` with `i2cAddress` 26.
2. Dump all 256 registers in a *working* state (boot macOS right after a warm reboot from Windows) and in a *dead*
   state (cold boot, or after sleep) with a read-only probe.
3. Diff the dumps. Registers that differ **and** are stable between two working dumps are the configuration;
   registers that merely drift are likely status.
4. Only then edit the `kItems` table in `MultiPAFixup.cpp`.

## 8. Tools used

`objdump` (PE disassembly), Python (decoding the `.dat` and diffing dumps), the VoodooI2C 2.9.1 API
(`VoodooI2CDeviceNub::writeReadI2C` / `writeI2C`), IORegistryExplorer/`ioreg`, OpenCore DEBUG logs (kext injection
order problem), GitHub Actions / `clang` for builds.
