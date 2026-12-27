#include "fat32.hpp"

#include <cstring>
#include <utility>

namespace usbformatter {
namespace {

constexpr std::uint32_t kReservedSectors = 32;
constexpr std::uint32_t kFatCount = 2;
constexpr std::uint32_t kMinClusters = 65525;
constexpr std::uint32_t kMaxClusters = 0x0ffffff5;
constexpr std::uint32_t kEndOfChain = 0x0fffffff;

void put16(std::vector<std::uint8_t>& b, std::size_t o, std::uint32_t v) {
    b[o] = static_cast<std::uint8_t>(v);
    b[o + 1] = static_cast<std::uint8_t>(v >> 8);
}
void put32(std::vector<std::uint8_t>& b, std::size_t o, std::uint32_t v) {
    put16(b, o, v);
    put16(b, o + 2, v >> 16);
}

Fat32Layout fail(const char* message) {
    Fat32Layout r;
    r.error = message;
    return r;
}

bool make_label(const std::string& in, char (&out)[11]) {
    std::memset(out, ' ', sizeof(out));
    if (in.size() > sizeof(out) || (!in.empty() && in[0] == ' ')) return false;
    for (std::size_t i = 0; i < in.size(); ++i) {
        char c = in[i];
        if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
        const bool valid = (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                           c == ' ' || c == '_' || c == '-';
        if (!valid) return false;
        out[i] = c;
    }
    return true;
}

std::uint32_t default_cluster_bytes(std::uint64_t volume_bytes) {
    constexpr std::uint64_t mib = 1024ull * 1024;
    constexpr std::uint64_t gib = 1024 * mib;
    if (volume_bytes <= 260 * mib) return 512;
    if (volume_bytes <= 8 * gib) return 4096;
    if (volume_bytes <= 16 * gib) return 8192;
    if (volume_bytes <= 32 * gib) return 16384;
    return 32768;
}

} // namespace

Fat32Layout build_fat32_volume(const Fat32Request& q) {
    if (q.sector_size != 512 && q.sector_size != 4096)
        return fail("Only 512-byte and 4096-byte logical sectors are supported.");
    if (q.partition_start == 0 || q.partition_start > 0xffffffffull)
        return fail("FAT32 cannot represent this partition start.");
    if (q.partition_sectors > 0xffffffffull)
        return fail("The partition is too large for FAT32.");

    std::uint32_t spc = q.sectors_per_cluster;
    if (spc == 0) {
        const std::uint32_t bytes =
            default_cluster_bytes(q.partition_sectors * q.sector_size);
        spc = bytes < q.sector_size ? 1 : bytes / q.sector_size;
    }
    if ((spc & (spc - 1)) != 0 || spc > 32768 / q.sector_size)
        return fail("Unsupported cluster size.");

    char label[11];
    if (!make_label(q.label, label))
        return fail("FAT32 labels allow up to 11 of A-Z, 0-9, space, '_' and '-'.");

    // Grow the FAT until it covers every cluster left in the data area.
    std::uint64_t fat_sectors = 1;
    std::uint64_t clusters = 0;
    for (;;) {
        const std::uint64_t overhead = kReservedSectors + kFatCount * fat_sectors;
        if (q.partition_sectors <= overhead)
            return fail("The partition is too small for FAT32.");
        clusters = (q.partition_sectors - overhead) / spc;
        const std::uint64_t needed =
            ((clusters + 2) * 4 + q.sector_size - 1) / q.sector_size;
        if (needed <= fat_sectors) break;
        fat_sectors = needed;
    }
    if (clusters < kMinClusters)
        return fail("Too few clusters for FAT32; use a smaller cluster size or a larger partition.");
    if (clusters > kMaxClusters)
        return fail("Too many clusters for FAT32; use a larger cluster size.");

    std::vector<std::uint8_t> boot(q.sector_size, 0);
    boot[0] = 0xeb; boot[1] = 0x58; boot[2] = 0x90;
    std::memcpy(boot.data() + 3, "MSWIN4.1", 8);
    put16(boot, 11, q.sector_size);
    boot[13] = static_cast<std::uint8_t>(spc);
    put16(boot, 14, kReservedSectors);
    boot[16] = kFatCount;
    boot[21] = 0xf8;
    put16(boot, 24, 63);
    put16(boot, 26, 255);
    put32(boot, 28, static_cast<std::uint32_t>(q.partition_start));
    put32(boot, 32, static_cast<std::uint32_t>(q.partition_sectors));
    put32(boot, 36, static_cast<std::uint32_t>(fat_sectors));
    put32(boot, 44, 2); // Root directory cluster.
    put16(boot, 48, 1); // FSInfo sector.
    put16(boot, 50, 6); // Backup boot sector.
    boot[64] = 0x80;
    boot[66] = 0x29;
    put32(boot, 67, q.volume_id);
    std::memcpy(boot.data() + 71, q.label.empty() ? "NO NAME    " : label, 11);
    std::memcpy(boot.data() + 82, "FAT32   ", 8);
    boot[510] = 0x55; boot[511] = 0xaa;

    std::vector<std::uint8_t> info(q.sector_size, 0);
    put32(info, 0, 0x41615252);
    put32(info, 484, 0x61417272);
    put32(info, 488, static_cast<std::uint32_t>(clusters - 1)); // Free clusters.
    put32(info, 492, 3);                                        // Next free.
    put32(info, 508, 0xaa550000);

    std::vector<std::uint8_t> third(q.sector_size, 0);
    third[510] = 0x55; third[511] = 0xaa;

    std::vector<std::uint8_t> fat(q.sector_size, 0);
    put32(fat, 0, 0x0ffffff8);
    put32(fat, 4, kEndOfChain);
    put32(fat, 8, kEndOfChain); // Root directory chain.

    Fat32Layout out;
    out.ok = true;
    out.sectors_per_cluster = spc;
    out.fat_sectors = static_cast<std::uint32_t>(fat_sectors);
    out.cluster_count = static_cast<std::uint32_t>(clusters);

    const std::uint64_t base = q.partition_start;
    const std::uint64_t fat_start = base + kReservedSectors;
    const std::uint64_t root = fat_start + kFatCount * fat_sectors;
    out.zero_start = base;
    out.zero_sectors = root + spc - base;

    for (std::uint32_t i = 0; i < kFatCount; ++i)
        out.writes.push_back({fat_start + i * fat_sectors, fat});
    if (!q.label.empty()) {
        std::vector<std::uint8_t> dir(q.sector_size, 0);
        std::memcpy(dir.data(), label, 11);
        dir[11] = 0x08; // Volume label attribute.
        out.writes.push_back({root, std::move(dir)});
    }
    // Backup copies first and the primary boot sector last, so an interrupted
    // format does not leave a volume that looks complete.
    out.writes.push_back({base + 7, info});
    out.writes.push_back({base + 8, third});
    out.writes.push_back({base + 6, boot});
    out.writes.push_back({base + 1, std::move(info)});
    out.writes.push_back({base + 2, std::move(third)});
    out.writes.push_back({base, std::move(boot)});
    return out;
}

} // namespace usbformatter
