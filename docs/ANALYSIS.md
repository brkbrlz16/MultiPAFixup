# Analysis: how the MultiPA amplifier problem was found and fixed

Everything here was measured on one Huawei MateBook 16 (AMD Ryzen 7 5800H), macOS Tahoe 26.7.1, OpenCore.

## 1. Starting point

* Codec: Conexant CX11970 (CX8400). Headphones worked everywhere; speakers were silent on Linux (any distro/kernel,
  pin changes, verbs) and unreliable on macOS, where AppleALC with a custom layout-id and SimpleHDA had been built
  from a Linux codec dump.
* On macOS the speakers failed at random after reboot/shutdown and **always** after S3 sleep. A warm reboot from
  Windows (sometimes a cold boot) restored them.

Hypothesis: the codec is fine; a component after it loses its state.

## 2. Evidence

* **Windows:** device *Huawei MultiPA I2C Device*, ACPI `\_SB.I2CD.HWSP`, hardware ID
  `ACPI\VEN_HWSP&DEV_0001&SUBSYS_1EC9324C`; a per-device file
  `MULTIPA_DEV_0001_SUBSYS_1EC9324C_FULLFRE_RT9119_config.dat` (source of the "RT9119" name).
* **DSDT:** the `HWSP` device defines only resources: an I2C connection (slave `0x1A`, 400 kHz), GPIOs (pins 30, 4 and
  8/131 depending on a board-ID check) and an interrupt (GPIO 115). No initialisation method, no `_PSx`: nothing in
  ACPI programs the amp.
* **macOS ioreg:** VoodooI2C already creates a `VoodooI2CDeviceNub` named `HWSP` (`i2cAddress` 26, `sclHz` 400000,
  `gpioPin` 115) with **no driver attached**.
* **`MultiPADriver.sys`** (disassembled): sources `PowerManager.cpp` and `SpbI2c.cpp`; strings `POWER_SEQ_ON`,
  `POWER_SEQ_OFF`, `GpioReadWrite`, "Poweron, PA Gpio / MasterDev register / SlaveDev register is configured";
  work items `PA_POWERON_WORKITEM_CONTEXT` and `POWERON_BY_CODEC_WORKITEM_CONTEXT`; fault-interrupt handling. The
  power-on path executes a *sequence loaded from the `.dat`*, built from 20-byte steps (apply a register block or
  set a GPIO channel, each with an optional delay). Conclusion: the driver re-programs the amp at every power-up.
* **The `.dat`** contains several tables of `(size, register, mask, value)` records plus a table of register widths.
  The format was never fully decoded; the working values were taken from the amp itself and later matched against
  the datasheet.

## 3. Method: read-only register dumps

A probe kext attached to the nub and read all 256 register addresses (8-bit address, 4 bytes per read, wire order) in
four states. Every read succeeded in every state, so the amp is powered and reachable even when "dead".

| Dump | State | Speakers |
|---|---|---|
| A | macOS after a *warm reboot from Windows* | working |
| B | macOS after a *cold boot* | dead |
| P | immediately before S3 sleep | working |
| W | ~2.5 s after wake from S3 | dead |

Raw files: [`dumps/`](dumps/). Findings:

* **A ≈ P** and **B ≈ W**; differences inside a pair are limited to a few status/measurement bytes.
* **B/W equal the amp's power-on default.** S3 and a cold boot reset the amp; only Windows' initialisation (or leftover
  state from a recent Windows session) configures it.
* **A vs B** (what Windows writes): see [REGISTERS.md](REGISTERS.md).

Reading note: low registers behave as byte registers with auto-increment, `0x07` as 16-bit, the filter area as
20-byte blocks, so a 4-byte read at `N` is a "sliding window" over neighbouring registers. Compare dumps register by
register and remember one read can span several registers.

## 4. Experiments

| Build | What it did | Result |
|---|---|---|
| probe 0.1 | read-only dumps at boot / before sleep / after wake | produced dumps A, B, P, W |
| 0.2 | dry run, then write six byte registers with read-back | all verified; speakers worked after wake |
| 0.3 | + `0x07`, + 4-byte coefficient writes | `0x07` verified; **coefficient writes all failed to read back**; speakers worked |
| 0.4 | write-if-different, retries, no dumps | boot `OK`, wake `OK`; basis of 1.0 |
| 1.0 | renamed; 7 registers | speakers work at cold boot and after sleep |
| 1.1 | + EQ as 20-byte blocks, + `0xD8`/`0xD9` | `10` registers written with EQ, `12` with extras, all verified; **start-up crack gone with extras** |

Why the 4-byte coefficient writes failed was solved with the Richtek datasheet: the filter registers are 20 bytes
and update only after all five coefficients are written.

## 5. Why only I2C is needed

The amp answers I2C normally in the dead state, so it is powered; register replay alone restored sound. The Windows
sequences also toggle GPIOs, but they were not needed and their channel-to-pin mapping was never established.

## 6. Results

* Speakers work after cold boot and after S3 sleep/wake (the original problem).
* The EQ is audibly unremarkable at normal volume (it removes bass the speakers barely reproduce) but protects the
  speakers at high volume.
* `EnableExtras` removes the short start-up crack (the de-pop control, `0xD8`, is the likely cause; not isolated).
* Still quieter and less "rich" than Windows. The amp's gain registers match Windows; the remaining difference is
  most likely Windows' sound enhancements (Nahimic/Senary/Huawei APOs), which have no macOS equivalent.

## 7. Open questions

* Which of `0xD8`/`0xD9` removes the crack (both are written together).
* The effect of unreplicated registers (`0xC1`–`0xC4`, `0xD4`, `0xDF`–`0xE7`); they look like status.
* Whether other Huawei models (other `SUBSYS_` IDs) use the same values.
* Windows' runtime behaviour (power down when idle, fault-interrupt handling) is not replicated.

## 8. Adapting to another machine

1. Confirm the hardware: ACPI `HWSP0001`, a `VoodooI2CDeviceNub` with `i2cAddress` 26, an RT9119 behind it.
2. Dump all 256 registers in a **working** state (boot macOS right after a warm reboot from Windows) and in a
   **dead** state (cold boot, or just after sleep) with a read-only probe. The probe is small: a kext that matches the
   same nub and calls `writeReadI2C` for each register.
3. Diff the dumps. Registers that differ **and** are stable between two working dumps are configuration; registers
   that merely drift are status. Use the datasheet to confirm what each does.
4. Only then edit the table in `MultiPAFixup.cpp` (`kItems`), keeping `0x05` (amp on) last and read-back checks in
   place.
5. Please open a *Hardware report* issue with your findings.

## 9. Tools used

`objdump` (PE disassembly), Python (decoding the `.dat`, diffing dumps, filter response), the VoodooI2C 2.9.1 API
(`writeReadI2C` / `writeI2C`), IORegistryExplorer/`ioreg`, OpenCore DEBUG logs (kext-order problem), GitHub Actions
and `clang` for builds, and the Richtek RT9119 datasheet.
