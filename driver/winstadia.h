// Shared between the HID side (winstadia.c), the controller it presents
// (xbox.c or ds4.c), the Stadia protocol (stadia.c) and the transports that
// reach the controller (usb.c, bluetooth.c).

#pragma once

#include <windows.h>
#include <wdf.h>
#include <usb.h>
#include <wdfusb.h>
#include "private-gatt.h"

// Stadia input report layout:
//   [0] report ID (0x03)
//   [1] d-pad hat: 0 = up, clockwise to 7 = up-left, 8 = released
//   [2] RS click, Options, Menu, Stadia, R2, L2, Assistant, Capture (bit 7..0)
//   [3] -, A, B, X, Y, L1, R1, LS click (bit 7..0)
//   [4..8] left X, left Y, right X, right Y: centered at 128, Y grows downwards
//   [8..10] L2, R2 analog
#define STADIA_INPUT_REPORT_ID 0x03
#define STADIA_INPUT_REPORT_LEN 10
#define STADIA_HAT_RELEASED 8

#define STADIA_B2_RS 0x80
#define STADIA_B2_OPTIONS 0x40
#define STADIA_B2_MENU 0x20
#define STADIA_B2_STADIA 0x10
#define STADIA_B2_CAPTURE 0x01

#define STADIA_B3_A 0x40
#define STADIA_B3_B 0x20
#define STADIA_B3_X 0x10
#define STADIA_B3_Y 0x08
#define STADIA_B3_L1 0x04
#define STADIA_B3_R1 0x02
#define STADIA_B3_LS 0x01

#define BIT(source, mask, target) (((source) & (mask)) ? (target) : 0)

// Room for the control state and the input reports of either presented pad.
#define PAD_CONTROLS_MAX 16
#define PAD_INPUT_REPORT_MAX 64

#define RAW_REPORT_MAX 16

// The Stadia controller's output report: the speeds of its two motors.
#define STADIA_RUMBLE_REPORT_ID 0x05

// Input reports the Bluetooth transport keeps pending below, like the HID
// class driver does.
#define BLUETOOTH_READER_COUNT 2

#define BATTERY_UNKNOWN 0xFF

typedef struct _DEVICE_CONTEXT DEVICE_CONTEXT, *PDEVICE_CONTEXT;

// How Stadia reports travel to and from the controller. Start and Stop follow
// the power state; input reports go to StadiaInputReport.
typedef struct _TRANSPORT {
    NTSTATUS (*PrepareHardware)(WDFDEVICE Device);
    NTSTATUS (*Start)(PDEVICE_CONTEXT Context);
    VOID (*Stop)(PDEVICE_CONTEXT Context);
    // The report starts with its ID. May block; the caller holds RumbleLock.
    NTSTATUS (*SendOutputReport)(PDEVICE_CONTEXT Context, PUCHAR Report, size_t Length);
} TRANSPORT;

extern const TRANSPORT UsbTransport;
extern const TRANSPORT BluetoothTransport;

typedef struct _BLUETOOTH_READER {
    PDEVICE_CONTEXT Context;
    WDFREQUEST Request;
    WDFMEMORY Buffer;
    // Guarded by the context's lock.
    BOOLEAN Sent;
} BLUETOOTH_READER, *PBLUETOOTH_READER;

struct _DEVICE_CONTEXT {
    const TRANSPORT *Transport;

    // Guards the input and diagnostics state below.
    SRWLOCK Lock;

    WDFQUEUE ReadQueue;
    // In the presented pad's own layout, see PadMapControls.
    UCHAR Controls[PAD_CONTROLS_MAX];
    // Bit i is set while PadInputReportIds[i] has changes no read has
    // picked up yet.
    ULONG PendingReports;
    // Counts input reports, for pads that carry a counter in them.
    UCHAR ReportCounter;
    // Charge of the controller in percent, BATTERY_UNKNOWN until a transport
    // tells. Wired is set on USB, where the controller charges.
    UCHAR BatteryPercent;
    BOOLEAN BatteryWired;

    // Diagnostics, reported through the status feature report.
    UCHAR RawReport[RAW_REPORT_MAX];
    UCHAR RawReportLength;
    BOOLEAN RumbleFailed;
    NTSTATUS LastError;
    ULONG RumbleWrites;
    // Every input report from the transport, changed or not.
    ULONG InputReports;
    // USB input reader failures and what was done about them.
    USBD_STATUS LastUsbdStatus;
    ULONG ReaderFailures;
    ULONG PipeResets;
    ULONG DeviceRestarts;

