// The DualShock 4 presented to Windows, as it looks on USB. Games and Steam
// read it as raw HID; nothing sits on top of the stack.

#include "winstadia.h"

#define REPORT_ID_INPUT 0x01
#define REPORT_ID_CALIBRATION 0x02
#define REPORT_ID_OUTPUT 0x05
#define REPORT_ID_SERIAL 0x12
#define REPORT_ID_FIRMWARE 0xA3

#define INPUT_REPORT_LEN 64

// Controls: bytes [1..10) of the input report. The report counter bits in
// byte [7] are left clear.
//   [0..4] left X, left Y, right X, right Y, same conventions as the Stadia
//   [4] triangle, circle, cross, square (bit 7..4), hat (bit 3..0)
//   [5] R3, L3, Options, Share, R2, L2, R1, L1 (bit 7..0)
//   [6] touchpad click, PS (bit 1..0)
//   [7..9] L2, R2 analog
#define CONTROLS_LEN 9

#define B4_TRIANGLE 0x80
#define B4_CIRCLE 0x40
#define B4_CROSS 0x20
#define B4_SQUARE 0x10

#define B5_R3 0x80
#define B5_L3 0x40
#define B5_OPTIONS 0x20
#define B5_SHARE 0x10
#define B5_R2 0x08
#define B5_L2 0x04
#define B5_R1 0x02
#define B5_L1 0x01

#define B6_TOUCHPAD 0x02
#define B6_PS 0x01

// Output report: [1] flags, [4] weak motor, [5] strong motor.
#define OUTPUT_FLAG_RUMBLE 0x01
#define OUTPUT_REPORT_MIN_LEN 6

const UCHAR PadReportDescriptor[] = {
    0x05, 0x01,       // Usage Page (Generic Desktop)
    0x09, 0x05,       // Usage (Game Pad)
    0xA1, 0x01,       // Collection (Application)
    0x85, 0x01,       //   Report ID (1)
    0x09, 0x30,       //   Usage (X)
    0x09, 0x31,       //   Usage (Y)
    0x09, 0x32,       //   Usage (Z)
    0x09, 0x35,       //   Usage (Rz)
    0x15, 0x00,       //   Logical Minimum (0)
    0x26, 0xFF, 0x00, //   Logical Maximum (255)
    0x75, 0x08,       //   Report Size (8)
    0x95, 0x04,       //   Report Count (4)
    0x81, 0x02,       //   Input (Data,Var,Abs)
    0x09, 0x39,       //   Usage (Hat switch)
    0x15, 0x00,       //   Logical Minimum (0)
    0x25, 0x07,       //   Logical Maximum (7)
    0x35, 0x00,       //   Physical Minimum (0)
    0x46, 0x3B, 0x01, //   Physical Maximum (315)
    0x65, 0x14,       //   Unit (Degrees)
    0x75, 0x04,       //   Report Size (4)
    0x95, 0x01,       //   Report Count (1)
    0x81, 0x42,       //   Input (Data,Var,Abs,Null)
    0x65, 0x00,       //   Unit (None)
    0x05, 0x09,       //   Usage Page (Button)
    0x19, 0x01,       //   Usage Minimum (1)
    0x29, 0x0E,       //   Usage Maximum (14)
    0x15, 0x00,       //   Logical Minimum (0)
    0x25, 0x01,       //   Logical Maximum (1)
    0x75, 0x01,       //   Report Size (1)
    0x95, 0x0E,       //   Report Count (14)
    0x81, 0x02,       //   Input (Data,Var,Abs)
    0x06, 0x00, 0xFF, //   Usage Page (Vendor 0xFF00)
    0x09, 0x20,       //   Usage (0x20), report counter
    0x75, 0x06,       //   Report Size (6)
    0x95, 0x01,       //   Report Count (1)
    0x15, 0x00,       //   Logical Minimum (0)
    0x25, 0x7F,       //   Logical Maximum (127)
    0x81, 0x02,       //   Input (Data,Var,Abs)
    0x05, 0x01,       //   Usage Page (Generic Desktop)
    0x09, 0x33,       //   Usage (Rx)
    0x09, 0x34,       //   Usage (Ry)
    0x15, 0x00,       //   Logical Minimum (0)
    0x26, 0xFF, 0x00, //   Logical Maximum (255)
    0x75, 0x08,       //   Report Size (8)
    0x95, 0x02,       //   Report Count (2)
    0x81, 0x02,       //   Input (Data,Var,Abs)
    0x06, 0x00, 0xFF, //   Usage Page (Vendor 0xFF00)
    0x09, 0x21,       //   Usage (0x21), sensors and touchpad
    0x95, 0x36,       //   Report Count (54)
    0x81, 0x02,       //   Input (Data,Var,Abs)
    0x85, 0x05,       //   Report ID (5)
    0x09, 0x22,       //   Usage (0x22)
    0x95, 0x1F,       //   Report Count (31)
    0x91, 0x02,       //   Output (Data,Var,Abs)
    0x85, 0x02,       //   Report ID (2)
    0x09, 0x24,       //   Usage (0x24)
    0x95, 0x24,       //   Report Count (36)
    0xB1, 0x02,       //   Feature (Data,Var,Abs)
    0x85, 0x12,       //   Report ID (18)
    0x09, 0x25,       //   Usage (0x25)
    0x95, 0x0F,       //   Report Count (15)
    0xB1, 0x02,       //   Feature (Data,Var,Abs)
    0x85, 0xA3,       //   Report ID (163)
    0x09, 0x26,       //   Usage (0x26)
    0x95, 0x30,       //   Report Count (48)
    0xB1, 0x02,       //   Feature (Data,Var,Abs)
    // Not part of the original: the status report, see GetFeature in
    // winstadia.c.
    0x85, 0xE1,       //   Report ID (225)
    0x09, 0x28,       //   Usage (0x28)
    0x95, 0x3F,       //   Report Count (63)
    0xB1, 0x02,       //   Feature (Data,Var,Abs)
    0xC0,             // End Collection
};

