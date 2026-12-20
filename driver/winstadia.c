// UMDF2 HID transport minidriver that presents a Stadia controller as another
// game controller: an Xbox Wireless Controller (xbox.c) or a DualShock 4
// (ds4.c), whichever the build links.
//
// Input arrives from the controller through stadia.c and the transport below
// it, USB or Bluetooth; rumble written by games goes back the same way.

#include "winstadia.h"
#include <hidport.h>

// Not part of the presented controller: driver state for diagnostics.
#define REPORT_ID_STATUS 0xE1

#define STATUS_REPORT_LEN 64
#define STATUS_RUMBLE_WRITES_INDEX (7 + RAW_REPORT_MAX)
#define STATUS_USBD_STATUS_INDEX (STATUS_RUMBLE_WRITES_INDEX + 4)
#define STATUS_READER_FAILURES_INDEX (STATUS_USBD_STATUS_INDEX + 4)
#define STATUS_PIPE_RESETS_INDEX (STATUS_READER_FAILURES_INDEX + 4)
#define STATUS_DEVICE_RESTARTS_INDEX (STATUS_PIPE_RESETS_INDEX + 4)
#define STATUS_INPUT_REPORTS_INDEX (STATUS_DEVICE_RESTARTS_INDEX + 4)
#define STATUS_BATTERY_INDEX (STATUS_INPUT_REPORTS_INDEX + 4)

DRIVER_INITIALIZE DriverEntry;
EVT_WDF_DRIVER_DEVICE_ADD EvtDeviceAdd;
EVT_WDF_IO_QUEUE_IO_DEVICE_CONTROL EvtIoDeviceControl;

static NTSTATUS
CopyToRequest(WDFREQUEST Request, const VOID *Source, size_t Length)
{
    WDFMEMORY memory;
    size_t capacity;
    NTSTATUS status = WdfRequestRetrieveOutputMemory(Request, &memory);
    if (!NT_SUCCESS(status)) {
        return status;
    }
    WdfMemoryGetBuffer(memory, &capacity);
    if (capacity < Length) {
        return STATUS_INVALID_BUFFER_SIZE;
    }
    status = WdfMemoryCopyFromBuffer(memory, 0, (PVOID)Source, Length);
    if (NT_SUCCESS(status)) {
        WdfRequestSetInformation(Request, Length);
    }
    return status;
}

static NTSTATUS
GetInputBuffer(WDFREQUEST Request, size_t MinLength, PUCHAR *Buffer, size_t *Length)
{
    WDFMEMORY memory;
    NTSTATUS status = WdfRequestRetrieveInputMemory(Request, &memory);
    if (!NT_SUCCESS(status)) {
        return status;
    }
    *Buffer = WdfMemoryGetBuffer(memory, Length);
    return *Length < MinLength ? STATUS_INVALID_BUFFER_SIZE : STATUS_SUCCESS;
}

// Builds the next input report that has unsent changes and returns its
// length, 0 when there is none. Caller holds the lock.
static size_t
NextChangedReport(PDEVICE_CONTEXT Context, PUCHAR Report)
{
    for (UCHAR i = 0; i < PadInputReportCount; i++) {
        if (Context->PendingReports & (1u << i)) {
            Context->PendingReports &= ~(1u << i);
            return PadBuildInputReport(Context, PadInputReportIds[i], Report);
        }
    }
    return 0;
}

// Hands reports with changes to the reads waiting for them. Taking the reads
// under the lock keeps ReadReport from parking a request right after an
// update, which would deliver it late. Caller holds the lock.
static VOID
CompletePendingReads(PDEVICE_CONTEXT Context)
{
    while (Context->PendingReports != 0) {
        UCHAR report[PAD_INPUT_REPORT_MAX];
        WDFREQUEST read;
        size_t length;

        if (!NT_SUCCESS(WdfIoQueueRetrieveNextRequest(Context->ReadQueue, &read))) {
            break;
        }
        length = NextChangedReport(Context, report);
        WdfRequestComplete(read, CopyToRequest(read, report, length));
    }
}

VOID
PadPublishControls(PDEVICE_CONTEXT Context, const UCHAR *Controls)
{
    AcquireSRWLockExclusive(&Context->Lock);
    Context->PendingReports |= PadChangedReports(Context->Controls, Controls);
    RtlCopyMemory(Context->Controls, Controls, PAD_CONTROLS_MAX);
    CompletePendingReads(Context);
    ReleaseSRWLockExclusive(&Context->Lock);
}

