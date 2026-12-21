# USB Formatter for PS4

A native PlayStation 4 homebrew USB formatter with a simple Rufus-inspired interface.

## Target v0.1
- Removable USB mass-storage selection and capacity display
- MBR or GPT partition table
- FAT32 or exFAT filesystem
- Volume label, cluster-size selection and quick-format option
- Progress reporting, clear errors and explicit destructive confirmation

## Implementation status
The repository contains:
- An MBR/GPT partition-layout generator and host-side regression tests.
- An initial OpenOrbis `libSceUsbd` USB Mass Storage Bulk-Only Transport backend with SCSI READ CAPACITY, READ(10), WRITE(10) and SYNCHRONIZE CACHE commands.

**The USB backend is not yet hardware-validated and the complete formatter is not ready for use.** In particular, interface claiming, PS4 automounter interaction, transport reset/recovery, device identity selection, filesystem integration and package build still require implementation and testing. Do not connect valuable storage or use this code to format a drive until those steps are complete.

## Research references
- [OpenOrbis Usbd.h](https://github.com/OpenOrbis/OpenOrbis-PS4-Toolchain/blob/master/include/orbis/Usbd.h)
- [OpenOrbis USB system module definitions](https://github.com/OpenOrbis/OpenOrbis-PS4-Toolchain/blob/master/include/orbis/_types/sysmodule.h)
- [CTurt PS4 USB Mass Storage example](https://github.com/CTurt/PS4-SDK/blob/master/examples/usb/storage/source/main.c) — technical reference only; legacy SDK, not copied.
- [FatFs R0.16](http://elm-chan.org/fsw/ff/) — candidate filesystem formatter. exFAT requires a separate IP/licensing review.

## Data-loss warning
Formatting erases data on the selected USB drive. The final application must independently identify removable USB hardware, reject internal storage, verify device identity immediately before writing, and require explicit confirmation.

## License
Original project code: MIT. Third-party components added later must retain their own licenses and notices.
