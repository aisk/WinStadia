// The Xbox Wireless Controller presented to Windows, in the HID format those
// use over Bluetooth. The inbox xinputhid filter sits above the stack and
// turns the HID reports into XInput, as it does for the real thing.

#include "winstadia.h"

#define REPORT_ID_GAMEPAD 0x01
#define REPORT_ID_GUIDE 0x02
#define REPORT_ID_RUMBLE 0x03
#define REPORT_ID_BATTERY 0x04

// Controls: the payload of the gamepad input report, followed by the guide
// button, which travels in a report of its own.
//   [0..8] left X, left Y, right X, right Y: 16 bit little endian, centered
//          at 0x8000, Y grows downwards
//   [8..12] left, right trigger: 10 bit little endian
//   [12] d-pad hat: 1 = up, clockwise to 8 = up-left, 0 = released
//   [13] Menu, View, RB, LB, Y, X, B, A (bit 7..0)
//   [14] RS click, LS click (bit 1..0)
//   [15] Xbox button
#define GAMEPAD_LEN 15
#define GUIDE_INDEX GAMEPAD_LEN

#define B13_MENU 0x80
#define B13_VIEW 0x40
#define B13_RB 0x20
#define B13_LB 0x10
#define B13_Y 0x08
#define B13_X 0x04
#define B13_B 0x02
#define B13_A 0x01

#define B14_RS 0x02
#define B14_LS 0x01

// Rumble output report: [1] motor enable mask, [2] left trigger, [3] right
// trigger, [4] strong, [5] weak, each 0..100, [6..9] timing, which the Stadia
// has no use for.
#define RUMBLE_REPORT_MIN_LEN 6
#define RUMBLE_ENABLE_WEAK 0x01
#define RUMBLE_ENABLE_STRONG 0x02
#define RUMBLE_MAGNITUDE_MAX 100

// Battery input report: [1] connected (bit 7), charging (bit 4), power source
// (bit 3..2: 0 USB, 1 alkaline, 2 rechargeable), level (bit 1..0: 0 empty to
// 3 full). The real controller sends it now and then among its input.
#define BATTERY_CONNECTED 0x80
#define BATTERY_SOURCE_USB (0 << 2)
#define BATTERY_SOURCE_RECHARGEABLE (2 << 2)
#define BATTERY_LEVEL_FULL 3

