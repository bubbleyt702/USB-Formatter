#include "partition_layout.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <limits>
#include <random>
#include <utility>

namespace usbformatter {
namespace {

void put16(std::vector<std::uint8_t>& b, std::size_t o, std::uint16_t v) {
    b[o] = static_cast<std::uint8_t>(v);
    b[o + 1] = static_cast<std::uint8_t>(v >> 8);
}
void put32(std::vector<std::uint8_t>& b, std::size_t o, std::uint32_t v) {
    for (unsigned i = 0; i < 4; ++i) b[o + i] = static_cast<std::uint8_t>(v >> (8 * i));
}
void put64(std::vector<std::uint8_t>& b, std::size_t o, std::uint64_t v) {
    for (unsigned i = 0; i < 8; ++i) b[o + i] = static_cast<std::uint8_t>(v >> (8 * i));
}
void put_guid(std::vector<std::uint8_t>& b, std::size_t o,
              const std::array<std::uint8_t, 16>& g) {
    std::copy(g.begin(), g.end(), b.begin() + static_cast<std::ptrdiff_t>(o));
}

constexpr std::array<std::uint8_t, 16> kMicrosoftBasicDataGuid{
    0xa2,0xa0,0xd0,0xeb,0xe5,0xb9,0x33,0x44,
    0x87,0xc0,0x68,0xb6,0xb7,0x26,0x99,0xc7
};

std::array<std::uint8_t, 16> make_guid() {
    std::array<std::uint8_t, 16> g{};
    std::random_device rd;
    for (auto& byte : g) byte = static_cast<std::uint8_t>(rd());
    // RFC 4122 version 4 and variant bits, before GPT mixed-endian encoding.
    g[6] = static_cast<std::uint8_t>((g[6] & 0x0f) | 0x40);
    g[8] = static_cast<std::uint8_t>((g[8] & 0x3f) | 0x80);
    std::swap(g[0], g[3]); std::swap(g[1], g[2]); std::swap(g[4], g[5]);
    return g;
}

bool append_utf16_label(const std::string& utf8, std::vector<std::uint8_t>& entries) {
    std::size_t i = 0, units = 0;
    while (i < utf8.size()) {
        const auto c0 = static_cast<std::uint8_t>(utf8[i]);
        std::uint32_t cp = 0;
        std::size_t count = 0;
        if (c0 <= 0x7f) { cp = c0; count = 1; }
        else if (c0 >= 0xc2 && c0 <= 0xdf) { cp = c0 & 0x1f; count = 2; }
        else if (c0 >= 0xe0 && c0 <= 0xef) { cp = c0 & 0x0f; count = 3; }
        else if (c0 >= 0xf0 && c0 <= 0xf4) { cp = c0 & 0x07; count = 4; }
        else return false;
        if (i + count > utf8.size()) return false;
        for (std::size_t j = 1; j < count; ++j) {
            const auto cx = static_cast<std::uint8_t>(utf8[i + j]);
            if ((cx & 0xc0) != 0x80) return false;
            cp = (cp << 6) | (cx & 0x3f);
        }
        if ((count == 2 && cp < 0x80) || (count == 3 && cp < 0x800) ||
            (count == 4 && cp < 0x10000) || cp > 0x10ffff ||
            (cp >= 0xd800 && cp <= 0xdfff)) return false;
        const std::size_t needed = cp <= 0xffff ? 1 : 2;
        if (units + needed > 36) return false;
        if (needed == 1) {
            put16(entries, 56 + units * 2, static_cast<std::uint16_t>(cp));
            ++units;
        } else {
            cp -= 0x10000;
            put16(entries, 56 + units * 2, static_cast<std::uint16_t>(0xd800 + (cp >> 10)));
            put16(entries, 56 + (units + 1) * 2, static_cast<std::uint16_t>(0xdc00 + (cp & 0x3ff)));
            units += 2;
        }
        i += count;
    }
    return true;
}

LayoutResult fail(const char* message) {
    LayoutResult r;
    r.error = message;
    return r;
}

} // namespace

std::uint32_t crc32(const std::uint8_t* data, std::size_t size) {
    std::uint32_t crc = 0xffffffffu;
    for (std::size_t i = 0; i < size; ++i) {
        crc ^= data[i];
        for (unsigned bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

LayoutResult build_partition_layout(const PartitionRequest& q) {
    if (q.sector_size != 512 && q.sector_size != 4096)
        return fail("Only 512-byte and 4096-byte logical sectors are supported.");
    if (q.total_sectors < 4096)
        return fail("The device is too small for a supported partition layout.");
    LayoutResult out;
    if (q.scheme == PartitionScheme::Mbr) {
        if (q.start_lba < 1 || q.start_lba >= q.total_sectors - 1)
            return fail("Invalid partition start LBA.");
        const std::uint64_t end_lba = q.total_sectors - 2;
        const std::uint64_t sectors = end_lba - q.start_lba + 1;
        if (q.start_lba > std::numeric_limits<std::uint32_t>::max() ||
            sectors > std::numeric_limits<std::uint32_t>::max())
            return fail("MBR cannot represent this device layout; choose GPT.");

        std::vector<std::uint8_t> mbr(q.sector_size, 0);
        const std::size_t p = 446;
        mbr[p] = 0x00;
        mbr[p + 1] = 0x00; mbr[p + 2] = 0x02; mbr[p + 3] = 0x00;
        mbr[p + 4] = q.filesystem == Filesystem::ExFat ? 0x07 : 0x0c;
        mbr[p + 5] = 0xff; mbr[p + 6] = 0xff; mbr[p + 7] = 0xff;
        put32(mbr, p + 8, static_cast<std::uint32_t>(q.start_lba));
        put32(mbr, p + 12, static_cast<std::uint32_t>(sectors));
        mbr[510] = 0x55; mbr[511] = 0xaa;
        out.ok = true;
        out.partition_start = q.start_lba;
        out.partition_sectors = sectors;
        out.writes.push_back({0, std::move(mbr)});
        return out;
    }

    if (q.scheme != PartitionScheme::Gpt)
        return fail("Unsupported partition scheme.");

    constexpr std::uint32_t entry_count = 128;
    constexpr std::uint32_t entry_size = 128;
    constexpr std::size_t entries_bytes = entry_count * entry_size;
    const std::uint64_t entries_sectors =
        (entries_bytes + q.sector_size - 1) / q.sector_size;
    const std::uint64_t primary_entries_lba = 2;
    const std::uint64_t backup_header_lba = q.total_sectors - 1;
    if (q.total_sectors <= entries_sectors + 2)
        return fail("The device is too small for GPT metadata.");
    const std::uint64_t backup_entries_lba = backup_header_lba - entries_sectors;
    const std::uint64_t first_usable = 2 + entries_sectors;
    const std::uint64_t last_usable = backup_entries_lba - 1;
    if (q.start_lba < first_usable || q.start_lba > last_usable)
        return fail("Invalid partition start LBA or GPT metadata overlap.");
    const std::uint64_t end_lba = last_usable;

    std::vector<std::uint8_t> entries(entries_sectors * q.sector_size, 0);
    put_guid(entries, 0, kMicrosoftBasicDataGuid);
    put_guid(entries, 16, make_guid());
    put64(entries, 32, q.start_lba);
    put64(entries, 40, end_lba);
    put64(entries, 48, 0);
    if (!append_utf16_label(q.label, entries))
        return fail("The GPT volume label must be valid UTF-8 and no longer than 36 UTF-16 code units.");

    const std::uint32_t entries_crc = crc32(entries.data(), entries_bytes);
    const auto disk_guid = make_guid();
    auto make_header = [&](std::uint64_t current, std::uint64_t backup,
                           std::uint64_t entries_lba) {
        std::vector<std::uint8_t> h(q.sector_size, 0);
        std::memcpy(h.data(), "EFI PART", 8);
        put32(h, 8, 0x00010000);
        put32(h, 12, 92);
        put64(h, 24, current);
        put64(h, 32, backup);
        put64(h, 40, first_usable);
        put64(h, 48, last_usable);
        put_guid(h, 56, disk_guid);
        put64(h, 72, entries_lba);
        put32(h, 80, entry_count);
        put32(h, 84, entry_size);
        put32(h, 88, entries_crc);
        put32(h, 16, crc32(h.data(), 92));
        return h;
    };

    std::vector<std::uint8_t> protective(q.sector_size, 0);
    protective[446] = 0x00;
    protective[447] = 0x00; protective[448] = 0x02; protective[449] = 0x00;
    protective[450] = 0xee;
    protective[451] = 0xff; protective[452] = 0xff; protective[453] = 0xff;
    put32(protective, 454, 1);
    put32(protective, 458, static_cast<std::uint32_t>(
        std::min<std::uint64_t>(q.total_sectors - 1, 0xffffffffu)));
    protective[510] = 0x55; protective[511] = 0xaa;

    out.ok = true;
    out.partition_start = q.start_lba;
    out.partition_sectors = end_lba - q.start_lba + 1;
    out.writes.push_back({0, std::move(protective)});
    out.writes.push_back({1, make_header(1, backup_header_lba, primary_entries_lba)});
    out.writes.push_back({primary_entries_lba, entries});
    out.writes.push_back({backup_entries_lba, entries});
    out.writes.push_back({backup_header_lba,
                          make_header(backup_header_lba, 1, backup_entries_lba)});
    return out;
}

} // namespace usbformatter
