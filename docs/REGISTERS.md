# Registers written by MultiPAFixup

Meanings come from the Richtek **RT9119** datasheet (obtained separately; not redistributed here). Values are the
ones found in the amplifier after a Windows session on the author's laptop (`SUBSYS_1EC9324C`) and confirmed against
the Windows driver's configuration table. Multi-byte values are **big-endian on the wire**; the register address is
one byte; the device answers on I2C `0x1A`.

## Core group (always written)

| Reg | Function (datasheet) | Power-on default | Written | Effect |
|---|---|---|---|---|
| `0x02` | I2S format | `0x05` (20-bit I2S) | `0x06` | 24-bit I2S, matching the HDA/I2S link |
| `0x06` | error type | `0x00` | `0x08` | over-current faults latch instead of auto-recovering |
| `0x07` | master volume, 16-bit, 11 used, 0.0625 dB/step | `0x07FF` (mute) | `0x0200` | `0x0180` = 0 dB, `0x0000` = +24 dB, so `0x0200` = **−8 dB** |
| `0x0E` | class-D output gain | `0x03` (4.5×) | `0x01` | 3.5× |
| `0x10` | DC protection | `0x20` (disabled) | `0x21` | DC protection enabled |
| `0x18` | EQ control | `0x00` | `0x18` | EQ and DRC-EQ left/right link on (writes to a CH1 filter are mirrored to CH2) |
| `0x05` | system control | `0x41` (**SHUTDOWN = 1**) | `0x01` | **amplifier on**; written last |

The datasheet's own initialisation sequence uses the same registers (I2S format, DC protection, fault type, volume).
The Windows driver follows it with Huawei's choices (lower gain and volume).

## EQ group (`EnableEQ`)

The speaker filters are **20-byte registers**: five signed 26-bit coefficients in the order
`b0, b1, b2, a1, a2` (3.23 fixed point, `0x00800000` = 1.0), each stored in a 32-bit word, most significant byte
first. `0x20…0x2B` are CH1 BQ1…BQ12; `0x40…0x4B` are CH2. A filter takes effect only after **all five** words have
been written, which is why 4-byte writes (an early attempt) were silently ignored. The power-on default is
`b0 = 0x00800000`, the rest 0 (flat).

Windows programs three filters per channel (identical on both channels):

| Reg | b0 | b1 | b2 | a1 | a2 | Behaviour (computed at 48 kHz) |
|---|---|---|---|---|---|---|
| `0x20` / `0x40` | `007ED20D` | `03025BE5` | `007ED20D` | `00FDA153` | `0382591D` | 2nd-order **high-pass ≈ 100 Hz**: −3 dB at 100 Hz, −12 dB at 50 Hz, −21 dB at 30 Hz |
| `0x21` / `0x41` | `007EC228` | `03069449` | `007B9161` | `00F96BB7` | `0385AC76` | dip ≈ −4 dB around 700 Hz |
| `0x22` / `0x42` | `00782258` | `03A69926` | `00520011` | `005966DA` | `03B5DD96` | dip ≈ −3 dB around 8 kHz |

Purpose: stop the tiny speakers from being driven with bass they cannot reproduce (over-excursion at high volume),
and smooth the response. The kext reads each block back; on failure it rewrites all EQ filters to the flat default.

## Extras group (`EnableExtras`)

| Reg | Function | Default | Written | Notes |
|---|---|---|---|---|
| `0xD8` | de-pop control | `0x09` | `0x01` | de-pop circuit off; also in the datasheet's init sequence. **Removes the start-up crack** on the author's unit |
| `0xD9` | under-voltage protection options | `0x30` (code `011`) | `0x00` | code `000` is listed as reserved; Windows uses it on this hardware, so it is replicated. It relaxes a protection threshold: switch `EnableExtras` off if in doubt |

## Registers that differ between states but are *not* written

| Reg | Reason |
|---|---|
| `0x00`, `0x03` | status: clock detection / error flags (change with I2S activity) |
| `0xC1`–`0xC4`, `0xD4`, `0xDF`–`0xE7` | look like measurement/status readouts (drift between two *working* dumps); not set by the Windows table |

## Observed identity/status values

* `0x01` reads `0x20` on this unit (device identification).
* `0x00` reads `0x6E` while I2S clocks run and `0x7F` without them; `0x03` shows clock-error flags (`0x70`) when
  idle. These are normal and are not faults.