// Taken from an Xbox One S controller connected over Bluetooth.
const UCHAR PadReportDescriptor[] = {
    0x05, 0x01,        // Usage Page (Generic Desktop)
    0x09, 0x05,        // Usage (Game Pad)
    0xA1, 0x01,        // Collection (Application)
    0x85, 0x01,        //   Report ID (1)
    0x09, 0x01,        //   Usage (Pointer)
    0xA1, 0x00,        //   Collection (Physical)
    0x09, 0x30,        //     Usage (X)
    0x09, 0x31,        //     Usage (Y)
    0x15, 0x00,        //     Logical Minimum (0)
    0x27, 0xFF, 0xFF, 0x00, 0x00,  //     Logical Maximum (65535)
    0x95, 0x02,        //     Report Count (2)
    0x75, 0x10,        //     Report Size (16)
    0x81, 0x02,        //     Input (Data,Var,Abs)
    0xC0,              //   End Collection
    0x09, 0x01,        //   Usage (Pointer)
    0xA1, 0x00,        //   Collection (Physical)
    0x09, 0x33,        //     Usage (Rx)
    0x09, 0x34,        //     Usage (Ry)
    0x15, 0x00,        //     Logical Minimum (0)
    0x27, 0xFF, 0xFF, 0x00, 0x00,  //     Logical Maximum (65535)
    0x95, 0x02,        //     Report Count (2)
    0x75, 0x10,        //     Report Size (16)
    0x81, 0x02,        //     Input (Data,Var,Abs)
    0xC0,              //   End Collection
    0x05, 0x01,        //   Usage Page (Generic Desktop)
    0x09, 0x32,        //   Usage (Z)
    0x15, 0x00,        //   Logical Minimum (0)
    0x26, 0xFF, 0x03,  //   Logical Maximum (1023)
    0x95, 0x01,        //   Report Count (1)
    0x75, 0x0A,        //   Report Size (10)
    0x81, 0x02,        //   Input (Data,Var,Abs)
    0x15, 0x00,        //   Logical Minimum (0)
    0x25, 0x00,        //   Logical Maximum (0)
    0x75, 0x06,        //   Report Size (6)
    0x95, 0x01,        //   Report Count (1)
    0x81, 0x03,        //   Input (Const,Var,Abs)
    0x05, 0x01,        //   Usage Page (Generic Desktop)
    0x09, 0x35,        //   Usage (Rz)
    0x15, 0x00,        //   Logical Minimum (0)
    0x26, 0xFF, 0x03,  //   Logical Maximum (1023)
    0x95, 0x01,        //   Report Count (1)
    0x75, 0x0A,        //   Report Size (10)
    0x81, 0x02,        //   Input (Data,Var,Abs)
    0x15, 0x00,        //   Logical Minimum (0)
    0x25, 0x00,        //   Logical Maximum (0)
    0x75, 0x06,        //   Report Size (6)
    0x95, 0x01,        //   Report Count (1)
    0x81, 0x03,        //   Input (Const,Var,Abs)
    0x05, 0x01,        //   Usage Page (Generic Desktop)
    0x09, 0x39,        //   Usage (Hat switch)
    0x15, 0x01,        //   Logical Minimum (1)
    0x25, 0x08,        //   Logical Maximum (8)
    0x35, 0x00,        //   Physical Minimum (0)
    0x46, 0x3B, 0x01,  //   Physical Maximum (315)
    0x66, 0x14, 0x00,  //   Unit (System: English Rotation, Length: Centimeter)
    0x75, 0x04,        //   Report Size (4)
    0x95, 0x01,        //   Report Count (1)
    0x81, 0x42,        //   Input (Data,Var,Abs,Null)
    0x75, 0x04,        //   Report Size (4)
    0x95, 0x01,        //   Report Count (1)
    0x15, 0x00,        //   Logical Minimum (0)
    0x25, 0x00,        //   Logical Maximum (0)
    0x35, 0x00,        //   Physical Minimum (0)
    0x45, 0x00,        //   Physical Maximum (0)
    0x65, 0x00,        //   Unit (None)
    0x81, 0x03,        //   Input (Const,Var,Abs)
    0x05, 0x09,        //   Usage Page (Button)
    0x19, 0x01,        //   Usage Minimum (0x01)
    0x29, 0x0A,        //   Usage Maximum (0x0A)
    0x15, 0x00,        //   Logical Minimum (0)
    0x25, 0x01,        //   Logical Maximum (1)
    0x75, 0x01,        //   Report Size (1)
    0x95, 0x0A,        //   Report Count (10)
    0x81, 0x02,        //   Input (Data,Var,Abs)
    0x15, 0x00,        //   Logical Minimum (0)
    0x25, 0x00,        //   Logical Maximum (0)
    0x75, 0x06,        //   Report Size (6)
    0x95, 0x01,        //   Report Count (1)
    0x81, 0x03,        //   Input (Const,Var,Abs)
    0x05, 0x01,        //   Usage Page (Generic Desktop)
    0x09, 0x80,        //   Usage (Sys Control)
    0x85, 0x02,        //   Report ID (2)
    0xA1, 0x00,        //   Collection (Physical)
    0x09, 0x85,        //     Usage (Sys Main Menu)
    0x15, 0x00,        //     Logical Minimum (0)
    0x25, 0x01,        //     Logical Maximum (1)
    0x95, 0x01,        //     Report Count (1)
    0x75, 0x01,        //     Report Size (1)
    0x81, 0x02,        //     Input (Data,Var,Abs)
    0x15, 0x00,        //     Logical Minimum (0)
    0x25, 0x00,        //     Logical Maximum (0)
    0x75, 0x07,        //     Report Size (7)
    0x95, 0x01,        //     Report Count (1)
    0x81, 0x03,        //     Input (Const,Var,Abs)
    0xC0,              //   End Collection
    0x05, 0x0F,        //   Usage Page (PID Page)
    0x09, 0x21,        //   Usage (0x21)
    0x85, 0x03,        //   Report ID (3)
    0xA1, 0x02,        //   Collection (Logical)
    0x09, 0x97,        //     Usage (0x97)
    0x15, 0x00,        //     Logical Minimum (0)
    0x25, 0x01,        //     Logical Maximum (1)
    0x75, 0x04,        //     Report Size (4)
    0x95, 0x01,        //     Report Count (1)
    0x91, 0x02,        //     Output (Data,Var,Abs)
    0x15, 0x00,        //     Logical Minimum (0)
    0x25, 0x00,        //     Logical Maximum (0)
    0x75, 0x04,        //     Report Size (4)
    0x95, 0x01,        //     Report Count (1)
    0x91, 0x03,        //     Output (Const,Var,Abs)
    0x09, 0x70,        //     Usage (0x70)
    0x15, 0x00,        //     Logical Minimum (0)
    0x25, 0x64,        //     Logical Maximum (100)
    0x75, 0x08,        //     Report Size (8)
    0x95, 0x04,        //     Report Count (4)
    0x91, 0x02,        //     Output (Data,Var,Abs)
    0x09, 0x50,        //     Usage (0x50)
    0x66, 0x01, 0x10,  //     Unit (System: SI Linear, Time: Seconds)
    0x55, 0x0E,        //     Unit Exponent (-2)
    0x15, 0x00,        //     Logical Minimum (0)
    0x26, 0xFF, 0x00,  //     Logical Maximum (255)
    0x75, 0x08,        //     Report Size (8)
    0x95, 0x01,        //     Report Count (1)
    0x91, 0x02,        //     Output (Data,Var,Abs)
    0x09, 0xA7,        //     Usage (0xA7)
    0x15, 0x00,        //     Logical Minimum (0)
    0x26, 0xFF, 0x00,  //     Logical Maximum (255)
    0x75, 0x08,        //     Report Size (8)
    0x95, 0x01,        //     Report Count (1)
    0x91, 0x02,        //     Output (Data,Var,Abs)
    0x65, 0x00,        //     Unit (None)
    0x55, 0x00,        //     Unit Exponent (0)
    0x09, 0x7C,        //     Usage (0x7C)
    0x15, 0x00,        //     Logical Minimum (0)
    0x26, 0xFF, 0x00,  //     Logical Maximum (255)
    0x75, 0x08,        //     Report Size (8)
    0x95, 0x01,        //     Report Count (1)
    0x91, 0x02,        //     Output (Data,Var,Abs)
    0xC0,              //   End Collection
    0x85, 0x04,        //   Report ID (4)
    0x05, 0x06,        //   Usage Page (Generic Dev)
    0x09, 0x20,        //   Usage (Battery Strength)
    0x15, 0x00,        //   Logical Minimum (0)
    0x26, 0xFF, 0x00,  //   Logical Maximum (255)
    0x75, 0x08,        //   Report Size (8)
    0x95, 0x01,        //   Report Count (1)
    0x81, 0x02,        //   Input (Data,Var,Abs)
    // Not part of the original: the status report, see GetFeature.
    0x85, 0xE1,        //   Report ID (225)
    0x06, 0x00, 0xFF,  //   Usage Page (Vendor 0xFF00)
    0x09, 0x01,        //   Usage (0x01)
    0x95, 0x3F,        //   Report Count (63)
    0xB1, 0x02,        //   Feature (Data,Var,Abs)
    0xC0,              // End Collection
};

