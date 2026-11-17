# MultiPAFixup

**Brings the Huawei "MultiPA" speaker amplifier back to life on macOS: at every boot and after every sleep/wake.**

A small kernel extension (VoodooI2C satellite) for Huawei laptops whose internal speakers are driven by an
I2C-controlled smart amplifier (`RT9119`, ACPI `HWSP0001`) that **only the Windows driver knows how to
initialise**. Without it, the speakers are silent on macOS (and Linux) after a cold boot or after S3 sleep,
while the headphone jack works fine.

> **Status:** works on the author's machine (see [Tested on](#tested-on)). Not tested anywhere else.
> **Written with AI assistance** (see [Credits](#credits--ai-disclosure)): read the code before you trust it.

---

## The problem

On a Huawei MateBook 16 (AMD Ryzen 7 5800H) running macOS via OpenCore:

* The audio **codec** (Conexant CX11970, a.k.a. CX8400) works: AppleALC with a custom layout-id (15 for this particular laptop) + SimpleHDA
  gives sound on the headphone jack and, in principle, the speakers.
* The **speakers were randomly silent** after boot/shutdown, and **always silent after S3 sleep/wake**.
* A *warm reboot from Windows* fixed it. A cold boot fixed it only sometimes.
* On Linux the speakers never worked at all, whatever the kernel, pin quirks or verbs tried.

The headphone jack never failed, which pointed away from the codec and towards the part *after* it.

## The cause

Between the codec and the speakers sits an I2C-controlled amplifier:

| Item | Value |
|---|---|
| Windows device name | **Huawei MultiPA I2C Device** (`MultiPADriver.sys`) |
| ACPI path | `\_SB.I2CD.HWSP` |
| ACPI HID / Windows hardware ID | `HWSP0001` / `ACPI\VEN_HWSP&DEV_0001&SUBSYS_1EC9324C` |
| Amp model (from the Windows driver's config file name) | **RT9119** (`MULTIPA_DEV_0001_SUBSYS_1EC9324C_FULLFRE_RT9119_config.dat`). The silicon vendor was not verified. |
| I2C address / speed | `0x1A` (7-bit), 400 kHz, on the AMD I2C controller behind `\_SB.I2CD` |
| Interrupt line | GPIO 115 (not used by this project) |
| Codec | Conexant CX11970 / CX8400, on HDA controller `PciRoot(0x1)/Pci(0x8,0x1)/Pci(0x0,0x6)` |

The amplifier **loses its whole register configuration** whenever its supply is cut: on a cold boot and in
S3 sleep. The Windows driver re-programs it on every power-up (it has explicit `POWER_SEQ_ON` /
`POWER_SEQ_OFF` steps driven by a vendor `.dat` table). **Nothing in ACPI does this, and neither macOS nor
Linux has a driver**, so the amp stays in its power-on default state and the speakers are silent.

That explains every symptom: a warm reboot from Windows leaves the amp powered *and configured*, so macOS
works "by luck"; a cold boot or S3 wipes it; and the headphone jack bypasses the amp entirely.

## The fix

MultiPAFixup attaches to the `VoodooI2CDeviceNub` that VoodooI2C already creates for `HWSP0001` and, about 1 s
after boot and 0.8 s after every wake, brings the amp into the configuration Windows leaves it in:

1. Read each target register over I2C.
2. Write it only if it differs from the target.
3. Read it back and verify. Retry (up to 8 times) if the bus is not ready yet.

Registers written (8-bit register address; values are big-endian on the wire; **`0x05` is written last**, as in
the Windows table):

| Order | Register | Width | Value | Power-on default |
|---|---|---|---|---|
| 1 | `0x07` | 16-bit | `0x0200` | `0x07FF` |
| 2 | `0x02` | 8-bit | `0x06` | `0x05` |
| 3 | `0x06` | 8-bit | `0x08` | `0x00` |
| 4 | `0x0E` | 8-bit | `0x01` | `0x03` |
| 5 | `0x10` | 8-bit | `0x21` | `0x24` |
| 6 | `0x18` | 8-bit | `0x18` | `0x00` |
| 7 | `0x05` | 8-bit | `0x01` | `0x41` |

These values were **not taken from a datasheet** (none was available). They are exactly the values found in
the amp after a Windows session on the same laptop, identified by diffing register dumps (see
[docs/ANALYSIS.md](docs/ANALYSIS.md)). The *meaning* of each register is therefore not documented here.

No GPIOs are touched: the amp still answers on I2C after a cold boot and after sleep, so none were needed.

## Requirements

* macOS with OpenCore. Tested on **macOS Tahoe 26.7.1**.
* **VoodooI2C** (tested 2.9.1, with its bundled VoodooGPIO 1.1) already working. MultiPAFixup is a satellite
  of VoodooI2C and needs the `HWSP0001` nub it creates.
* A working audio path for the codec itself (AppleALC / SimpleHDA or equivalent). This kext does **not** touch
  the codec.

## Installation

1. Build the kext (see [Building](#building)) or take it from a release.
2. Copy `MultiPAFixup.kext` to `EFI/OC/Kexts/`.
3. Add it in `config.plist` → `Kernel` → `Add`:

   | Key | Value |
   |---|---|
   | `BundlePath` | `MultiPAFixup.kext` |
   | `ExecutablePath` | `Contents/MacOS/MultiPAFixup` |
   | `PlistPath` | `Contents/Info.plist` |
   | `Enabled` | `true` |

4. ### ⚠️ Kext order matters
   `MultiPAFixup.kext` **must be listed after the main `VoodooI2C.kext`**. Being after VoodooI2C's plug-ins
   (`VoodooInput`, `VoodooI2CServices`, `VoodooGPIO`) is **not enough**. The main kext is injected later than its
   plug-ins. If the order is wrong, OpenCore's DEBUG log shows:

   ```
   OCAK: com.alexandred.VoodooI2C not in Boot KC, using kernel stub for symbol-only deps
   OCAK: Symbol __ZN18VoodooI2CDeviceNub9metaClassE has 0-value
   OCAK: RIP-relative overflow in com.multipafixup.kext ...
   OC: Prelinked injection MultiPAFixup.kext () - Invalid Parameter
   ```

   (The empty `()` is your `Comment` field, not a missing executable.) The fix is simply to move the entry down
   in `Kernel` → `Add`. OpenCore's *OC Snapshot* orders kexts by dependency automatically.
5. Reboot (cold boot).

## Verifying it works

```sh
ioreg -rlw0 -c MultiPAFixup | grep Status
```

Expected, after boot and again after a sleep/wake:

```
"Status" = "boot: OK (attempt 1, 7 reg written)"
"Status" = "wake: OK (attempt 1, 7 reg written)"
```

(Use `-r`: without it `ioreg -l` dumps the *entire* registry.) If the amp was already configured
(for example after a warm reboot from Windows), it reports `0 reg written`. That is fine.
`FAILED` means a register would not read back correctly.

To disable the kext without removing it, set `Enable` to `false` in its `Info.plist` personality.

## Troubleshooting

| Symptom | Likely cause |
|---|---|
| `Prelinked injection … Invalid Parameter` in the OC log | Kext order, see above. |
| Kext injected but `ioreg -rlw0 -c MultiPAFixup` shows nothing | VoodooI2C did not create the `HWSP0001` nub: check `ioreg -rl -n HWSP` for a `VoodooI2CDeviceNub` with `i2cAddress = 26`. |
| `Status` says `FAILED` | The amp did not respond or verify. Is I2C working at all (touchpad OK)? |
| Speakers silent but `Status` is `OK` | The problem is upstream of the amp (codec/AppleALC/SimpleHDA), not this kext. |
| Short, quiet "crack" before sound / during boot | See limitations. |

## Known limitations

* **Tested on exactly one machine.** Other Huawei/Honor laptops with `HWSP0001` may or may not use the same
  register values. **Do not run it blindly on other hardware**: compare your own register dumps first
  (method in [docs/ANALYSIS.md](docs/ANALYSIS.md)). Writing wrong values to an audio amplifier can in
  principle produce loud or distorted output.
* **Tuning is not identical to Windows.** Windows also programs filter/EQ-like coefficient words
  (registers around `0x20`–`0x22`, `0x40`–`0x42`) and further registers (`0xC1`–`0xC4`, `0xD4`–`0xD9`,
  `0xDF`–`0xE7`). Experimental writes to the coefficient words did not take effect (read-back mismatch) and are
  **not** replayed. Speakers work, but the frequency response may differ from Windows.
* **Short cracks.** A brief, quiet crack can be heard during boot and before sound starts. It is believed to be
  codec power-up noise that was previously masked because the amp was off. Not confirmed; Windows does not do it.
* **No sound before the amp is initialised.** Anything played before macOS loads the kext (for example the
  OpenCore boot chime) will not come out of the speakers unless the amp happens to be configured already.
* Only the initial configuration is replicated; Windows' runtime handling (idle power-down, fault interrupts)
  is not.

## How it was found (short version)

1. `ioreg` showed VoodooI2C already exposes the amp as a driverless nub (`i2cAddress` 26).
2. The DSDT `HWSP` device carries only resources (I2C address, GPIOs, interrupt), with no initialisation.
3. The Windows `MultiPADriver` contains `POWER_SEQ_ON/OFF` logic and a per-device `.dat` register table.
4. A read-only probe kext dumped the 256 amp registers in four states: warm-from-Windows (works), cold boot
   (dead), just before sleep (works), just after wake (dead). The two "dead" dumps were identical and equal to
   the power-on default; the two "working" dumps were identical to each other.
5. Replaying the differing registers, with read-back verification, restored sound at boot and after sleep.

Full details: **[docs/ANALYSIS.md](docs/ANALYSIS.md)**.

## Building

Needs only the Xcode Command Line Tools and `git` (no full Xcode):

```sh
./build.sh          # produces build/MultiPAFixup.kext
```

The script fetches the Acidanthera **MacKernelSDK** and the **VoodooI2C 2.9.1** headers, compiles with
`clang`, and links with Apple's classic linker (the new linker emits chained fixups that OpenCore cannot inject;
it falls back to the default linker with a warning if the classic one is unavailable).

No Mac handy? Push this repository to GitHub and run the *Build MultiPAFixup* workflow (Actions tab). The
artifact is the built kext.

## Tested on

| | |
|---|---|
| Laptop | Huawei MateBook 16, AMD Ryzen 7 5800H |
| Codec | Conexant CX11970 (CX8400) |
| Amp | RT9119 behind `HWSP0001` |
| macOS | Tahoe 26.7.1 |
| Audio | AppleALC (custom layout-id (15 for this particular laptop)) + SimpleHDA |
| VoodooI2C | 2.9.1 (VoodooGPIO 1.1) |
| OpenCore | 1.0.8 |

Verified: speakers work after cold boot (amp in default state) and after S3 sleep/wake; headphone jack unaffected.

## Credits & AI disclosure

* **Me** (project owner): hardware, ACPI/driver/ioreg collection, all testing, register dumps and logs,
  and direction of the investigation.
* **Claude** (AI assistant by Anthropic): analysis of the DSDT, ioreg and Windows driver package; design of the
  methodology; the kext source, build tooling and documentation.

**This project was written with the help of AI.** The code was iterated against real hardware by the owner, but
it is kernel-level code that talks to audio hardware. Review it before use and use it at your own risk.

Prior art and references:

* [hoaug-tran/CirrusAudioFixup](https://github.com/hoaug-tran/CirrusAudioFixup), a similar idea (I2C amp
  initialisation on macOS) for different amplifier hardware, used as a conceptual reference only. No code was
  taken from it.
* [VoodooI2C](https://github.com/VoodooI2C/VoodooI2C): provides `VoodooI2CDeviceNub` and the I2C bus access.
* [Acidanthera MacKernelSDK](https://github.com/acidanthera/MacKernelSDK) and
  [OpenCorePkg](https://github.com/acidanthera/OpenCorePkg).
* The device's own Windows driver package (`MultiPADriver`) and the machine's ACPI tables, used for analysis.
  **They are not redistributed here**; extract them from your own Windows install if you need them.

## License

VoodooI2C is GPL-licensed and this kext links against it. So, to comply with it, this program is also protected by the GPL license.

## Disclaimer

Provided as is, without warranty. Not affiliated with or endorsed by Huawei, Apple, Anthropic or any chip
vendor. Names are used only to identify hardware.
