#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace usbformatter {

struct UsbMassStorageInfo {
    std::string manufacturer;
    std::string product;
    std::string revision;
    std::string serial_number;
    std::string scsi_vendor;
    std::string scsi_product;
    std::uint16_t vendor_id{0};
    std::uint16_t product_id{0};
    std::uint8_t bus_number{0};
    std::uint8_t device_address{0};
    std::uint8_t interface_number{0};
    std::uint8_t lun{0};
    std::uint32_t sector_size{0};
    std::uint64_t sector_count{0};
};

inline bool same_usb_device_identity(const UsbMassStorageInfo& selected,
                                     const UsbMassStorageInfo& current) {
    if (selected.vendor_id != current.vendor_id ||
        selected.product_id != current.product_id ||
        selected.bus_number != current.bus_number ||
        selected.device_address != current.device_address ||
        selected.interface_number != current.interface_number ||
        selected.lun != current.lun)
        return false;
    return selected.serial_number.empty() ||
           selected.serial_number == current.serial_number;
}

class UsbMassStorage {
public:
    UsbMassStorage();
    ~UsbMassStorage();
    UsbMassStorage(const UsbMassStorage&) = delete;
    UsbMassStorage& operator=(const UsbMassStorage&) = delete;

    static bool enumerate_devices(std::vector<UsbMassStorageInfo>& devices,
                                  std::string& error);
    bool open_device(const UsbMassStorageInfo& selected, std::string& error);
    bool open_first_device(std::string& error);
    void close();
    bool is_open() const;
    bool check_connected(std::string& error) const;
    bool revalidate_identity(std::string& error) const;
    // Match this USB device to libSceUsbStorage and request automounter unmap.
    // Raw writes remain disabled until this path is validated on a real PS4.
    bool unmount_from_automounter(std::string& error);
    const UsbMassStorageInfo& info() const;

    bool read_sectors(std::uint64_t lba, std::uint32_t count,
                      std::vector<std::uint8_t>& output, std::string& error);
    bool write_sectors(std::uint64_t lba, std::uint32_t count,
                       const std::uint8_t* input, std::string& error);
    bool synchronize(std::string& error);

private:
    struct Impl;
    Impl* impl_;
};

} // namespace usbformatter
