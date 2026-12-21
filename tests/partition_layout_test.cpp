#include "partition_layout.hpp"

#include <cassert>
#include <cstdint>
#include <iostream>

using namespace usbformatter;

static std::uint32_t le32(const std::vector<std::uint8_t>& b, std::size_t o) {
    return static_cast<std::uint32_t>(b[o]) |
           (static_cast<std::uint32_t>(b[o + 1]) << 8) |
           (static_cast<std::uint32_t>(b[o + 2]) << 16) |
           (static_cast<std::uint32_t>(b[o + 3]) << 24);
}

int main() {
    PartitionRequest mbr;
    mbr.scheme = PartitionScheme::Mbr;
    mbr.total_sectors = 8'000'000;
    auto a = build_partition_layout(mbr);
    assert(a.ok && a.writes.size() == 1);
    assert(a.writes[0].lba == 0);
    assert(a.writes[0].bytes[510] == 0x55 && a.writes[0].bytes[511] == 0xaa);
    assert(le32(a.writes[0].bytes, 454) == 2048);

    mbr.filesystem = Filesystem::ExFat;
    auto ax = build_partition_layout(mbr);
    assert(ax.ok && ax.writes[0].bytes[450] == 0x07);

    PartitionRequest gpt;
    gpt.scheme = PartitionScheme::Gpt;
    gpt.total_sectors = 8'000'000;
    auto b = build_partition_layout(gpt);
    assert(b.ok && b.writes.size() == 5);
    assert(b.writes[1].lba == 1);
    assert(b.writes[1].bytes[0] == 'E' && b.writes[1].bytes[7] == 'T');
    assert(b.writes[2].lba == 2);
    assert(b.writes[4].lba == gpt.total_sectors - 1);

    PartitionRequest invalid;
    invalid.total_sectors = 100;
    assert(!build_partition_layout(invalid).ok);
    invalid.total_sectors = 8'000'000;
    invalid.sector_size = 1024;
    assert(!build_partition_layout(invalid).ok);

    std::cout << "partition layout tests passed\n";
    return 0;
}