VOID
PadPublishBattery(PDEVICE_CONTEXT Context, UCHAR Percent, BOOLEAN Wired)
{
    AcquireSRWLockExclusive(&Context->Lock);
    if (Context->BatteryPercent != Percent || Context->BatteryWired != Wired) {
        Context->BatteryPercent = Percent;
        Context->BatteryWired = Wired;
        Context->PendingReports |= PadBatteryReports;
        CompletePendingReads(Context);
    }
    ReleaseSRWLockExclusive(&Context->Lock);
}

VOID
PadReleaseControls(PDEVICE_CONTEXT Context)
{
    PadPublishControls(Context, PadIdleControls);
}

static NTSTATUS
ReadReport(PDEVICE_CONTEXT Context, WDFREQUEST Request, BOOLEAN *Complete)
{
    UCHAR report[PAD_INPUT_REPORT_MAX];
    size_t length;
    NTSTATUS status;

    AcquireSRWLockExclusive(&Context->Lock);
    length = NextChangedReport(Context, report);
    if (length != 0) {
        ReleaseSRWLockExclusive(&Context->Lock);
        return CopyToRequest(Request, report, length);
    }
    status = WdfRequestForwardToIoQueue(Request, Context->ReadQueue);
    ReleaseSRWLockExclusive(&Context->Lock);

    *Complete = !NT_SUCCESS(status);
    return status;
}

// The report buffer of write-type requests starts with the report ID.
static NTSTATUS
WriteReport(PDEVICE_CONTEXT Context, WDFREQUEST Request)
{
    PUCHAR report;
    size_t length;
    NTSTATUS status = GetInputBuffer(Request, 1, &report, &length);
    if (NT_SUCCESS(status)) {
        status = PadWriteReport(Context, report, length);
    }
    if (NT_SUCCESS(status)) {
        WdfRequestSetInformation(Request, length);
    }
    return status;
}

// The input buffer of GET_INPUT_REPORT holds the report ID, the output buffer
// receives the whole report including the ID.
static NTSTATUS
GetInputReport(PDEVICE_CONTEXT Context, WDFREQUEST Request)
{
    UCHAR report[PAD_INPUT_REPORT_MAX];
    PUCHAR id;
    size_t length;
    NTSTATUS status = GetInputBuffer(Request, 1, &id, &length);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    // Exclusive, building a report may count it.
    AcquireSRWLockExclusive(&Context->Lock);
    length = PadBuildInputReport(Context, *id, report);
    ReleaseSRWLockExclusive(&Context->Lock);
    return length == 0 ? STATUS_INVALID_PARAMETER : CopyToRequest(Request, report, length);
}

// Same buffer conventions as GET_INPUT_REPORT.
static NTSTATUS
GetFeature(PDEVICE_CONTEXT Context, WDFREQUEST Request)
{
    UCHAR report[STATUS_REPORT_LEN] = {REPORT_ID_STATUS};
    PUCHAR id;
    size_t length;
    NTSTATUS status = GetInputBuffer(Request, 1, &id, &length);
    if (!NT_SUCCESS(status)) {
        return status;
    }
    if (*id != REPORT_ID_STATUS) {
        report[0] = *id;
        length = PadGetFeature(*id, report);
        return length == 0 ? STATUS_INVALID_PARAMETER : CopyToRequest(Request, report, length);
    }

    // [1] rumble failed, [2..5] last error NTSTATUS (LE), [6] length of the
    // last raw Stadia input report, [7..22] that report, [23..26] rumble
    // writes that reached the controller, [27..30] USBD status of the last
    // reader failure, [31..34] reader failures, [35..38] pipe resets,
    // [39..42] device restarts asked for, [43..46] input reports received
    // (all LE), [47] battery percent (0xFF unknown), [48] wired
    AcquireSRWLockShared(&Context->Lock);
    report[1] = Context->RumbleFailed;
    RtlCopyMemory(report + 2, &Context->LastError, sizeof(NTSTATUS));
    report[6] = Context->RawReportLength;
    RtlCopyMemory(report + 7, Context->RawReport, Context->RawReportLength);
    RtlCopyMemory(report + STATUS_RUMBLE_WRITES_INDEX, &Context->RumbleWrites, sizeof(ULONG));
    RtlCopyMemory(report + STATUS_USBD_STATUS_INDEX, &Context->LastUsbdStatus, sizeof(USBD_STATUS));
    RtlCopyMemory(report + STATUS_READER_FAILURES_INDEX, &Context->ReaderFailures, sizeof(ULONG));
    RtlCopyMemory(report + STATUS_PIPE_RESETS_INDEX, &Context->PipeResets, sizeof(ULONG));
    RtlCopyMemory(report + STATUS_DEVICE_RESTARTS_INDEX, &Context->DeviceRestarts, sizeof(ULONG));
    RtlCopyMemory(report + STATUS_INPUT_REPORTS_INDEX, &Context->InputReports, sizeof(ULONG));
    report[STATUS_BATTERY_INDEX] = Context->BatteryPercent;
    report[STATUS_BATTERY_INDEX + 1] = Context->BatteryWired;
    ReleaseSRWLockShared(&Context->Lock);
    return CopyToRequest(Request, report, sizeof(report));
}

