#define _POSIX_C_SOURCE 200809L
#include <time.h>

extern "C" int nanosleep(const struct timespec*, struct timespec*);

#include "msc_transport.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <limits>
#include <memory>
#include <utility>

#include <orbis/Usbd.h>
#include <orbis/Sysmodule.h>
#include <orbis/libkernel.h>

namespace usbformatter {
namespace {
constexpr std::uint8_t kMassStorageClass = 0x08;
constexpr std::uint8_t kScsiTransparent = 0x06;
constexpr std::uint8_t kBulkOnlyProtocol = 0x50;
constexpr std::uint8_t kGetMaxLun = 0xFE;
constexpr std::uint8_t kRequestTypeClassInterfaceIn = 0xA1;
constexpr std::uint32_t kCbwSignature = 0x43425355;
constexpr std::uint32_t kCswSignature = 0x53425355;
constexpr std::size_t kCbwSize = 31;
constexpr std::size_t kCswSize = 13;
constexpr std::uint8_t kIn = 0x80;
constexpr std::uint8_t kOut = 0x00;

// OpenOrbis exposes endpoint as an opaque pointer in its libusb compatibility
// header. This mirrors the standard libusb endpoint descriptor ABI.
struct UsbEndpointDescriptor {
    std::uint8_t bLength;
    std::uint8_t bDescriptorType;
    std::uint8_t bEndpointAddress;
    std::uint8_t bmAttributes;
    std::uint16_t wMaxPacketSize;
    std::uint8_t bInterval;
    std::uint8_t bRefresh;
    std::uint8_t bSynchAddress;
    const unsigned char* extra;
    int extra_length;
};

// Fail closed: raw writes stay disabled until PS4 automounter ownership is verified.
constexpr bool kRawSectorWritesEnabled = false;

std::uint32_t read_be32(const std::uint8_t* p) {
    return (static_cast<std::uint32_t>(p[0]) << 24) |
           (static_cast<std::uint32_t>(p[1]) << 16) |
           (static_cast<std::uint32_t>(p[2]) << 8) | p[3];
}
std::uint64_t read_be64(const std::uint8_t* p) {
    return (static_cast<std::uint64_t>(read_be32(p)) << 32) |
           read_be32(p + 4);
}
void write_be64(std::uint8_t* p, std::uint64_t value) {
    for (int i = 7; i >= 0; --i) {
        p[i] = static_cast<std::uint8_t>(value);
        value >>= 8;
    }
}
void write_le32(std::uint8_t* p, std::uint32_t v) {
    p[0] = static_cast<std::uint8_t>(v);
    p[1] = static_cast<std::uint8_t>(v >> 8);
    p[2] = static_cast<std::uint8_t>(v >> 16);
    p[3] = static_cast<std::uint8_t>(v >> 24);
}
std::uint32_t read_le32(const std::uint8_t* p) {
    return static_cast<std::uint32_t>(p[0]) |
           (static_cast<std::uint32_t>(p[1]) << 8) |
           (static_cast<std::uint32_t>(p[2]) << 16) |
           (static_cast<std::uint32_t>(p[3]) << 24);
}
std::string read_usb_string(libusb_device_handle* handle, std::uint8_t index) {
    if (!handle || index == 0) return {};
    std::array<unsigned char, 256> buffer{};
    const int length = sceUsbdGetStringDescriptorAscii(
        handle, index, 0x0409, buffer.data(), static_cast<int>(buffer.size()));
    if (length <= 0) return {};
    return std::string(reinterpret_cast<const char*>(buffer.data()),
                       static_cast<std::size_t>(length));
}

// PS4 storage-service ABI declarations. OpenOrbis currently ships these
// exports as untyped placeholders, so resolve them dynamically.
struct SceUsbStorageDeviceInfo {
    std::uint64_t totalSpace;
    std::uint64_t availableSpace;
    std::uint16_t vendorId;
    std::uint16_t productId;
    std::uint16_t bcdDevice;
    char manufacturer[256];
    std::uint64_t manufacturerLength;
    char product[256];
    std::uint64_t productLength;
    char serialNumber[256];
    std::uint64_t serialNumberLength;
    std::uint64_t additionalFeatures;
    std::uint64_t capacity;
};
struct SceAutoMounterClientUsbDeviceInfo {
    std::uint64_t totalSpace;
    std::uint64_t availableSpace;
    std::uint16_t vendorId;
    std::uint16_t productId;
    std::uint16_t bcdDevice;
    char manufacturer[256];
    std::uint64_t manufacturerLength;
    char product[256];
    std::uint64_t productLength;
    char serialNumber[256];
    std::uint64_t serialNumberLength;
    std::uint64_t additionalFeatures;
    std::uint64_t capacity;
    char deviceFilePath[64];
    std::uint64_t encryptDeviceNgCapability;
    std::uint32_t encryptDeviceFormat;
    std::uint32_t encryptDeviceStatus;
    char encryptDeviceFilePath[64];
    std::uint64_t encryptDeviceId;
    std::uint32_t fsFormatType;
    std::uint32_t fsMountStatus;
};
using UsbStorageInit = int (*)(void*);
using UsbStorageGetDeviceList = int (*)(std::uint32_t*, std::int32_t*);
using UsbStorageGetDeviceInfo = int (*)(std::uint32_t, SceUsbStorageDeviceInfo*);
using UsbStorageRequestUnmap = int (*)(std::uint32_t, const char*, const void*, std::size_t);
using AutoMounterInit = int (*)(std::uint64_t*);
using AutoMounterGetUsbDeviceList = int (*)(char (*)[64], int*);
using AutoMounterGetUsbDeviceInfo = int (*)(const char*, SceAutoMounterClientUsbDeviceInfo*);

struct UsbStorageApi {
    std::int32_t module_handle{-1};
    UsbStorageInit init{nullptr};
    UsbStorageGetDeviceList get_device_list{nullptr};
    UsbStorageGetDeviceInfo get_device_info{nullptr};
    UsbStorageRequestUnmap request_unmap{nullptr};
};
struct AutoMounterApi {
    std::int32_t module_handle{-1};
    AutoMounterInit init{nullptr};
    AutoMounterGetUsbDeviceList get_device_list{nullptr};
    AutoMounterGetUsbDeviceInfo get_device_info{nullptr};
};

bool resolve_symbol(std::int32_t handle, const char* name, void** output,
                    std::string& error) {
    *output = nullptr;
    if (sceKernelDlsym(handle, name, output) < 0 || !*output) {
        error = std::string("Could not resolve PS4 system API: ") + name;
        return false;
    }
    return true;
}

bool load_usb_storage_api(UsbStorageApi& api, std::string& error) {
    if (api.get_device_list && api.get_device_info && api.request_unmap) return true;
    const auto handle = sceKernelLoadStartModule(
        "libSceUsbStorage.sprx", 0, nullptr, 0, nullptr, nullptr);
    if (static_cast<std::int32_t>(handle) < 0) {
        error = "Could not load libSceUsbStorage.";
        return false;
    }
    api.module_handle = static_cast<std::int32_t>(handle);
    void* symbol = nullptr;
    if (!resolve_symbol(api.module_handle, "sceUsbStorageInit", &symbol, error)) return false;
    api.init = reinterpret_cast<UsbStorageInit>(symbol);
    if (!resolve_symbol(api.module_handle, "sceUsbStorageGetDeviceList", &symbol, error)) return false;
    api.get_device_list = reinterpret_cast<UsbStorageGetDeviceList>(symbol);
    if (!resolve_symbol(api.module_handle, "sceUsbStorageGetDeviceInfo", &symbol, error)) return false;
    api.get_device_info = reinterpret_cast<UsbStorageGetDeviceInfo>(symbol);
    if (!resolve_symbol(api.module_handle, "sceUsbStorageRequestUnmap", &symbol, error)) return false;
    api.request_unmap = reinterpret_cast<UsbStorageRequestUnmap>(symbol);
    return true;
}

bool load_automounter_api(AutoMounterApi& api, std::string& error) {
    if (api.get_device_list && api.get_device_info) return true;
    const auto handle = sceKernelLoadStartModule(
        "libSceAutoMounterClient.sprx", 0, nullptr, 0, nullptr, nullptr);
    if (static_cast<std::int32_t>(handle) < 0) {
        error = "Could not load libSceAutoMounterClient.";
        return false;
    }
    api.module_handle = static_cast<std::int32_t>(handle);
    void* symbol = nullptr;
    if (!resolve_symbol(api.module_handle, "sceAutoMounterClientInit", &symbol, error)) return false;
    api.init = reinterpret_cast<AutoMounterInit>(symbol);
    if (!resolve_symbol(api.module_handle, "sceAutoMounterClientGetUsbDeviceList", &symbol, error)) return false;
    api.get_device_list = reinterpret_cast<AutoMounterGetUsbDeviceList>(symbol);
    if (!resolve_symbol(api.module_handle, "sceAutoMounterClientGetUsbDeviceInfo", &symbol, error)) return false;
    api.get_device_info = reinterpret_cast<AutoMounterGetUsbDeviceInfo>(symbol);
    return true;
}

std::string bounded_storage_string(const char* value, std::size_t capacity) {
    std::size_t length = 0;
    while (length < capacity && value[length] != '\0') ++length;
    return std::string(value, length);
}

std::string trim_field(const std::uint8_t* p, std::size_t n) {
    std::size_t begin = 0, end = n;
    while (begin < end && p[begin] == ' ') ++begin;
    while (end > begin && (p[end - 1] == ' ' || p[end - 1] == 0)) --end;
    return std::string(reinterpret_cast<const char*>(p + begin), end - begin);
}
} // namespace

struct UsbMassStorage::Impl {
    libusb_device_handle* handle{nullptr};
    std::uint8_t ep_in{0}, ep_out{0}, lun{0};
    int interface_number{-1};
    std::uint32_t tag{1};
    UsbMassStorageInfo info;
    bool initialized{false};
    bool claimed{false};
    bool transport_usable{true};
    std::uint32_t automounter_device_id{0};
    std::string automounter_mount_path;
    bool automounter_unmounted{false};

