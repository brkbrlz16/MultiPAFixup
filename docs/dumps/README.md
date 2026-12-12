# Raw register dumps

Four read-only dumps of all 256 register addresses of the amplifier (I2C `0x1A`), taken with a throw-away probe
kext on the author's laptop. Each line holds 8 registers; each value is the 4 bytes read starting at that
register address, so neighbouring entries overlap and a multi-byte register shows up as a sliding window.

| File | State | Speakers |
|---|---|---|
| `A_working_warm-reboot-from-windows.txt` | macOS after a warm reboot from Windows | working |
| `B_dead_cold-boot.txt` | macOS after a cold boot | dead |
| `P_working_before-sleep.txt` | just before S3 sleep | working |
| `W_dead_after-wake.txt` | ~2.5 s after S3 wake | dead |

`A ≈ P` and `B ≈ W`; differences are limited to a few status/measurement bytes. See [`../ANALYSIS.md`](../ANALYSIS.md).
