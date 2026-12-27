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

static std::uint64_t le64(const std::vector<std::uint8_t>& b, std::size_t o) {
    std::uint64_t value = 0;
    for (unsigned i = 0; i < 8; ++i)
        value |= static_cast<std::uint64_t>(b[o + i]) << (i * 8);
    return value;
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
    assert(b.writes[2].bytes[56] == 'U' && b.writes[2].bytes[58] == 'S');
    assert(b.writes[2].bytes[60] == 'B');
    assert(le64(b.writes[1].bytes, 40) == b.writes[3].lba - 1);
    assert(le32(b.writes[1].bytes, 88) ==
           crc32(b.writes[2].bytes.data(), 128 * 128));
    auto header = b.writes[1].bytes;
    header[16] = header[17] = header[18] = header[19] = 0;
    assert(le32(b.writes[1].bytes, 16) == crc32(header.data(), 92));

    auto b2 = build_partition_layout(gpt);
    assert(b2.ok);
    bool guid_differs = false;
    for (std::size_t i = 0; i < 16; ++i)
        guid_differs = guid_differs || b.writes[1].bytes[56 + i] != b2.writes[1].bytes[56 + i];
    assert(guid_differs);

    PartitionRequest gpt4k = gpt;
    gpt4k.sector_size = 4096;
    auto c = build_partition_layout(gpt4k);
    assert(c.ok && c.writes.size() == 5);
    assert(c.writes[3].lba == gpt4k.total_sectors - 5);
    assert(le64(c.writes[1].bytes, 40) == gpt4k.total_sectors - 6);

    PartitionRequest invalid;
    invalid.total_sectors = 100;
    assert(!build_partition_layout(invalid).ok);
    invalid.total_sectors = 8'000'000;
    invalid.sector_size = 1024;
    assert(!build_partition_layout(invalid).ok);
    invalid.scheme = PartitionScheme::Gpt;
    invalid.sector_size = 512;
    invalid.start_lba = 33;
    assert(!build_partition_layout(invalid).ok);
    invalid.start_lba = 2048;
    invalid.label = std::string("bad\\xff", 4);
    assert(!build_partition_layout(invalid).ok);

    std::cout << "partition layout tests passed\n";
    return 0;
}
