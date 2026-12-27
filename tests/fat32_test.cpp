#include "fat32.hpp"

#include <cstdio>
#include <cstdlib>

using namespace usbformatter;

#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)

static std::uint32_t le32(const std::vector<std::uint8_t>& b, std::size_t o) {
    return b[o] | (b[o + 1] << 8) | (b[o + 2] << 16) |
           (static_cast<std::uint32_t>(b[o + 3]) << 24);
}

// With an argument, also writes the volume image there for fsck.fat.
int main(int argc, char** argv) {
    for (std::uint32_t ss : {512u, 4096u}) {
        for (std::uint64_t mib : {512ull, 4096ull, 15000ull, 30000ull, 128000ull}) {
            Fat32Request q;
            q.partition_start = 2048;
            q.sector_size = ss;
            q.partition_sectors = mib * 1024 * 1024 / ss;
            q.label = "usb";
            const auto r = build_fat32_volume(q);
            CHECK(r.ok);
            CHECK(r.cluster_count >= 65525);
            CHECK((r.cluster_count + 2ull) * 4 <= std::uint64_t{r.fat_sectors} * ss);
            CHECK(32 + 2ull * r.fat_sectors +
                  std::uint64_t{r.cluster_count} * r.sectors_per_cluster <= q.partition_sectors);
            const auto& boot = r.writes.back();
            CHECK(boot.lba == 2048);
            CHECK(boot.bytes[510] == 0x55 && boot.bytes[511] == 0xaa);
            CHECK(le32(boot.bytes, 36) == r.fat_sectors);
            for (const auto& w : r.writes) {
                CHECK(w.bytes.size() == ss);
                CHECK(w.lba >= r.zero_start && w.lba < r.zero_start + r.zero_sectors);
            }
        }
    }
    Fat32Request q;
    q.partition_start = 2048;
    q.partition_sectors = 1048576;
    q.label = "bad.label";
    CHECK(!build_fat32_volume(q).ok);
    q.label = "TWELVECHARSX";
    CHECK(!build_fat32_volume(q).ok);
    q.label = "";
    q.sectors_per_cluster = 3;
    CHECK(!build_fat32_volume(q).ok);
    q.sectors_per_cluster = 64; // Too few clusters on 512 MiB.
    CHECK(!build_fat32_volume(q).ok);
    q.sectors_per_cluster = 0;
    q.partition_sectors = 1000;
    CHECK(!build_fat32_volume(q).ok);
    q.partition_sectors = 0x100000000ull;
    CHECK(!build_fat32_volume(q).ok);

    if (argc > 1) {
        q.partition_sectors = 1048576;
        q.label = "TESTUSB";
        const auto r = build_fat32_volume(q);
        CHECK(r.ok);
        std::FILE* f = std::fopen(argv[1], "wb");
        CHECK(f);
        for (const auto& w : r.writes) {
            CHECK(std::fseek(f, static_cast<long>((w.lba - 2048) * 512), SEEK_SET) == 0);
            CHECK(std::fwrite(w.bytes.data(), 1, w.bytes.size(), f) == w.bytes.size());
        }
        CHECK(std::fseek(f, static_cast<long>(q.partition_sectors * 512 - 1), SEEK_SET) == 0);
        CHECK(std::fputc(0, f) == 0);
        std::fclose(f);
    }
    std::puts("FAT32 tests passed");
    return 0;
}