const USHORT PadReportDescriptorLength = sizeof(PadReportDescriptor);
const USHORT PadVendorId = 0x045E;
const USHORT PadProductId = 0x02FD;
const USHORT PadVersion = 0x0903;
const WCHAR PadManufacturer[] = L"Microsoft";
const WCHAR PadProduct[] = L"Xbox Wireless Controller";

const UCHAR PadIdleControls[PAD_CONTROLS_MAX] = {0x00, 0x80, 0x00, 0x80, 0x00, 0x80, 0x00, 0x80};

const UCHAR PadInputReportIds[] = {REPORT_ID_GAMEPAD, REPORT_ID_GUIDE, REPORT_ID_BATTERY};
const UCHAR PadInputReportCount = ARRAYSIZE(PadInputReportIds);
const ULONG PadBatteryReports = 1 << 2;

// Wired, and for as long as the charge is unknown, it reads as powered by
// USB; that is also what games saw before the driver knew better.
static UCHAR
BatteryState(PDEVICE_CONTEXT Context)
{
    UCHAR percent = Context->BatteryPercent;

    if (Context->BatteryWired || percent == BATTERY_UNKNOWN) {
        return BATTERY_CONNECTED | BATTERY_SOURCE_USB | BATTERY_LEVEL_FULL;
    }
    // Levels 0 to 3 stand for about 10, 40, 70 and 100 percent.
    return BATTERY_CONNECTED | BATTERY_SOURCE_RECHARGEABLE |
           (percent >= 85 ? 3 : percent >= 55 ? 2 : percent >= 25 ? 1 : 0);
}