static NTSTATUS
CopyString(WDFREQUEST Request, PCWSTR String)
{
    return CopyToRequest(Request, String, (wcslen(String) + 1) * sizeof(WCHAR));
}

static NTSTATUS
GetString(WDFREQUEST Request)
{
    PUCHAR input;
    size_t length;
    NTSTATUS status = GetInputBuffer(Request, sizeof(ULONG), &input, &length);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    // The low word is the string ID, the high word the language ID.
    switch (*(PULONG)input & 0xFFFF) {
    case HID_STRING_ID_IMANUFACTURER:
        return CopyString(Request, PadManufacturer);
    case HID_STRING_ID_IPRODUCT:
        return CopyString(Request, PadProduct);
    case HID_STRING_ID_ISERIALNUMBER:
        // status.ps1 finds the presented controller by this.
        return CopyString(Request, L"WinStadia");
    default:
        return STATUS_INVALID_PARAMETER;
    }
}

VOID
EvtIoDeviceControl(
    WDFQUEUE Queue,
    WDFREQUEST Request,
    size_t OutputBufferLength,
    size_t InputBufferLength,
    ULONG IoControlCode)
{
    PDEVICE_CONTEXT context = GetDeviceContext(WdfIoQueueGetDevice(Queue));
    BOOLEAN complete = TRUE;
    NTSTATUS status;

    UNREFERENCED_PARAMETER(OutputBufferLength);
    UNREFERENCED_PARAMETER(InputBufferLength);

    switch (IoControlCode) {
    case IOCTL_HID_GET_DEVICE_DESCRIPTOR: {
        HID_DESCRIPTOR descriptor = {
            sizeof(HID_DESCRIPTOR), // bLength
            0x21,                   // bDescriptorType (HID)
            0x0100,                 // bcdHID
            0x00,                   // bCountry
            0x01,                   // bNumDescriptors
            {{0x22, PadReportDescriptorLength}},
        };
        status = CopyToRequest(Request, &descriptor, descriptor.bLength);
        break;
    }
    case IOCTL_HID_GET_DEVICE_ATTRIBUTES: {
        HID_DEVICE_ATTRIBUTES attributes = {sizeof(HID_DEVICE_ATTRIBUTES), PadVendorId, PadProductId, PadVersion};
        status = CopyToRequest(Request, &attributes, sizeof(attributes));
        break;
    }
    case IOCTL_HID_GET_REPORT_DESCRIPTOR:
        status = CopyToRequest(Request, PadReportDescriptor, PadReportDescriptorLength);
        break;
    case IOCTL_HID_READ_REPORT:
        status = ReadReport(context, Request, &complete);
        break;
    case IOCTL_HID_WRITE_REPORT:
    case IOCTL_UMDF_HID_SET_OUTPUT_REPORT:
        status = WriteReport(context, Request);
        break;
    case IOCTL_UMDF_HID_GET_FEATURE:
        status = GetFeature(context, Request);
        break;
    case IOCTL_UMDF_HID_GET_INPUT_REPORT:
        status = GetInputReport(context, Request);
        break;
    case IOCTL_HID_GET_STRING:
        status = GetString(Request);
        break;
    default:
        status = STATUS_NOT_IMPLEMENTED;
        break;
    }

    if (complete) {
        WdfRequestComplete(Request, status);
    }
}

