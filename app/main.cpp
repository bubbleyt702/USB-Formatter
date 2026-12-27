#define _POSIX_C_SOURCE 200809L
#include <time.h>
extern "C" int nanosleep(const struct timespec*, struct timespec*);

#include "usb/msc_transport.hpp"

#include <orbis/CommonDialog.h>
#include <orbis/MsgDialog.h>
#include <orbis/Sysmodule.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace {
FILE* g_log = nullptr;

void log_line(const char* text) {
    if (g_log) {
        std::fprintf(g_log, "%s\n", text);
        std::fflush(g_log);
    }
}

void init_dialog_param(OrbisMsgDialogParam& param) {
    std::memset(&param, 0, sizeof(param));
    std::memset(&param.baseParam, 0, sizeof(param.baseParam));
    param.baseParam.size = sizeof(OrbisCommonDialogBaseParam);
    param.baseParam.magic = static_cast<std::uint32_t>(
        ORBIS_COMMON_DIALOG_MAGIC_NUMBER +
        reinterpret_cast<std::uintptr_t>(&param.baseParam));
    param.size = sizeof(param);
    param.mode = ORBIS_MSG_DIALOG_MODE_USER_MSG;
}

bool show_message(const char* message, bool yes_no = false) {
    OrbisMsgDialogParam param;
    OrbisMsgDialogUserMessageParam user{};
    OrbisMsgDialogResult result{};
    init_dialog_param(param);
    user.msg = const_cast<char*>(message);
    user.buttonType = yes_no ? ORBIS_MSG_DIALOG_BUTTON_TYPE_YESNO_FOCUS_NO
                             : ORBIS_MSG_DIALOG_BUTTON_TYPE_OK;
    param.userMsgParam = &user;

    if (sceMsgDialogInitialize() < 0) return false;
    if (sceMsgDialogOpen(&param) < 0) {
        sceMsgDialogTerminate();
        return false;
    }
    while (sceMsgDialogUpdateStatus() != ORBIS_COMMON_DIALOG_STATUS_FINISHED) {}
    sceMsgDialogClose();
    sceMsgDialogGetResult(&result);
    sceMsgDialogTerminate();
    return result.buttonId == ORBIS_MSG_DIALOG_BUTTON_ID_YES;
}

std::string describe(const usbformatter::UsbMassStorageInfo& d) {
    char line[512];
    std::snprintf(line, sizeof(line),
        "USB device: %s %s\nVID: %04X  PID: %04X\nSerial: %s\nLUN: %u\nSector size: %u\nSectors: %llu",
        d.manufacturer.c_str(), d.product.c_str(),
        d.vendor_id, d.product_id, d.serial_number.c_str(),
        static_cast<unsigned>(d.lun), d.sector_size,
        static_cast<unsigned long long>(d.sector_count));
    return line;
}
}

int main() {
    g_log = std::fopen("/data/usbformatter-diagnostics.log", "w");
    log_line("USB-Formatter native Phase 2 diagnostics");
    log_line("Read-only diagnostics. No sector writes or formatting are performed.");

    if (sceSysmoduleLoadModule(ORBIS_SYSMODULE_MESSAGE_DIALOG) < 0 ||
        sceCommonDialogInitialize() < 0) {
        log_line("FAIL: CommonDialog initialization");
        if (g_log) std::fclose(g_log);
        return 1;
    }

    std::vector<usbformatter::UsbMassStorageInfo> devices;
    std::string error;
    if (!usbformatter::UsbMassStorage::enumerate_devices(devices, error)) {
        log_line(("FAIL: USB enumeration: " + error).c_str());
        show_message(("USB enumeration failed:\n" + error).c_str());
        if (g_log) std::fclose(g_log);
        return 1;
    }

    char summary[256];
    std::snprintf(summary, sizeof(summary), "USB enumeration passed.\nMass-storage LUNs found: %u",
                  static_cast<unsigned>(devices.size()));
    log_line(summary);
    if (devices.empty()) {
        show_message("USB enumeration passed, but no compatible USB Mass Storage device was found.\n\nConnect a USB drive and run the test again.");
        if (g_log) std::fclose(g_log);
        return 0;
    }

    for (std::size_t i = 0; i < devices.size(); ++i) {
        const std::string details = describe(devices[i]);
        log_line(details.c_str());
    }

    usbformatter::UsbMassStorage transport;
    if (!transport.open_device(devices.front(), error)) {
        log_line(("FAIL: Open/query selected device: " + error).c_str());
        show_message(("Device detected, but opening or SCSI identity/capacity query failed:\n" + error).c_str());
        if (g_log) std::fclose(g_log);
        return 1;
    }
    log_line("PASS: Device open, SCSI INQUIRY and capacity query");
    const std::string selected = describe(transport.info());
    show_message(("PASS: USB detection and SCSI query\n\n" + selected +
                  "\n\nThe next step is an optional automounter unmount test.").c_str());

    // The test continues only after explicit user consent.
    if (!show_message("Request automounter unmount for the selected USB device?\n\nThis may make the drive temporarily unavailable to the PS4 system. No formatting or raw writes will occur.", true)) {
        log_line("SKIP: Automounter unmount declined by user");
        transport.close();
        show_message("Diagnostics completed. Automounter test skipped.\nLog: /data/usbformatter-diagnostics.log");
        if (g_log) std::fclose(g_log);
        return 0;
    }

    error.clear();
    if (transport.unmount_from_automounter(error)) {
        log_line("PASS: Automounter matched device and accepted unmount request");
        show_message("PASS: Automounter matched the selected USB device and accepted the unmount request.\n\nNo sectors were written.\nLog: /data/usbformatter-diagnostics.log");
    } else {
        log_line(("FAIL: Automounter coordination: " + error).c_str());
        show_message(("FAIL: Automounter coordination\n\n" + error +
                      "\n\nNo sectors were written.\nLog: /data/usbformatter-diagnostics.log").c_str());
    }
    transport.close();
    if (g_log) std::fclose(g_log);
    return 0;
}