    // Motor speeds: those asked for and those the controller has, both
    // guarded by the lock. The work item writes the difference, so that a
    // slow write holds up no request and the last value asked for wins.
    UCHAR RumbleStrong;
    UCHAR RumbleWeak;
    UCHAR RumbleSentStrong;
    UCHAR RumbleSentWeak;
    WDFWORKITEM RumbleWorkItem;
    // Queues the work item again after a failed write, so that a value games
    // ask for only once, like stopping the motors, still reaches the
    // controller. Writes happen only while Active is set, guarded by the lock.
    WDFTIMER RumbleRetryTimer;
    BOOLEAN RumbleActive;
    // Serializes the writes, and with them the transport's SendOutputReport.
    SRWLOCK RumbleLock;

    // USB transport.
    WDFUSBDEVICE UsbDevice;
    WDFUSBPIPE InputPipe;
    // NULL when the interface has no interrupt OUT endpoint; output reports
    // then go through the control endpoint.
    WDFUSBPIPE OutputPipe;
    UCHAR InterfaceNumber;
    // Brings the input pipe back after the reader failed. Running is guarded
    // by the lock, the tick of the last recovery belongs to the work item.
    WDFWORKITEM RecoveryWorkItem;
    BOOLEAN UsbRunning;
    ULONGLONG LastRecoveryTick;

    // Bluetooth transport.
    WDFIOTARGET LowerDriver;
    BLUETOOTH_READER Readers[BLUETOOTH_READER_COUNT];
    WDFTIMER RetryTimer;
    // Reads the charge Windows keeps on the Bluetooth device node.
    WDFTIMER BatteryTimer;
    WDFMEMORY BluetoothDeviceId;
    // Guarded by the lock.
    BOOLEAN Reading;
    // Rumble goes around the driver below, through a session with bthserv.
    // Guarded by RumbleLock. The tick is that of the last attempt to open.
    UINT64 BluetoothAddress;
    PRIVATE_GATT_SESSION *GattSession;
    HRESULT GattOpenStatus;
    ULONGLONG GattOpenTick;
};

WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(DEVICE_CONTEXT, GetDeviceContext)

// The controller presented to Windows. xbox.c and ds4.c each define these, and
// a build links one of them.
extern const UCHAR PadReportDescriptor[];
extern const USHORT PadReportDescriptorLength;
extern const USHORT PadVendorId;
extern const USHORT PadProductId;
extern const USHORT PadVersion;
extern const WCHAR PadManufacturer[];
extern const WCHAR PadProduct[];
// Sticks centered, everything released.
extern const UCHAR PadIdleControls[PAD_CONTROLS_MAX];
// The input reports that carry controls, in the order reads pick up changes.
extern const UCHAR PadInputReportIds[];
extern const UCHAR PadInputReportCount;
// Which of PadInputReportIds carry the battery state, as a mask.
extern const ULONG PadBatteryReports;
// Translates a Stadia input report into the pad's controls.
VOID PadMapControls(const UCHAR *Stadia, UCHAR *Controls);
// Which of PadInputReportIds differ between two control states, as a mask.
ULONG PadChangedReports(const UCHAR *Old, const UCHAR *New);
// Builds the input report with the given ID from the current controls and
// returns its length, 0 for unknown IDs. Caller holds the lock.
size_t PadBuildInputReport(PDEVICE_CONTEXT Context, UCHAR ReportId, PUCHAR Report);
// Takes an output report written by a game, starting with its ID.
NTSTATUS PadWriteReport(PDEVICE_CONTEXT Context, const UCHAR *Report, size_t Length);
// Fills a feature report of the pad's own, other than the status report, and
// returns its length, 0 for unknown IDs.
size_t PadGetFeature(UCHAR ReportId, PUCHAR Report);

// Publishes new control values as input reports, if they changed.
VOID PadPublishControls(PDEVICE_CONTEXT Context, const UCHAR *Controls);
// Publishes all controls released and centered, for when input stops
// arriving, so that games do not keep the last buttons held.
VOID PadReleaseControls(PDEVICE_CONTEXT Context);
// Publishes the battery state, if it changed or was not published yet.
VOID PadPublishBattery(PDEVICE_CONTEXT Context, UCHAR Percent, BOOLEAN Wired);

EVT_WDF_DEVICE_PREPARE_HARDWARE StadiaPrepareHardware;
EVT_WDF_DEVICE_D0_ENTRY StadiaD0Entry;
EVT_WDF_DEVICE_D0_EXIT StadiaD0Exit;

// Takes an input report from the transport.
VOID StadiaInputReport(PDEVICE_CONTEXT Context, const UCHAR *Report, size_t Length);
VOID StadiaSetRumble(PDEVICE_CONTEXT Context, UCHAR Strong, UCHAR Weak);
EVT_WDF_WORKITEM StadiaRumbleWorkItem;
EVT_WDF_TIMER StadiaRumbleRetryTimer;
VOID StadiaRecordError(PDEVICE_CONTEXT Context, NTSTATUS Status);
