# MultiPAFixup

**Speakers on macOS for Huawei laptops with the "MultiPA" I2C smart amplifier: working at every boot and after every sleep/wake.**

A small kernel extension (a satellite of [VoodooI2C](https://github.com/VoodooI2C/VoodooI2C)) that
re-initialises the I2C-controlled speaker amplifier (RT9119, ACPI `HWSP0001`) which, on these laptops, only the
Windows driver knows how to set up. Without it the internal speakers are silent on macOS (and Linux) after a cold
boot or after S3 sleep, while the headphone jack works.

> **Status:** works on my Huawei MateBook 16 (AMD Ryzen 7 5800H) on macOS Tahoe.
> **Not tested on any other model.** Read [Before you use it](#before-you-use-it).
> **Written with AI assistance**: see [Credits & AI disclosure](#credits--ai-disclosure).

## Contents
[The problem](#the-problem) · [The cause](#the-cause) · [The fix](#the-fix) · [Before you use it](#before-you-use-it) ·
[Install](#install) · [Verify](#verify) · [Settings](#settings) · [Troubleshooting](#troubleshooting) ·
[Limitations](#known-limitations) · [How it was found](#how-it-was-found) · [Build](#build) ·
[Tested on](#tested-on) · [Credits](#credits--ai-disclosure) · [License](#license)

## The problem

On a Huawei MateBook 16 (AMD) running macOS through OpenCore, with a working audio codec (AppleALC custom
layout-id 15 + SimpleHDA):

* speakers were **randomly silent after boot/shutdown** and **always silent after S3 sleep**;
* a *warm reboot from Windows* brought them back; a cold boot sometimes did;
* on Linux the speakers never worked, whatever kernel, distro, pin quirk or verb was tried;
* the **headphone jack always worked**.

That last point is the clue: the codec is fine; something *after* it is not.

## The cause

Between the codec and the speakers sits a class-D amplifier controlled over I2C:

| Item | Value |
|---|---|
| Windows device | **Huawei MultiPA I2C Device** (`MultiPADriver.sys`) |
| ACPI path | `\_SB.I2CD.HWSP` |
| ACPI HID / Windows hardware ID | `HWSP0001` / `ACPI\VEN_HWSP&DEV_0001&SUBSYS_1EC9324C` |
| Amplifier | **Richtek RT9119** (named in the Windows driver's `…_RT9119_config.dat`; datasheet confirms the register map) |
| I2C | address `0x1A` (7-bit), 400 kHz, on the AMD I2C controller behind `\_SB.I2CD` |
| Interrupt | GPIO 115 (unused here) |
| Codec | Conexant CX11970 (CX8400), HDA controller `PciRoot(0x1)/Pci(0x8,0x1)/Pci(0x0,0x6)` |

The amplifier **loses its register configuration whenever it loses power**: on a cold boot and during S3.
The Windows driver re-programs it at every power-up. **Nothing in ACPI does this, and macOS/Linux have no driver**,
so the amp sits in its power-on default state (output off) and the speakers stay silent.

That explains every symptom: a warm reboot from Windows leaves the amp powered *and configured*; a cold boot or S3
wipes it; the headphone jack bypasses the amp entirely so it always outputs sound.

## The fix

MultiPAFixup attaches to the `VoodooI2CDeviceNub` that VoodooI2C already creates for `HWSP0001` and, ~1 s after
boot and ~0.8 s after every wake, puts the amp into the configuration the Windows driver leaves it in:

1. read the register over I2C;
2. write it **only if it differs** from the target;
3. read it back and verify; retry (up to 8×) while the bus is not ready.

What gets written (see [docs/REGISTERS.md](docs/REGISTERS.md) for the meaning of each register):

| Group | Registers | Purpose |
|---|---|---|
| core | `0x02, 0x06, 0x07, 0x0E, 0x10, 0x18`, then **`0x05` last** | I2S format, fault behaviour, master volume, class-D gain, DC protection, EQ link, **amp on** |
| EQ (`EnableEQ`) | `0x20–0x22`, `0x40–0x42` | Windows' speaker EQ: ~100 Hz high-pass (speaker protection) plus two small dips |
| extras (`EnableExtras`) | `0xD8, 0xD9` | de-pop / under-voltage options exactly as Windows sets them; **removes the start-up crack** |

No GPIOs are touched: the amp keeps answering on I2C after a cold boot and after sleep.

## Before you use it

* The register values are **specific to this laptop's Windows configuration** (`SUBSYS_1EC9324C`). Other Huawei
  models with `HWSP0001` may use different values.
* The kext **writes to an audio amplifier**. Wrong values can in principle cause loud or distorted output. On
  unverified hardware, first compare your own register dumps with this repository's (see
  [docs/ANALYSIS.md](docs/ANALYSIS.md#8-adapting-to-another-machine)) and **start with low volume**.
* It is kernel code written with AI help. Read it (it is ~150 lines).

## Install

Requirements: macOS with OpenCore; **VoodooI2C** (tested 2.9.1, with VoodooGPIO 1.1) already working; a working codec
audio path (AppleALC / SimpleHDA or equivalent). This kext does not touch the codec.

1. Build the kext ([Build](#build)) or download it from the Releases page.
2. Copy `MultiPAFixup.kext` to `EFI/OC/Kexts/`.
3. `config.plist` → `Kernel` → `Add`:

   | Key | Value |
   |---|---|
   | `BundlePath` | `MultiPAFixup.kext` |
   | `ExecutablePath` | `Contents/MacOS/MultiPAFixup` |
   | `PlistPath` | `Contents/Info.plist` |
   | `Enabled` | `true` |

4. ### ⚠️ Kext order matters
   List `MultiPAFixup.kext` **after the main `VoodooI2C.kext`**. Being after VoodooI2C's *plug-ins*
   (`VoodooInput`, `VoodooI2CServices`, `VoodooGPIO`) is **not** enough: the main kext is injected after them. With
   the wrong order the OpenCore DEBUG log shows:

   ```
   OCAK: com.alexandred.VoodooI2C not in Boot KC, using kernel stub for symbol-only deps
   OCAK: Symbol __ZN18VoodooI2CDeviceNub9metaClassE has 0-value
   OCAK: RIP-relative overflow in com.multipafixup.kext ...
   OC: Prelinked injection MultiPAFixup.kext () - Invalid Parameter
   ```
   (The empty `()` is your `Comment` field, not a missing executable.) Move the entry further down. ProperTree's
   *OC Snapshot* orders kexts by dependency automatically.
5. Cold boot.

## Verify

```sh
ioreg -rlw0 -c MultiPAFixup | grep Status
```

```
"Status" = "boot: OK (attempt 1, 12 reg written)"      # after boot (amp was in default state)
"Status" = "wake: OK (attempt 1, 12 reg written)"      # after sleep/wake
```

`0 reg written` is also fine (amp was already configured, e.g. after a warm reboot from Windows). `FAILED`
means a register would not read back. If an EQ block fails, the status says so and the EQ is restored to flat.
(Use `-r`: without it `ioreg -l` dumps the whole registry.)

## Settings

In the kext's `Info.plist`, personality `MultiPAFixup`:

| Key | Default | Meaning |
|---|---|---|
| `Enable` | `true` | `false` = do nothing (`Status` = `disabled`) |
| `EnableEQ` | `true` | write Windows' speaker EQ (speaker protection + tone) |
| `EnableExtras` | `true` | write `0xD8`/`0xD9` as Windows does; removes the start-up crack. `0xD9` relaxes an under-voltage option, as Windows does on this hardware |

Changes need a reboot. If you ever rebuild the kext, check these flags are still what you want.

## Troubleshooting

| Symptom | Likely cause |
|---|---|
| `Prelinked injection … Invalid Parameter` | Kext order, see [Install](#install) step 4. |
| Injected, but `ioreg -rlw0 -c MultiPAFixup` is empty | VoodooI2C did not create the nub: `ioreg -rl -n HWSP` should show a `VoodooI2CDeviceNub` with `i2cAddress = 26`. |
| `Status` = `FAILED` | Amp did not respond/verify. Is I2C otherwise healthy (touchpad)? |
| Speakers silent, `Status` OK | Problem is upstream of the amp (codec / AppleALC / SimpleHDA). |
| Quieter than Windows | Expected, see limitations. |

## Known limitations

* **One machine tested.** See [Before you use it](#before-you-use-it).
* **Quieter / less "rich" than Windows.** The amp's own gain registers already match Windows, so the difference
  comes earlier in the chain: Huawei's Windows driver ships Senary/Huawei audio effects (APOs: EQ, loudness, limiter) that
  macOS lacks. A system-wide software EQ on macOS is the safe lever; raising the amp's master volume is not.
* **Not replicated:** registers `0xC1`–`0xC4`, `0xD4`, `0xDF`–`0xE7` (they look like status/measurement
  readouts, not settings), and Windows' runtime handling (idle power-down, fault interrupts, per-stream power).
* **No sound before the kext loads (sometimes)**, e.g. the OpenCore boot chime may not play through the speakers unless the amp
  happens to be configured already before macOS or Windows boots.

## How it was found

1. `ioreg` showed VoodooI2C already exposes the amp as a driverless nub (`i2cAddress` 26).
2. The DSDT `HWSP` device carries only resources (I2C address, GPIOs, interrupt), no initialisation.
3. The Windows `MultiPADriver` has `POWER_SEQ_ON/OFF` logic driven by a per-device `.dat` table.
4. A read-only probe dumped all 256 amp registers in four states: warm-from-Windows (works), cold boot (dead),
   before sleep (works), after wake (dead). Dead = power-on default in both cases; working = Windows' configuration.
5. Replaying the differing registers with read-back restored sound at boot and after sleep.
6. The Richtek datasheet explained the registers and why 4-byte EQ writes failed (EQ filters are 20-byte registers),
   leading to the EQ and "extras" groups.

Details, data and the experiment log: **[docs/ANALYSIS.md](docs/ANALYSIS.md)**, **[docs/REGISTERS.md](docs/REGISTERS.md)**,
and raw dumps in **[docs/dumps/](docs/dumps/)**.

## Build

Needs only the Xcode Command Line Tools and `git`:

```sh
./build.sh        # -> build/MultiPAFixup.kext
```

`build.sh` fetches the Acidanthera **MacKernelSDK** and the **VoodooI2C 2.9.1** headers, compiles with `clang`,
and links with Apple's *classic* linker (the new linker emits chained fixups that OpenCore cannot inject; it falls
back to the default linker with a warning). No Mac handy? Push to GitHub and run the *Build MultiPAFixup*
workflow; the artifact is the kext.

## Tested on

| | |
|---|---|
| Laptop | Huawei MateBook 16, AMD Ryzen 7 5800H |
| Codec / amp | Conexant CX11970 (CX8400) / RT9119 behind `HWSP0001` |
| macOS | Tahoe 26.7.1 |
| Audio | AppleALC (custom layout-id 15) + SimpleHDA |
| VoodooI2C | 2.9.1 (VoodooGPIO 1.1) |
| OpenCore | 1.0.8 |

Verified: speakers work after a cold boot and after S3 sleep/wake; headphones unaffected; no distortion; no
start-up crack with `EnableExtras`; in daily use for weeks.

## Credits & AI disclosure

* **brkbrlz16** (me): hardware, collecting ACPI tables/ioreg/driver package, all testing, register dumps
  and logs, and direction of the investigation.
* **Claude** (AI assistant by Anthropic): analysis of the DSDT, ioreg, Windows driver and datasheet; methodology; kext
  source, build tooling and documentation.

**This project was written with the help of AI.** It was iterated against real hardware by me, but it is
kernel-level code that drives audio hardware: review it and use it at your own risk.

References:

* [VoodooI2C](https://github.com/VoodooI2C/VoodooI2C): `VoodooI2CDeviceNub` and the I2C bus access.
* [Acidanthera MacKernelSDK](https://github.com/acidanthera/MacKernelSDK) and [OpenCorePkg](https://github.com/acidanthera/OpenCorePkg).
* Richtek **RT9119** datasheet (register map; not redistributed here).
* [hoaug-tran/CirrusAudioFixup](https://github.com/hoaug-tran/CirrusAudioFixup): similar idea for a different amp;
  conceptual reference only, no code used.
* The device's own Windows driver package and the machine's ACPI tables were used for analysis and are **not**
  redistributed here.

## License

[MIT](LICENSE). VoodooI2C (which this kext links against at run time and whose headers are fetched at build time)
has its own license: check it if you redistribute binaries.

## Disclaimer

Provided as is, without warranty. Not affiliated with or endorsed by Huawei, Richtek, Apple or Anthropic. Product
names are used only to identify hardware.
