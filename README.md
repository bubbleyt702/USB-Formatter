# USB-Formatter

A native PlayStation 4 homebrew project for formatting removable USB storage, with a compact interface inspired by tools such as Rufus.

> **Development status: early development.** The repository currently contains a host-tested MBR/GPT partition-layout generator and an initial USB Mass Storage transport implementation. It is **not yet a complete formatter**, and no usable PS4 PKG is available yet.

## Project goals

The intended v0.1 release aims to provide:

- Detection and selection of removable USB mass-storage devices.
- Device details, including capacity and USB identification.
- MBR and GPT partition-table options.
- FAT32 and exFAT formatting, subject to implementation and licensing review.
- Editable volume label and supported cluster-size options.
- Quick-format option.
- Formatting progress, operation log, and useful error messages.
- An explicit confirmation step before any destructive operation.
- A native PS4 interface with controller, keyboard, and mouse navigation.
- An automated build that produces a downloadable PS4 `.pkg`.

These are project goals, not claims that the features are already implemented.

## Current implementation

| Component | Current state |
|---|---|
| MBR/GPT layout generator | Implemented; host tests exist |
| Partition-layout CI | Implemented |
| USB Mass Storage BOT transport | Initial implementation; not hardware-validated |
| USB identity query | USB descriptors and SCSI INQUIRY added; not hardware-validated |
| Connection/identity re-check | Added before sector I/O; not hardware-validated |
| Multi-device enumeration and selection | Not implemented |
| FAT32 filesystem creation | Not implemented |
| exFAT filesystem creation | Not implemented |
| Rufus-inspired PS4 GUI | Not implemented |
| OpenOrbis application build | Not implemented |
| PS4 PKG generation | Not implemented |
| Real-device validation | Not completed |

### Existing source files

- `src/partition_layout.cpp` and `src/partition_layout.hpp` — build MBR/GPT partition metadata.
- `src/usb/msc_transport.cpp` and `src/usb/msc_transport.hpp` — initial OpenOrbis `libSceUsbd` USB Mass Storage Bulk-Only Transport (BOT) implementation. It queries USB manufacturer/product/serial descriptors and SCSI INQUIRY identity, reads capacity, and checks the open device identity before sector I/O. The current API still opens the first compatible mass-storage interface; user-selectable multi-device enumeration is not implemented.
- `tests/partition_layout_test.cpp` — host-side partition-layout regression tests.
- `.github/workflows/ci.yml` — compiles and runs the host tests on GitHub Actions.

The USB transport code is an early implementation. It currently opens the first compatible USB Mass Storage interface rather than presenting a selectable device list. Multi-device enumeration, PS4 automounter coordination, complete BOT reset/clear-halt recovery, and real-device behavior still need investigation and validation. The current GitHub Actions workflow tests only the partition engine; it does not compile the PS4 USB transport.

## Build and run the current host tests

The current CI workflow uses a C++17 compiler. To run the same test locally on a Linux system with GCC:

```bash
g++ -std=c++17 -Wall -Wextra -Werror -Isrc \
  src/partition_layout.cpp tests/partition_layout_test.cpp \
  -o partition_layout_test

./partition_layout_test
```

This command tests only the partition-layout code. It does **not** build the PS4 application, test USB hardware, create a filesystem, or produce a PKG.

## Development roadmap

Work is planned in the following order:

1. **Stabilize the partition engine** — improve GPT metadata and GUID handling, validate labels and boundaries, and expand regression tests.
2. **Complete USB device management** — enumerate and identify removable devices, support explicit device selection, handle disconnects and transport errors, and protect internal storage.
3. **Implement filesystem formatting** — integrate a suitable FAT32 formatter and evaluate exFAT implementation and licensing requirements.
4. **Build the PS4 GUI** — create the Rufus-inspired device, partition, filesystem, label, cluster-size, confirmation, progress, and log interface.
5. **Integrate the PS4 application** — connect the GUI and formatting components using the OpenOrbis toolchain.
6. **Automate PKG creation** — add a dedicated GitHub Actions workflow and publish verified build artifacts.
7. **Validate on real hardware** — test supported USB devices and formatting results on a PS4 before describing the formatter as functional.

Existing working code should be reviewed and reused where appropriate. New components should have clear responsibilities, and tests should remain separate from application code.

## Safety and data-loss warning

**Formatting permanently destroys data on the selected drive. Do not use this project to format a drive containing important data.**

Before any real formatting feature is considered ready, it must:

- Identify the selected removable USB device reliably.
- Refuse to operate on internal PS4 storage or an ambiguous device.
- Re-check the selected device identity immediately before writing.
- Require explicit user confirmation that names the target device.
- Handle write failures and disconnection safely.
- Verify the resulting partition table and filesystem.

The current project has not completed these safety requirements. Treat it as development software only.

## Technical references

- [OpenOrbis PS4 Toolchain — Usbd.h](https://github.com/OpenOrbis/OpenOrbis-PS4-Toolchain/blob/master/include/orbis/Usbd.h)
- [OpenOrbis PS4 Toolchain — system module definitions](https://github.com/OpenOrbis/OpenOrbis-PS4-Toolchain/blob/master/include/orbis/_types/sysmodule.h)
- [CTurt PS4 USB Mass Storage example](https://github.com/CTurt/PS4-SDK/blob/master/examples/usb/storage/source/main.c) — consulted as a technical reference; legacy SDK code is not copied into this project.
- [FatFs](http://elm-chan.org/fsw/ff/) — candidate FAT filesystem library. Any dependency added to the project must retain its license and notices. exFAT support requires a separate implementation and licensing review.

## Contributing

Changes should be focused and tested. Preserve existing working functionality, document new dependencies and their licenses, and do not describe untested PS4 behavior as supported.

## License

Original project code is licensed under the [MIT License](LICENSE). Third-party components retain their own licenses and copyright notices.