    bool transfer(std::uint8_t ep, std::uint8_t* data, int length, std::string& error) {
        int actual = 0;
        const int rc = sceUsbdBulkTransfer(handle, ep, data, length, &actual, 10000);
        if (rc < 0 || actual != length) {
            error = "USB bulk transfer failed (rc=" + std::to_string(rc) +
                    ", bytes=" + std::to_string(actual) + "/" +
                    std::to_string(length) + ").";
            return false;
        }
        return true;
    }

    bool recover_bot(std::string& error) {
        const int reset_rc = sceUsbdControlTransfer(
            handle, 0x21, 0xff, 0, static_cast<std::uint16_t>(interface_number),
            nullptr, 0, 2000);
        const auto clear_endpoint = [&](std::uint8_t endpoint) {
            return sceUsbdControlTransfer(handle, 0x02, 0x01, 0,
                endpoint, nullptr, 0, 2000) >= 0;
        };
        const bool in_cleared = clear_endpoint(ep_in);
        const bool out_cleared = clear_endpoint(ep_out);
        if (reset_rc >= 0 && in_cleared && out_cleared) return true;

        const int device_reset = sceUsbdResetDevice(handle);
        transport_usable = false;
        if (device_reset >= 0 && sceUsbdCheckConnected(handle) >= 0) {
            error += " BOT recovery was incomplete; the device was reset. Close and re-open it before retrying.";
        } else {
            error += " BOT recovery failed; close this device and reconnect it before continuing.";
        }
        return false;
    }

