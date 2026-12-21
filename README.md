# USB Formatter for PS4

A native PlayStation 4 homebrew USB formatter with a simple Rufus-inspired interface.

## Planned v0.1
- Removable USB mass-storage selection and capacity display
- MBR or GPT partition table
- FAT32 or exFAT filesystem
- Volume label, cluster-size selection and quick-format option
- Progress reporting, clear errors and explicit destructive confirmation

## Current status

The repository now contains the first tested-independent component: a platform-neutral MBR/GPT partition-layout generator and host-side regression tests. **This is not yet a complete formatter or an installable PS4 PKG.** The PS4 USB transport, safe device-ownership handling and FAT32/exFAT formatting backend still need implementation and real-console verification.

This distinction matters on PS4: public research documents direct USB access through `libSceUsbd`, but userland raw block-device access and mounting are restricted. The old CTurt example demonstrates USB Mass Storage Bulk-Only Transport and sector reading using a legacy SDK, not a ready-made OpenOrbis formatter. We must port and verify the transport rather than assume Linux device paths or shell utilities work.

## References
- [CTurt PS4 USB storage example](https://github.com/CTurt/PS4-SDK/tree/master/examples/usb/storage)
- [PS4 userland USB access research](https://cturt.github.io/ps4-2.html)
- [PS4 USB device identifiers](https://www.psdevwiki.com/ps4/Devices)
- [OpenOrbis PS4 Toolchain](https://github.com/OpenOrbis/OpenOrbis-PS4-Toolchain)

## Layout
- `src/partition_layout.hpp/.cpp`: deterministic MBR/GPT sector layout generator.
- `tests/partition_layout_test.cpp`: host regression tests.
- `.github/workflows/ci.yml`: automated host tests.

## Run tests
Requires a C++17 compiler:
```sh
g++ -std=c++17 -Wall -Wextra -Werror -Isrc src/partition_layout.cpp tests/partition_layout_test.cpp -o partition_layout_test
./partition_layout_test
```

## Data-loss warning
Formatting erases data on the selected USB drive. The final application must independently identify removable USB hardware, reject internal storage, verify device capacity and identity immediately before writing, and require explicit confirmation.

## License
Original project code: MIT. Any third-party components added later must retain their own licenses and notices.