static VOID
PutUshort(UCHAR *Target, ULONG Value)
{
    Target[0] = (UCHAR)Value;
    Target[1] = (UCHAR)(Value >> 8);
}

// The buttons carry the same letters in the same places. Options and Menu
// become View and Menu, Stadia the Xbox button. Capture and Assistant have no
// counterpart.
VOID
PadMapControls(const UCHAR *Stadia, UCHAR *Controls)
{
    UCHAR b2 = Stadia[2];
    UCHAR b3 = Stadia[3];

    RtlZeroMemory(Controls, PAD_CONTROLS_MAX);
    for (int i = 0; i < 4; i++) {
        // 1..255 centered at 128 becomes 2..65534 centered at 0x8000.
        PutUshort(Controls + 2 * i, (ULONG)(0x8000 + (max(Stadia[4 + i], 1) - 0x80) * 258));
    }
    for (int i = 0; i < 2; i++) {
        // 0..255 becomes 0..1023.
        PutUshort(Controls + 8 + 2 * i, (ULONG)(Stadia[8 + i] * 4 + (Stadia[8 + i] >> 6)));
    }
    Controls[12] = Stadia[1] < STADIA_HAT_RELEASED ? Stadia[1] + 1 : 0;
    Controls[13] = (UCHAR)(BIT(b2, STADIA_B2_MENU, B13_MENU) |
                           BIT(b2, STADIA_B2_OPTIONS, B13_VIEW) |
                           BIT(b3, STADIA_B3_R1, B13_RB) |
                           BIT(b3, STADIA_B3_L1, B13_LB) |
                           BIT(b3, STADIA_B3_Y, B13_Y) |
                           BIT(b3, STADIA_B3_X, B13_X) |
                           BIT(b3, STADIA_B3_B, B13_B) |
                           BIT(b3, STADIA_B3_A, B13_A));
    Controls[14] = (UCHAR)(BIT(b2, STADIA_B2_RS, B14_RS) | BIT(b3, STADIA_B3_LS, B14_LS));
    Controls[GUIDE_INDEX] = BIT(b2, STADIA_B2_STADIA, 1);
}

ULONG
PadChangedReports(const UCHAR *Old, const UCHAR *New)
{
    ULONG changed = 0;
    if (!RtlEqualMemory(Old, New, GAMEPAD_LEN)) {
        changed |= 1 << 0;
    }
    if (Old[GUIDE_INDEX] != New[GUIDE_INDEX]) {
        changed |= 1 << 1;
    }
    return changed;
}

size_t
PadBuildInputReport(PDEVICE_CONTEXT Context, UCHAR ReportId, PUCHAR Report)
{
    Report[0] = ReportId;
    switch (ReportId) {
    case REPORT_ID_GAMEPAD:
        RtlCopyMemory(Report + 1, Context->Controls, GAMEPAD_LEN);
        return 1 + GAMEPAD_LEN;
    case REPORT_ID_GUIDE:
        Report[1] = Context->Controls[GUIDE_INDEX];
        return 2;
    case REPORT_ID_BATTERY:
        Report[1] = BatteryState(Context);
        return 2;
    default:
        return 0;
    }
}

NTSTATUS
PadWriteReport(PDEVICE_CONTEXT Context, const UCHAR *Report, size_t Length)
{
    if (Length < RUMBLE_REPORT_MIN_LEN) {
        return STATUS_INVALID_BUFFER_SIZE;
    }
    if (Report[0] != REPORT_ID_RUMBLE) {
        return STATUS_INVALID_PARAMETER;
    }

    UCHAR strong = (Report[1] & RUMBLE_ENABLE_STRONG) ? min(Report[4], RUMBLE_MAGNITUDE_MAX) : 0;
    UCHAR weak = (Report[1] & RUMBLE_ENABLE_WEAK) ? min(Report[5], RUMBLE_MAGNITUDE_MAX) : 0;
    StadiaSetRumble(Context, (UCHAR)(strong * 255 / RUMBLE_MAGNITUDE_MAX),
                    (UCHAR)(weak * 255 / RUMBLE_MAGNITUDE_MAX));
    return STATUS_SUCCESS;
}

size_t
PadGetFeature(UCHAR ReportId, PUCHAR Report)
{
    UNREFERENCED_PARAMETER(ReportId);
    UNREFERENCED_PARAMETER(Report);
    return 0;
}