    bool command(const std::uint8_t* cdb, std::uint8_t cdb_len,
                 std::uint8_t direction, std::uint8_t* data,
                 std::uint32_t data_len, std::string& error) {
        if (!handle || cdb_len == 0 || cdb_len > 16) {
            error = "USB Mass Storage command is not initialized.";
            return false;
        }

        std::array<std::uint8_t, kCbwSize> cbw{};
        write_le32(cbw.data(), kCbwSignature);
        const std::uint32_t current_tag = tag++;
        write_le32(cbw.data() + 4, current_tag);
        write_le32(cbw.data() + 8, data_len);
        cbw[12] = direction;
        cbw[13] = lun;
        cbw[14] = cdb_len;
        std::memcpy(cbw.data() + 15, cdb, cdb_len);

        const auto transfer_or_recover = [&](std::uint8_t endpoint,
                                                std::uint8_t* buffer,
                                                int length) {
            if (transfer(endpoint, buffer, length, error)) return true;
            const std::string original = error;
            std::string recovery_error;
            recover_bot(recovery_error);
            error = original + recovery_error;
            return false;
        };
        if (!transfer_or_recover(ep_out, cbw.data(), static_cast<int>(cbw.size())))
            return false;
        if (data_len > 0 &&
            !transfer_or_recover(direction == kIn ? ep_in : ep_out,
                                 data, static_cast<int>(data_len)))
            return false;

        std::array<std::uint8_t, kCswSize> csw{};
        if (!transfer_or_recover(ep_in, csw.data(), static_cast<int>(csw.size())))
            return false;
        if (read_le32(csw.data()) != kCswSignature ||
            read_le32(csw.data() + 4) != current_tag || csw[12] > 2) {
            error = "USB Mass Storage returned an invalid command status wrapper.";
            std::string recovery_error;
            recover_bot(recovery_error);
            error += recovery_error;
            return false;
        }
        if (csw[12] == 1) {
            error = "USB storage device reported a SCSI command failure.";
            return false;
        }
        if (csw[12] == 2) {
            error = "USB storage device reported a Bulk-Only Transport phase error.";
            std::string recovery_error;
            recover_bot(recovery_error);
            error += recovery_error;
            return false;
        }
        if (read_le32(csw.data() + 8) != 0) {
            error = "USB storage completed the command with a non-zero data residue.";
            return false;
        }
        return true;
    }

