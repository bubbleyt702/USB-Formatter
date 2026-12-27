# USB-Formatter

A native PlayStation 4 homebrew project for formatting removable USB storage, with a compact interface inspired by tools such as Rufus.

> **Development status: early development.** The repository contains a host-tested MBR/GPT partition-layout generator, an experimental USB Mass Storage transport, and a native Phase 2 diagnostic PKG build pipeline. The diagnostic app is not the finished formatter.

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
| USB Mass Storage BOT transport | Implemented; not hardware-validated |
| USB device enumeration | Implemented for compatible mass-storage interfaces; not hardware-validated |
| Explicit device selection | API added; GUI selector not implemented |
| USB identity query | USB descriptors, SCSI INQUIRY, and LUN identity added |
| Connection/identity re-check | Added before sector I/O; not hardware-validated |
| BOT reset and endpoint-halt recovery | Implemented; not hardware-validated |
| Automounter device matching and unmap request | Implemented in backend; PS4 runtime behavior not hardware-validated |
| Raw sector writes | Deliberately disabled until automounter coordination is verified |
| Multi-LUN support | Enumerates and selects LUNs 0–15 when reported; PS4 runtime validation pending |
| PS4 USB transport build/test | Backend compile workflow and native diagnostic PKG workflow added; console validation pending |
| FAT32 filesystem creation | Not implemented |
| exFAT filesystem creation | Not implemented |
| Rufus-inspired PS4 GUI | Not implemented |
| OpenOrbis diagnostic application build | Implemented in diagnostic workflow; CI verification pending |
| PS4 diagnostic PKG generation | Implemented in diagnostic workflow; CI verification pending |
| Real-device validation | Not completed |

### Existing source files

- `src/partition_layout.cpp` and `src/partition_layout.hpp` — build MBR/GPT partition metadata.
- `src/usb/msc_transport.cpp` and `src/usb/msc_transport.hpp` — initial OpenOrbis `libSceUsbd` USB Mass Storage Bulk-Only Transport (BOT) implementation. It enumerates compatible USB mass-storage interfaces and logical units, exposes an explicit device/LUN selection API, queries USB descriptors and SCSI INQUIRY identity, reads capacity with 16-byte-command fallback for large devices, uses 10- or 16-byte sector commands as needed, revalidates the selected device before sector I/O, and attempts BOT reset/endpoint-halt recovery after transport failures. The backend now enumerates and selects BOT logical units (LUNs 0–15 when reported by the device), supports READ CAPACITY(10) with READ CAPACITY(16) fallback, and selects READ(10)/READ(16) commands according to the requested LBA range. Sector writes have corresponding WRITE(10)/WRITE(16) command construction but remain hard-disabled.
- `tests/partition_layout_test.cpp` — host-side partition-layout regression tests.
- `tests/usb_identity_test.cpp` — host-side USB selection identity tests.
- `.github/workflows/ci.yml` — compiles and runs both host test programs on GitHub Actions.

The USB transport remains experimental. Device enumeration and selection are implemented in the backend, but there is no GUI yet. The backend now dynamically loads `libSceUsbStorage` and `libSceAutoMounterClient`, initializes both services, enumerates their device records, matches the selected USB device by VID/PID and serial number, rejects ambiguous matches, obtains the automounter-reported device path, and requests an unmap through `sceUsbStorageRequestUnmap`. The PS4 API declarations are resolved dynamically because the OpenOrbis SDK exposes untyped placeholders for these exports. The unmap path and ABI are based on public PS4 homebrew declarations and still require validation on the target console. `sceUsbdClaimInterface` alone is not treated as proof of exclusive access. Raw sector writes remain hard-disabled until the complete unmount-and-write sequence has been tested on real PS4 hardware. The host CI tests identity comparison and partition logic only. A separate OpenOrbis workflow compiles the PS4 USB transport against the SDK headers; that compile check does not exercise the automounter APIs or prove their runtime behavior.

## Native Phase 2 diagnostic PKG\n\nThe `USB-Formatter Native Diagnostic PKG` workflow builds a temporary native PS4 diagnostic application. It checks USB mass-storage enumeration, opens the first detected LUN, performs SCSI INQUIRY/capacity queries, and optionally requests an automounter unmount after explicit confirmation. It does not format drives or issue sector writes. The diagnostic log is written to `/data/usbformatter-diagnostics.log`. The PKG is not considered ready until the workflow succeeds and it is tested on a real console.\n\n## Build and run the current host tests

The current CI workflow uses a C++17 compiler. To run the host tests locally on a Linux system with GCC:

```bash
g++ -std=c++17 -Wall -Wextra -Werror -Isrc \
  src/partition_layout.cpp tests/partition_layout_test.cpp \
  -o partition_layout_test

./partition_layout_test

g++ -std=c++17 -Wall -Wextra -Werror -Isrc \
  tests/usb_identity_test.cpp -o usb_identity_test

./usb_identity_test
```

These tests cover partition layout and USB identity matching only. They do **not** exercise the PS4 USB transport or verify automounter coordination. The separate native diagnostic PKG is intended for those console checks; it does not create a filesystem or format drives.

## Development roadmap

Work is planned in the following order:

1. **Stabilize the partition engine** — improve GPT metadata and GUID handling, validate labels and boundaries, and expand regression tests.
2. **Complete USB device management** — enumeration, explicit selection, identity re-checks, and initial BOT recovery are implemented. Automounter device matching and unmap integration are implemented but not hardware-validated; additional SCSI command coverage and real-device validation remain outstanding.
3. **Implement filesystem formatting** — integrate a suitable FAT32 formatter and evaluate exFAT implementation and licensing requirements.
4. **Build the PS4 GUI** — create the Rufus-inspired device, partition, filesystem, label, cluster-size, confirmation, progress, and log interface.
5. **Integrate the PS4 application** — connect the GUI and formatting components using the OpenOrbis toolchain.
6. **Automate PKG creation** — add a dedicated GitHub Actions workflow and publish verified build artifacts.
7. **Validate on real hardware** — test supported USB devices and formatting results on a PS4 before describing the formatter as functional.

Existing working code should be reviewed and reused where appropriate. New components should have clear responsibilities, and tests should remain separate from application code.

## Safety and data-loss warning

**Formatting permanently destroys data on the selected drive. Do not use this project to format a drive containing important data.**

Before any real formatting feature is considered ready, it must:

- Enumerate only USB Mass Storage interfaces; the PS4 internal SATA storage is not exposed through this USB-device API.
- Refuse to operate on an ambiguous or changed device.
- Confirm the system automounter is not using the selected device, using a verified platform mechanism.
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