const USHORT PadReportDescriptorLength = sizeof(PadReportDescriptor);
const USHORT PadVendorId = 0x054C;
const USHORT PadProductId = 0x09CC;
const USHORT PadVersion = 0x0100;
const WCHAR PadManufacturer[] = L"Sony Interactive Entertainment";
const WCHAR PadProduct[] = L"Wireless Controller";

// Sticks centered, hat released.
const UCHAR PadIdleControls[PAD_CONTROLS_MAX] = {0x80, 0x80, 0x80, 0x80, 0x08};

const UCHAR PadInputReportIds[] = {REPORT_ID_INPUT};
const UCHAR PadInputReportCount = ARRAYSIZE(PadInputReportIds);
// The battery state travels in the input report.
const ULONG PadBatteryReports = 1;

// Battery byte of the input report: cable (bit 4) and level (bit 3..0), 0 to
// 10 in tenths on battery, 11 for full on the cable.
#define BATTERY_CABLE 0x10
#define BATTERY_LEVEL_MAX 10
#define BATTERY_LEVEL_FULL_ON_CABLE 11

// Buttons map by position: A/B/X/Y to cross/circle/square/triangle, Options
// and Menu to Share and Options, Stadia to PS, Capture to the touchpad click.
VOID
PadMapControls(const UCHAR *Stadia, UCHAR *Controls)
{
    UCHAR b2 = Stadia[2];
    UCHAR b3 = Stadia[3];

    RtlZeroMemory(Controls, PAD_CONTROLS_MAX);
    RtlCopyMemory(Controls, Stadia + 4, 4);
    Controls[4] = (UCHAR)(min(Stadia[1], STADIA_HAT_RELEASED) |
                          BIT(b3, STADIA_B3_Y, B4_TRIANGLE) |
                          BIT(b3, STADIA_B3_B, B4_CIRCLE) |
                          BIT(b3, STADIA_B3_A, B4_CROSS) |
                          BIT(b3, STADIA_B3_X, B4_SQUARE));
    Controls[5] = (UCHAR)(BIT(b2, STADIA_B2_RS, B5_R3) |
                          BIT(b3, STADIA_B3_LS, B5_L3) |
                          BIT(b2, STADIA_B2_MENU, B5_OPTIONS) |
                          BIT(b2, STADIA_B2_OPTIONS, B5_SHARE) |
                          (Stadia[9] ? B5_R2 : 0) |
                          (Stadia[8] ? B5_L2 : 0) |
                          BIT(b3, STADIA_B3_R1, B5_R1) |
                          BIT(b3, STADIA_B3_L1, B5_L1));
    Controls[6] = (UCHAR)(BIT(b2, STADIA_B2_CAPTURE, B6_TOUCHPAD) |
                          BIT(b2, STADIA_B2_STADIA, B6_PS));
    Controls[7] = Stadia[8];
    Controls[8] = Stadia[9];
}

ULONG
PadChangedReports(const UCHAR *Old, const UCHAR *New)
{
    return RtlEqualMemory(Old, New, CONTROLS_LEN) ? 0 : 1;
}

size_t
PadBuildInputReport(PDEVICE_CONTEXT Context, UCHAR ReportId, PUCHAR Report)
{
    if (ReportId != REPORT_ID_INPUT) {
        return 0;
    }
    // The time of the report, in the 5.33 us units of the real pad: 3 / 16
    // of a microsecond. Reports only go out on changes, so the time is the
    // clock's, not a count of reports.
    USHORT timestamp = (USHORT)(GetTickCount64() * 1000 * 3 / 16);

    RtlZeroMemory(Report, INPUT_REPORT_LEN);
    Report[0] = REPORT_ID_INPUT;
    RtlCopyMemory(Report + 1, Context->Controls, CONTROLS_LEN);
    Report[7] |= (UCHAR)(Context->ReportCounter << 2);
    Report[10] = (UCHAR)timestamp;
    Report[11] = (UCHAR)(timestamp >> 8);
    if (Context->BatteryWired || Context->BatteryPercent == BATTERY_UNKNOWN) {
        Report[30] = BATTERY_CABLE | BATTERY_LEVEL_FULL_ON_CABLE;
    } else {
        Report[30] = (UCHAR)min((Context->BatteryPercent + 5) / 10, BATTERY_LEVEL_MAX);
    }
    Report[35] = 0x80; // no touch
    Report[39] = 0x80;
    Context->ReportCounter++;
    return INPUT_REPORT_LEN;
}

NTSTATUS
PadWriteReport(PDEVICE_CONTEXT Context, const UCHAR *Report, size_t Length)
{
    if (Report[0] != REPORT_ID_OUTPUT) {
        return STATUS_INVALID_PARAMETER;
    }
    if (Length >= OUTPUT_REPORT_MIN_LEN && (Report[1] & OUTPUT_FLAG_RUMBLE)) {
        StadiaSetRumble(Context, Report[5], Report[4]);
    }
    return STATUS_SUCCESS;
}

// Calibration, serial and firmware: zeros of the right length are enough for
// games and Steam to take it for a DS4 on USB.
size_t
PadGetFeature(UCHAR ReportId, PUCHAR Report)
{
    UNREFERENCED_PARAMETER(Report);
    switch (ReportId) {
    case REPORT_ID_CALIBRATION:
        return 37;
    case REPORT_ID_SERIAL:
        return 16;
    case REPORT_ID_FIRMWARE:
        return 49;
    default:
        return 0;
    }
}