    bool inquiry(std::string& error) {
        std::array<std::uint8_t, 6> cdb{};
        std::array<std::uint8_t, 36> response{};
        cdb[0] = 0x12; // INQUIRY
        cdb[4] = static_cast<std::uint8_t>(response.size());
        if (!command(cdb.data(), 6, kIn, response.data(),
                     static_cast<std::uint32_t>(response.size()), error))
            return false;
        if ((response[0] & 0x1f) != 0x00) {
            error = "The selected USB interface is not a direct-access storage device.";
            return false;
        }
        info.scsi_vendor = trim_field(response.data() + 8, 8);
        info.scsi_product = trim_field(response.data() + 16, 16);
        info.revision = trim_field(response.data() + 32, 4);
        if (info.scsi_vendor.empty() || info.scsi_product.empty()) {
            error = "USB storage device returned incomplete SCSI INQUIRY identity.";
            return false;
        }
        return true;
    }

    bool read_capacity(std::string& error) {
        std::array<std::uint8_t, 10> cdb{};
        std::array<std::uint8_t, 8> response{};
        cdb[0] = 0x25; // READ CAPACITY(10)
        if (!command(cdb.data(), 10, kIn, response.data(), response.size(), error))
            return false;
        const std::uint32_t last_lba_10 = read_be32(response.data());
        std::uint64_t last_lba = last_lba_10;
        std::uint32_t block_size = read_be32(response.data() + 4);
        if (last_lba_10 == 0xffffffffu) {
            std::array<std::uint8_t, 16> capacity16_cdb{};
            std::array<std::uint8_t, 32> capacity16_response{};
            capacity16_cdb[0] = 0x9e; // SERVICE ACTION IN(16)
            capacity16_cdb[1] = 0x10; // READ CAPACITY(16)
            capacity16_cdb[10] = 0;
            capacity16_cdb[11] = 0;
            capacity16_cdb[12] = static_cast<std::uint8_t>(capacity16_response.size());
            if (!command(capacity16_cdb.data(), 16, kIn,
                         capacity16_response.data(),
                         static_cast<std::uint32_t>(capacity16_response.size()), error)) {
                error = "READ CAPACITY(16) failed: " + error;
                return false;
            }
            last_lba = read_be64(capacity16_response.data());
            block_size = read_be32(capacity16_response.data() + 8);
        }
        if (block_size != 512 && block_size != 4096) {
            error = "Unsupported USB logical sector size.";
            return false;
        }
        if (last_lba == std::numeric_limits<std::uint64_t>::max()) {
            error = "USB device capacity cannot be represented safely.";
            return false;
        }
        info.sector_size = block_size;
        info.sector_count = last_lba + 1;
        return true;
    }
};

UsbMassStorage::UsbMassStorage() : impl_(new Impl()) {}
UsbMassStorage::~UsbMassStorage() { close(); delete impl_; }

bool UsbMassStorage::enumerate_devices(
    std::vector<UsbMassStorageInfo>& devices, std::string& error) {
    devices.clear();
    error.clear();
    if (sceSysmoduleLoadModule(ORBIS_SYSMODULE_USBD) < 0) {
        error = "Could not load libSceUsbd.";
        return false;
    }
    if (sceUsbdInit() < 0) {
        error = "Could not initialize USB service.";
        return false;
    }

    libusb_device** list = nullptr;
    const int count = sceUsbdGetDeviceList(&list);
    if (count < 0 || !list) {
        error = "Could not enumerate USB devices.";
        sceUsbdExit();
        return false;
    }

    for (int i = 0; i < count; ++i) {
        libusb_device_descriptor desc{};
        if (sceUsbdGetDeviceDescriptor(list[i], &desc) < 0) continue;

        libusb_config_descriptor* config = nullptr;
        if (sceUsbdGetActiveConfigDescriptor(list[i], &config) < 0 || !config)
            continue;

        libusb_device_handle* handle = nullptr;
        const bool opened = sceUsbdOpen(list[i], &handle) >= 0 && handle;
        bool added_interface = false;
        for (std::uint8_t ix = 0; ix < config->bNumInterfaces && !added_interface; ++ix) {
            const auto& iface = config->interface[ix];
            for (int alt = 0; alt < iface.num_altsetting && !added_interface; ++alt) {
                const auto& setting = iface.altsetting[alt];
                if (setting.bInterfaceClass != kMassStorageClass ||
                    (setting.bInterfaceSubClass != 0x01 &&
                     setting.bInterfaceSubClass != kScsiTransparent) ||
                    setting.bInterfaceProtocol != kBulkOnlyProtocol)
                    continue;

                bool in_ep = false, out_ep = false;
                for (std::uint8_t e = 0; e < setting.bNumEndpoints; ++e) {
                    const auto& endpoint = reinterpret_cast<const UsbEndpointDescriptor*>(setting.endpoint)[e];
                    if ((endpoint.bmAttributes & 0x03) != 0x02) continue;
                    if (endpoint.bEndpointAddress & 0x80) in_ep = true;
                    else out_ep = true;
                }
                if (!in_ep || !out_ep) continue;

                UsbMassStorageInfo candidate;
                candidate.vendor_id = desc.idVendor;
                candidate.product_id = desc.idProduct;
                candidate.bus_number = sceUsbdGetBusNumber(list[i]);
                candidate.device_address = sceUsbdGetDeviceAddress(list[i]);
                candidate.interface_number = setting.bInterfaceNumber;
                if (opened) {
                    candidate.manufacturer = read_usb_string(handle, desc.iManufacturer);
                    candidate.product = read_usb_string(handle, desc.iProduct);
                    candidate.serial_number = read_usb_string(handle, desc.iSerialNumber);
                }
                std::uint8_t max_lun = 0;
                if (opened) {
                    const int lun_rc = sceUsbdControlTransfer(
                        handle, kRequestTypeClassInterfaceIn, kGetMaxLun,
                        0, setting.bInterfaceNumber, &max_lun, 1, 1000);
                    if (lun_rc < 0 || max_lun > 15) max_lun = 0;
                }
                for (std::uint8_t lun = 0; lun <= max_lun; ++lun) {
                    UsbMassStorageInfo logical_unit = candidate;
                    logical_unit.lun = lun;
                    devices.push_back(std::move(logical_unit));
                }
                added_interface = true;
            }
        }
        if (opened) sceUsbdClose(handle);
        sceUsbdFreeConfigDescriptor(config);
    }

    sceUsbdFreeDeviceList(list);
    sceUsbdExit();
    return true;
}

bool UsbMassStorage::open_first_device(std::string& error) {
    std::vector<UsbMassStorageInfo> devices;
    if (!enumerate_devices(devices, error)) return false;
    if (devices.empty()) {
        error = "No compatible USB Mass Storage device was found.";
        return false;
    }
    return open_device(devices.front(), error);
}

bool UsbMassStorage::open_device(const UsbMassStorageInfo& selected,
                                 std::string& error) {
    error.clear();
    close();
    if (sceSysmoduleLoadModule(ORBIS_SYSMODULE_USBD) < 0) {
        error = "Could not load libSceUsbd.";
        return false;
    }
    if (sceUsbdInit() < 0) {
        error = "Could not initialize USB service.";
        return false;
    }
    impl_->initialized = true;

    libusb_device** list = nullptr;
    const int count = sceUsbdGetDeviceList(&list);
    if (count < 0 || !list) {
        error = "Could not enumerate USB devices.";
        close();
        return false;
    }

    bool found = false;
    for (int i = 0; i < count && !found; ++i) {
        libusb_device_descriptor desc{};
        if (sceUsbdGetDeviceDescriptor(list[i], &desc) < 0) continue;
        if (desc.idVendor != selected.vendor_id ||
            desc.idProduct != selected.product_id ||
            sceUsbdGetBusNumber(list[i]) != selected.bus_number ||
            sceUsbdGetDeviceAddress(list[i]) != selected.device_address)
            continue;

        libusb_config_descriptor* config = nullptr;
        if (sceUsbdGetActiveConfigDescriptor(list[i], &config) < 0 || !config)
            continue;

        for (std::uint8_t ix = 0; ix < config->bNumInterfaces && !found; ++ix) {
            const auto& iface = config->interface[ix];
            for (int alt = 0; alt < iface.num_altsetting && !found; ++alt) {
                const auto& setting = iface.altsetting[alt];
                if (setting.bInterfaceNumber != selected.interface_number ||
                    setting.bInterfaceClass != kMassStorageClass ||
                    (setting.bInterfaceSubClass != 0x01 &&
                     setting.bInterfaceSubClass != kScsiTransparent) ||
                    setting.bInterfaceProtocol != kBulkOnlyProtocol)
                    continue;

                std::uint8_t in_ep = 0, out_ep = 0;
                for (std::uint8_t e = 0; e < setting.bNumEndpoints; ++e) {
                    const auto& endpoint = reinterpret_cast<const UsbEndpointDescriptor*>(setting.endpoint)[e];
                    if ((endpoint.bmAttributes & 0x03) != 0x02) continue;
                    if (endpoint.bEndpointAddress & 0x80) in_ep = endpoint.bEndpointAddress;
                    else out_ep = endpoint.bEndpointAddress;
                }
                if (!in_ep || !out_ep) continue;

                libusb_device_handle* handle = nullptr;
                if (sceUsbdOpen(list[i], &handle) < 0 || !handle) continue;
                if (sceUsbdClaimInterface(handle, setting.bInterfaceNumber) < 0) {
                    sceUsbdClose(handle);
                    continue;
                }

                impl_->handle = handle;
                impl_->ep_in = in_ep;
                impl_->ep_out = out_ep;
                impl_->interface_number = setting.bInterfaceNumber;
                impl_->info.vendor_id = desc.idVendor;
                impl_->info.product_id = desc.idProduct;
                impl_->info.bus_number = sceUsbdGetBusNumber(list[i]);
                impl_->info.device_address = sceUsbdGetDeviceAddress(list[i]);
                impl_->info.interface_number = setting.bInterfaceNumber;
                impl_->info.lun = selected.lun;
                impl_->info.manufacturer = read_usb_string(handle, desc.iManufacturer);
                impl_->info.product = read_usb_string(handle, desc.iProduct);
                impl_->info.serial_number = read_usb_string(handle, desc.iSerialNumber);
                impl_->claimed = true;
                impl_->transport_usable = true;

                if (!same_usb_device_identity(selected, impl_->info)) {
                    error = "USB device serial number changed after selection.";
                    sceUsbdReleaseInterface(handle, impl_->interface_number);
                    sceUsbdClose(handle);
                    impl_->handle = nullptr;
                    impl_->claimed = false;
                    impl_->interface_number = -1;
                    break;
                }

                std::uint8_t max_lun = 0;
                const int lun_rc = sceUsbdControlTransfer(
                    handle, kRequestTypeClassInterfaceIn, kGetMaxLun,
                    0, setting.bInterfaceNumber, &max_lun, 1, 1000);
                if (lun_rc < 0 || max_lun > 15) max_lun = 0;
                if (selected.lun > max_lun) {
                    error = "The selected logical unit is no longer available.";
                    sceUsbdReleaseInterface(handle, impl_->interface_number);
                    sceUsbdClose(handle);
                    impl_->handle = nullptr;
                    impl_->claimed = false;
                    impl_->interface_number = -1;
                    break;
                }
                impl_->lun = selected.lun;
                found = true;
            }
        }
        sceUsbdFreeConfigDescriptor(config);
    }
    sceUsbdFreeDeviceList(list);

    if (!found) {
        if (error.empty())
            error = "The selected USB device is no longer available or its interface is busy.";
        close();
        return false;
    }

    if (!impl_->inquiry(error) || !impl_->read_capacity(error)) {
        close();
        return false;
    }
    return true;
}
void UsbMassStorage::close() {
    if (!impl_) return;
    if (impl_->handle) {
        if (impl_->claimed)
            sceUsbdReleaseInterface(impl_->handle, impl_->interface_number);
        sceUsbdClose(impl_->handle);
    }
    impl_->handle = nullptr;
    impl_->claimed = false;
    impl_->transport_usable = true;
    impl_->automounter_device_id = 0;
    impl_->automounter_mount_path.clear();
    impl_->automounter_unmounted = false;
    impl_->interface_number = -1;
    impl_->ep_in = impl_->ep_out = impl_->lun = 0;
    impl_->info = {};
    if (impl_->initialized) sceUsbdExit();
    impl_->initialized = false;
}

bool UsbMassStorage::is_open() const { return impl_ && impl_->handle; }

bool UsbMassStorage::check_connected(std::string& error) const {
    if (!is_open() || !impl_->transport_usable) {
        error = "USB storage connection is not usable. Close it and scan again.";
        return false;
    }
    // libSceUsbd uses ORBIS_OK (0) for a connected handle; errors are negative.
    if (sceUsbdCheckConnected(impl_->handle) < 0) {
        error = "USB storage device is disconnected. Reconnect it and scan again.";
        return false;
    }
    return true;
}

bool UsbMassStorage::revalidate_identity(std::string& error) const {
    if (!check_connected(error)) return false;
    libusb_device* device = sceUsbdGetDevice(impl_->handle);
    if (!device) {
        error = "Could not re-identify the selected USB device.";
        return false;
    }
    libusb_device_descriptor descriptor{};
    if (sceUsbdGetDeviceDescriptor(device, &descriptor) < 0) {
        error = "Could not read the selected USB device descriptor.";
        return false;
    }
    if (descriptor.idVendor != impl_->info.vendor_id ||
        descriptor.idProduct != impl_->info.product_id ||
        sceUsbdGetBusNumber(device) != impl_->info.bus_number ||
        sceUsbdGetDeviceAddress(device) != impl_->info.device_address ||
        (!impl_->info.serial_number.empty() &&
         read_usb_string(impl_->handle, descriptor.iSerialNumber) !=
             impl_->info.serial_number)) {
        error = "USB device identity changed. No operation is safe to continue.";
        return false;
    }
    return true;
}

bool UsbMassStorage::unmount_from_automounter(std::string& error) {
    error.clear();
    if (!revalidate_identity(error)) return false;
    if (impl_->automounter_unmounted) return true;

    static UsbStorageApi storage_api;
    static AutoMounterApi automounter_api;
    if (!load_usb_storage_api(storage_api, error) ||
        !load_automounter_api(automounter_api, error))
        return false;
    static bool storage_initialized = false;
    static bool automounter_initialized = false;
    if (!storage_initialized) {
        if (storage_api.init(nullptr) < 0) {
            error = "libSceUsbStorage initialization failed.";
            return false;
        }
        storage_initialized = true;
    }
    if (!automounter_initialized) {
        std::uint64_t init_parameter = 0;
        if (automounter_api.init(&init_parameter) < 0) {
            error = "libSceAutoMounterClient initialization failed.";
            return false;
        }
        automounter_initialized = true;
    }

    // Use bounded, caller-owned buffers. A count outside the supplied capacity
    // is rejected rather than trusting a system service to size our arrays.
    std::array<char, 128 * 64> auto_names{};
    int auto_count = 128;
    if (automounter_api.get_device_list(
            reinterpret_cast<char (*)[64]>(auto_names.data()), &auto_count) < 0 ||
        auto_count < 0 || auto_count > 128) {
        error = "PS4 automounter USB-device enumeration failed or returned an invalid count.";
        return false;
    }

    std::string mount_path;
    unsigned auto_matches = 0;
    for (int i = 0; i < auto_count; ++i) {
        const char* name = auto_names.data() + static_cast<std::size_t>(i) * 64;
        if (name[0] == '\\0') continue;
        SceAutoMounterClientUsbDeviceInfo info{};
        if (automounter_api.get_device_info(name, &info) < 0) continue;
        if (info.vendorId != impl_->info.vendor_id ||
            info.productId != impl_->info.product_id)
            continue;
        const std::string serial = bounded_storage_string(
            info.serialNumber, sizeof(info.serialNumber));
        if (!impl_->info.serial_number.empty() && serial != impl_->info.serial_number)
            continue;
        const std::string candidate_path = bounded_storage_string(
            info.deviceFilePath, sizeof(info.deviceFilePath));
        if (candidate_path.empty()) continue;
        mount_path = candidate_path;
        ++auto_matches;
    }
    if (auto_matches != 1) {
        error = auto_matches == 0
            ? "The selected USB device is not present in the PS4 automounter list."
            : "More than one automounter device matches this USB identity; refusing to unmount.";
        return false;
    }

    std::array<std::uint32_t, 128> storage_ids{};
    std::int32_t storage_count = static_cast<std::int32_t>(storage_ids.size());
    if (storage_api.get_device_list(storage_ids.data(), &storage_count) < 0 ||
        storage_count < 0 || storage_count > static_cast<std::int32_t>(storage_ids.size())) {
        error = "PS4 USB-storage device enumeration failed or returned an invalid count.";
        return false;
    }

    std::uint32_t matched_id = 0;
    unsigned storage_matches = 0;
    for (std::int32_t i = 0; i < storage_count; ++i) {
        SceUsbStorageDeviceInfo info{};
        const std::uint32_t id = storage_ids[static_cast<std::size_t>(i)];
        if (storage_api.get_device_info(id, &info) < 0) continue;
        if (info.vendorId != impl_->info.vendor_id ||
            info.productId != impl_->info.product_id)
            continue;
        const std::string serial = bounded_storage_string(
            info.serialNumber, sizeof(info.serialNumber));
        if (!impl_->info.serial_number.empty() && serial != impl_->info.serial_number)
            continue;
        ++storage_matches;
        matched_id = id;
    }
    if (storage_matches != 1) {
        error = storage_matches == 0
            ? "The selected USB device has no matching PS4 USB-storage ID."
            : "Multiple PS4 USB-storage IDs match this device; refusing to unmount.";
        return false;
    }

    // The fourth-argument ABI follows flatz's PS4 stub declaration. The
    // optional opaque buffer is intentionally null/zero; no guessed payload.
    if (storage_api.request_unmap(matched_id, mount_path.c_str(), nullptr, 0) < 0) {
        error = "PS4 automounter refused to unmount the selected USB device.";
        return false;
    }

    impl_->automounter_device_id = matched_id;
    impl_->automounter_mount_path = mount_path;
    impl_->automounter_unmounted = true;
    return true;
}

const UsbMassStorageInfo& UsbMassStorage::info() const { return impl_->info; }

bool UsbMassStorage::read_sectors(std::uint64_t lba, std::uint32_t count,
                                  std::vector<std::uint8_t>& output,
                                  std::string& error) {
    if (!revalidate_identity(error)) return false;
    if (count == 0 || count > 0xffff || lba >= impl_->info.sector_count ||
        static_cast<std::uint64_t>(count) > impl_->info.sector_count - lba) {
        error = "Read request is outside the USB device bounds.";
        return false;
    }
    const std::uint64_t bytes64 = static_cast<std::uint64_t>(count) * impl_->info.sector_size;
    if (bytes64 > static_cast<std::uint64_t>(std::numeric_limits<int>::max())) {
        error = "Read request is too large.";
        return false;
    }
    output.resize(static_cast<std::size_t>(bytes64));
    if (lba <= 0xffffffffull &&
        static_cast<std::uint64_t>(count - 1) <= 0xffffffffull - lba) {
        std::array<std::uint8_t, 10> cdb{};
        cdb[0] = 0x28; // READ(10)
        cdb[2] = static_cast<std::uint8_t>(lba >> 24);
        cdb[3] = static_cast<std::uint8_t>(lba >> 16);
        cdb[4] = static_cast<std::uint8_t>(lba >> 8);
        cdb[5] = static_cast<std::uint8_t>(lba);
        cdb[7] = static_cast<std::uint8_t>(count >> 8);
        cdb[8] = static_cast<std::uint8_t>(count);
        return impl_->command(cdb.data(), 10, kIn, output.data(),
                              static_cast<std::uint32_t>(bytes64), error);
    }
    std::array<std::uint8_t, 16> cdb{};
    cdb[0] = 0x88; // READ(16)
    write_be64(cdb.data() + 2, lba);
    cdb[10] = static_cast<std::uint8_t>(count >> 24);
    cdb[11] = static_cast<std::uint8_t>(count >> 16);
    cdb[12] = static_cast<std::uint8_t>(count >> 8);
    cdb[13] = static_cast<std::uint8_t>(count);
    return impl_->command(cdb.data(), 16, kIn, output.data(),
                          static_cast<std::uint32_t>(bytes64), error);
}

bool UsbMassStorage::write_sectors(std::uint64_t lba, std::uint32_t count,
                                   const std::uint8_t* input, std::string& error) {
    if (!kRawSectorWritesEnabled) {
        error = "Raw USB writes are disabled until PS4 automounter coordination is verified.";
        return false;
    }
    if (!impl_->automounter_unmounted) {
        error = "The selected USB device has not been confirmed unmounted by the PS4 automounter.";
        return false;
    }
    if (!revalidate_identity(error)) return false;
    if (!input || count == 0 || count > 0xffff ||
        lba >= impl_->info.sector_count ||
        static_cast<std::uint64_t>(count) > impl_->info.sector_count - lba) {
        error = "Write request is outside the USB device bounds.";
        return false;
    }
    const std::uint64_t bytes64 = static_cast<std::uint64_t>(count) * impl_->info.sector_size;
    if (bytes64 > static_cast<std::uint64_t>(std::numeric_limits<int>::max())) {
        error = "Write request is too large.";
        return false;
    }
    if (lba <= 0xffffffffull &&
        static_cast<std::uint64_t>(count - 1) <= 0xffffffffull - lba) {
        std::array<std::uint8_t, 10> cdb{};
        cdb[0] = 0x2a; // WRITE(10)
        cdb[2] = static_cast<std::uint8_t>(lba >> 24);
        cdb[3] = static_cast<std::uint8_t>(lba >> 16);
        cdb[4] = static_cast<std::uint8_t>(lba >> 8);
        cdb[5] = static_cast<std::uint8_t>(lba);
        cdb[7] = static_cast<std::uint8_t>(count >> 8);
        cdb[8] = static_cast<std::uint8_t>(count);
        return impl_->command(cdb.data(), 10, kOut,
                              const_cast<std::uint8_t*>(input),
                              static_cast<std::uint32_t>(bytes64), error);
    }
    std::array<std::uint8_t, 16> cdb{};
    cdb[0] = 0x8a; // WRITE(16)
    write_be64(cdb.data() + 2, lba);
    cdb[10] = static_cast<std::uint8_t>(count >> 24);
    cdb[11] = static_cast<std::uint8_t>(count >> 16);
    cdb[12] = static_cast<std::uint8_t>(count >> 8);
    cdb[13] = static_cast<std::uint8_t>(count);
    return impl_->command(cdb.data(), 16, kOut,
                          const_cast<std::uint8_t*>(input),
                          static_cast<std::uint32_t>(bytes64), error);
}

bool UsbMassStorage::synchronize(std::string& error) {
    if (!revalidate_identity(error)) return false;
    std::array<std::uint8_t, 10> cdb{};
    cdb[0] = 0x35; // SYNCHRONIZE CACHE(10)
    return impl_->command(cdb.data(), 10, kOut, nullptr, 0, error);
}

} // namespace usbformatter
