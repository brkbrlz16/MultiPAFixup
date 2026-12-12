---
name: Hardware report
about: Tell us whether MultiPAFixup works (or not) on your laptop
title: "[HW] <laptop model> - works / does not work"
labels: hardware-report
---

**Laptop model / BIOS:**
**macOS version:**
**OpenCore version / VoodooI2C version:**
**Windows hardware ID of "MultiPA" device** (`ACPI\VEN_HWSP&DEV_0001&SUBSYS_...`):

**Output of** `ioreg -rl -n HWSP`:
```
```

**Output of** `ioreg -rlw0 -c MultiPAFixup | grep Status`:
```
```

**Result** (speakers after cold boot / after sleep):

**Register dumps (working vs dead), if you have them:**
