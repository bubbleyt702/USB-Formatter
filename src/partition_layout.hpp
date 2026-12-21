#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace usbformatter {

enum class PartitionScheme { Mbr, Gpt };
enum class Filesystem { Fat32, ExFat };

struct PartitionRequest {
    PartitionScheme scheme{PartitionScheme::Mbr};
    Filesystem filesystem{Filesystem::Fat32};
    std::uint64_t total_sectors{0};
    std::uint32_t sector_size{512};
    std::uint64_t start_lba{2048};
    std::string label{"USB"};
};

struct SectorWrite {
    std::uint64_t lba{0};
    std::vector<std::uint8_t> bytes;
};

struct LayoutResult {
    bool ok{false};
    std::string error;
    std::vector<SectorWrite> writes;
    std::uint64_t partition_start{0};
    std::uint64_t partition_sectors{0};
};

LayoutResult build_partition_layout(const PartitionRequest& request);
std::uint32_t crc32(const std::uint8_t* data, std::size_t size);

} // namespace usbformatter
