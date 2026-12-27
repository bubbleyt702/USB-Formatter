#include "usb/msc_transport.hpp"

#include <cassert>
#include <iostream>

using usbformatter::UsbMassStorageInfo;
using usbformatter::same_usb_device_identity;

int main() {
    UsbMassStorageInfo selected;
    selected.vendor_id = 0x1234;
    selected.product_id = 0x5678;
    selected.bus_number = 1;
    selected.device_address = 4;
    selected.interface_number = 2;
    selected.lun = 1;
    selected.serial_number = "SERIAL-A";

    UsbMassStorageInfo same = selected;
    assert(same_usb_device_identity(selected, same));

    same.device_address = 5;
    assert(!same_usb_device_identity(selected, same));

    same = selected;
    same.serial_number = "SERIAL-B";
    assert(!same_usb_device_identity(selected, same));

    same = selected;
    same.interface_number = 1;
    assert(!same_usb_device_identity(selected, same));

    same = selected;
    same.product_id++;
    assert(!same_usb_device_identity(selected, same));

    same = selected;
    same.lun = 0;
    assert(!same_usb_device_identity(selected, same));

    selected.serial_number.clear();
    same = selected;
    same.serial_number = "SERIAL-AVAILABLE";
    assert(same_usb_device_identity(selected, same));

    std::cout << "USB identity tests passed\n";
    return 0;
}