// The INF puts the driver on the controller's USB HID interface and on its
// HID service on Bluetooth LE.
static BOOLEAN
IsBluetooth(PWDFDEVICE_INIT DeviceInit)
{
    WDFMEMORY memory;
    BOOLEAN bluetooth = FALSE;

    if (NT_SUCCESS(WdfFdoInitAllocAndQueryProperty(DeviceInit, DevicePropertyEnumeratorName, NonPagedPoolNx,
                                                   WDF_NO_OBJECT_ATTRIBUTES, &memory))) {
        bluetooth = _wcsicmp(WdfMemoryGetBuffer(memory, NULL), L"BTHLEDevice") == 0;
        WdfObjectDelete(memory);
    }
    return bluetooth;
}

NTSTATUS
EvtDeviceAdd(WDFDRIVER Driver, PWDFDEVICE_INIT DeviceInit)
{
    WDF_PNPPOWER_EVENT_CALLBACKS pnpCallbacks;
    WDF_OBJECT_ATTRIBUTES attributes;
    WDF_IO_QUEUE_CONFIG queueConfig;
    WDF_WORKITEM_CONFIG workItemConfig;
    WDF_TIMER_CONFIG timerConfig;
    WDFDEVICE device;
    WDFQUEUE queue;
    PDEVICE_CONTEXT context;
    BOOLEAN bluetooth;
    NTSTATUS status;

    UNREFERENCED_PARAMETER(Driver);

    // mshidumdf.sys is the function driver, this driver sits below it.
    WdfFdoInitSetFilter(DeviceInit);
    bluetooth = IsBluetooth(DeviceInit);

    WDF_PNPPOWER_EVENT_CALLBACKS_INIT(&pnpCallbacks);
    pnpCallbacks.EvtDevicePrepareHardware = StadiaPrepareHardware;
    pnpCallbacks.EvtDeviceD0Entry = StadiaD0Entry;
    pnpCallbacks.EvtDeviceD0Exit = StadiaD0Exit;
    WdfDeviceInitSetPnpPowerEventCallbacks(DeviceInit, &pnpCallbacks);

    WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&attributes, DEVICE_CONTEXT);
    status = WdfDeviceCreate(&DeviceInit, &attributes, &device);
    if (!NT_SUCCESS(status)) {
        return status;
    }
    context = GetDeviceContext(device);
    context->Transport = bluetooth ? &BluetoothTransport : &UsbTransport;
    InitializeSRWLock(&context->Lock);
    InitializeSRWLock(&context->RumbleLock);
    RtlCopyMemory(context->Controls, PadIdleControls, PAD_CONTROLS_MAX);
    context->BatteryPercent = BATTERY_UNKNOWN;

    WDF_WORKITEM_CONFIG_INIT(&workItemConfig, StadiaRumbleWorkItem);
    workItemConfig.AutomaticSerialization = FALSE;
    WDF_OBJECT_ATTRIBUTES_INIT(&attributes);
    attributes.ParentObject = device;
    status = WdfWorkItemCreate(&workItemConfig, &attributes, &context->RumbleWorkItem);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    WDF_TIMER_CONFIG_INIT(&timerConfig, StadiaRumbleRetryTimer);
    timerConfig.AutomaticSerialization = FALSE;
    status = WdfTimerCreate(&timerConfig, &attributes, &context->RumbleRetryTimer);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    // Parallel, so that no request holds up another.
    WDF_IO_QUEUE_CONFIG_INIT_DEFAULT_QUEUE(&queueConfig, WdfIoQueueDispatchParallel);
    queueConfig.EvtIoDeviceControl = EvtIoDeviceControl;
    status = WdfIoQueueCreate(device, &queueConfig, WDF_NO_OBJECT_ATTRIBUTES, &queue);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    // Holds IOCTL_HID_READ_REPORT requests until the input state changes.
    WDF_IO_QUEUE_CONFIG_INIT(&queueConfig, WdfIoQueueDispatchManual);
    return WdfIoQueueCreate(device, &queueConfig, WDF_NO_OBJECT_ATTRIBUTES, &context->ReadQueue);
}

NTSTATUS
DriverEntry(PDRIVER_OBJECT DriverObject, PUNICODE_STRING RegistryPath)
{
    WDF_DRIVER_CONFIG config;

    WDF_DRIVER_CONFIG_INIT(&config, EvtDeviceAdd);
    return WdfDriverCreate(DriverObject, RegistryPath, WDF_NO_OBJECT_ATTRIBUTES, &config, WDF_NO_HANDLE);
}
