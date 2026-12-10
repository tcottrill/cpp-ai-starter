// Unit tests for device_names (usb.ids parsing, path VID/PID, name picking).
#include "microtest.h"
#include "../device_names.h"
#include <string>

static const char* kIds =
    "# Version: test\r\n"
    "d209  Ultimarc\n\t0301  I-PAC Arcade Control Interface\n\t1571  A-PAC Arcade Control Interface\n"
    "\t\t00  interface line\n"
    "0b05  ASUSTek Computer, Inc.\r\n\t1a92  Keris\r\n"
    "C 00  (Defined at Interface level)\n"
    "abcd  After classes\n"
    "1234  Truncated";

static void run_all()
{
    UsbIdsTable t;
    usb_ids_parse(kIds, std::string(kIds).size(), &t);
    std::string v, p;

    CHECK(usb_ids_find(t, 0xd209, 0x1571, &v, &p));
    CHECK(v == "Ultimarc");
    CHECK(p == "A-PAC Arcade Control Interface");

    CHECK(usb_ids_find(t, 0xd209, 0x0306, &v, &p));
    CHECK(v == "Ultimarc");
    CHECK(p.empty());

    CHECK(!usb_ids_find(t, 0xabcd, 0, &v, &p));

    CHECK(usb_ids_find(t, 0x0b05, 0x1a92, &v, &p));
    CHECK(p == "Keris");
    CHECK(v == "ASUSTek Computer, Inc.");
    CHECK(v.find('\r') == std::string::npos && p.find('\r') == std::string::npos);

    // interface line (two TABs) must not become a product
    CHECK(usb_ids_find(t, 0xd209, 0x0000, &v, &p));
    CHECK(p.empty());

    // truncated last line without newline is parsed, but it is after "C " so not
    CHECK(!usb_ids_find(t, 0x1234, 0, &v, &p));

    // truncated last line when no class section precedes it
    {
        const char* s = "1234  Truncated\n\t0001  Prod";
        UsbIdsTable t2;
        usb_ids_parse(s, std::string(s).size(), &t2);
        CHECK(usb_ids_find(t2, 0x1234, 1, &v, &p));
        CHECK(v == "Truncated");
        CHECK(p == "Prod");
    }

    // null input
    {
        UsbIdsTable t3;
        usb_ids_parse(nullptr, 0, &t3);
        CHECK(t3.vendors.empty());
        CHECK(t3.products.empty());
        CHECK(!usb_ids_find(t3, 1, 1, &v, &p));
    }

    // VID/PID from device path
    uint16_t vid = 0, pid = 0;
    CHECK(device_path_vid_pid("\\\\?\\HID#VID_D209&PID_0306&MI_00#7&abc#{884b}", &vid, &pid));
    CHECK(vid == 0xd209 && pid == 0x0306);
    CHECK(device_path_vid_pid("\\\\?\\hid#vid_046d&pid_c52b#7&abc", &vid, &pid));
    CHECK(vid == 0x046d && pid == 0xc52b);
    CHECK(!device_path_vid_pid("\\\\?\\HID#{00001124-0000-1000-8000-00805f9b34fb}_VID&0002046d_PID&b023#7&abc", &vid, &pid));
    CHECK(!device_path_vid_pid("\\\\?\\Root#RDP_KBD#0000#{abc}", &vid, &pid));

    // generic device description
    CHECK(device_desc_is_generic("@keyboard.inf,%hid.keyboarddevice%;HID Keyboard Device"));
    CHECK(device_desc_is_generic("@MSMOUSE.INF,%x%;HID-compliant mouse"));
    CHECK(device_desc_is_generic("@input.inf,%hid_device%;HID-compliant device"));
    CHECK(!device_desc_is_generic("@oem42.inf,%x%;ROG KERIS WIRELESS AIMPOINT"));
    CHECK(!device_desc_is_generic("Plain text"));

    // device_pick_name: each step beats the later ones
    DeviceNameSources s;
    s.vendorDesc = "VD"; s.hidProduct = "HP"; s.idsProduct = "IP"; s.idsVendor = "IV";
    s.hasVidPid = true; s.pid = 0x0306; s.genericDesc = "GD"; s.shortForm = "SF";
    CHECK(device_pick_name(s) == "VD");
    s.vendorDesc.clear();
    CHECK(device_pick_name(s) == "HP");
    s.hidProduct.clear();
    CHECK(device_pick_name(s) == "IP");
    s.idsProduct.clear();
    CHECK(device_pick_name(s) == "IV 0306");
    s.hasVidPid = false;
    CHECK(device_pick_name(s) == "GD");          // vendor+pid needs hasVidPid
    s.hasVidPid = true; s.idsVendor.clear();
    CHECK(device_pick_name(s) == "GD");          // vendor+pid needs idsVendor
    s.genericDesc.clear();
    CHECK(device_pick_name(s) == "SF");
    s.shortForm.clear();
    CHECK(device_pick_name(s).empty());

    DeviceNameSources u;
    u.idsVendor = "Ultimarc"; u.hasVidPid = true; u.pid = 0x0306;
    CHECK(device_pick_name(u) == "Ultimarc 0306");
    u.pid = 0xabcd;
    CHECK(device_pick_name(u) == "Ultimarc ABCD");

    // device_name_ascii: vector font only has ASCII glyphs
    CHECK(device_name_ascii("Microsoft\xC2\xAE Nano Transceiver v2.0") == "Microsoft Nano Transceiver v2.0");
    CHECK(device_name_ascii("SideWinder\xC2\xAE Freestyle Pro") == "SideWinder Freestyle Pro");
    CHECK(device_name_ascii("Pad \xE2\x84\xA2 X") == "Pad X");
    CHECK(device_name_ascii("  Padded   ") == "Padded");
    CHECK(device_name_ascii("Tab\tName") == "Tab?Name");
    CHECK(device_name_ascii("").empty());
    CHECK(device_name_ascii("\x80\xBF").empty());
}

TEST_MAIN()
