# Contributing

Thanks for looking. This project fixes one very specific problem on one specific laptop family, so the most
useful contribution is **a hardware report** (does it work on your model, and with which register values?).

## Hardware reports

Open an issue with the *Hardware report* template. Please include:

* laptop model and board/BIOS, macOS version, OpenCore and VoodooI2C versions
* `ioreg -rl -n HWSP` output (should show a `VoodooI2CDeviceNub` with `i2cAddress = 26`)
* the Windows hardware ID of the "MultiPA" device (`ACPI\VEN_HWSP&DEV_0001&SUBSYS_xxxxxxxx`)
* if possible, register dumps in a *working* and a *dead* state (see `docs/ANALYSIS.md`, "Adapting")

Other models can have different register values. **Do not run the kext unmodified on hardware that has not been
checked**: it writes to an audio amplifier.

## Code

* Keep changes small and explain *why* in the pull request; this is kernel code.
* Anything that writes a new register needs: the datasheet reference or dump evidence, and a read-back check.
* You cannot "test" in CI (it needs the hardware); describe what you tested.

## AI-assisted project

Most of the analysis and code was written with an AI assistant (Claude, by Anthropic) and verified on real
hardware by the maintainer. Review everything critically. Pull requests that were AI-assisted are welcome, but say so.
