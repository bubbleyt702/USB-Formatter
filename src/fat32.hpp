#pragma once

#include "partition_layout.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace usbformatter {

struct Fat32Request {
    std::uint64_t partition_start{0};
    std::uint64_t partition_sectors{0};
    std::uint32_t sector_size{512};
    std::uint32_t sectors_per_cluster{0}; // 0 selects automatically.
    std::string label;                    // Up to 11 of A-Z, 0-9, space, '_', '-'.
    std::uint32_t volume_id{0};
};

// Quick-format plan. The caller must first zero
// [zero_start, zero_start + zero_sectors), then apply writes in order.
struct Fat32Layout {
    bool ok{false};
    std::string error;
    std::uint64_t zero_start{0};
    std::uint64_t zero_sectors{0};
    std::vector<SectorWrite> writes; // Absolute device LBAs.
    std::uint32_t sectors_per_cluster{0};
    std::uint32_t fat_sectors{0};
    std::uint32_t cluster_count{0};
};

Fat32Layout build_fat32_volume(const Fat32Request& request);

} // namespace usbformatter
