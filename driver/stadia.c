// Stadia protocol: hands the controller's input reports to the presented pad
// and turns rumble into its output report. The transports (usb.c,
// bluetooth.c) carry the reports.

#include "winstadia.h"

// Between a failed rumble write and the next attempt.
#define RUMBLE_RETRY_DELAY_MS 1000

VOID
StadiaRecordError(PDEVICE_CONTEXT Context, NTSTATUS Status)
{
    AcquireSRWLockExclusive(&Context->Lock);
    Context->LastError = Status;
    ReleaseSRWLockExclusive(&Context->Lock);
}

VOID
StadiaInputReport(PDEVICE_CONTEXT Context, const UCHAR *Report, size_t Length)
{
    UCHAR controls[PAD_CONTROLS_MAX];

    AcquireSRWLockExclusive(&Context->Lock);
    Context->InputReports++;
    Context->RawReportLength = (UCHAR)min(Length, RAW_REPORT_MAX);
    RtlCopyMemory(Context->RawReport, Report, Context->RawReportLength);
    ReleaseSRWLockExclusive(&Context->Lock);

    if (Length >= STADIA_INPUT_REPORT_LEN && Report[0] == STADIA_INPUT_REPORT_ID) {
        PadMapControls(Report, controls);
        PadPublishControls(Context, controls);
    }
}

VOID
StadiaSetRumble(PDEVICE_CONTEXT Context, UCHAR Strong, UCHAR Weak)
{
    BOOLEAN changed;

    // Games repeat the same output report a lot; only changes reach the wire.
    AcquireSRWLockExclusive(&Context->Lock);
    Context->RumbleStrong = Strong;
    Context->RumbleWeak = Weak;
    changed = Strong != Context->RumbleSentStrong || Weak != Context->RumbleSentWeak;
    ReleaseSRWLockExclusive(&Context->Lock);

    // Does nothing while the work item is queued already.
    if (changed) {
        WdfWorkItemEnqueue(Context->RumbleWorkItem);
    }
}

// Writes the motor speeds until the controller has those asked for. After a
// failure it tries again a little later, since games often ask for a value
// only once, stopping the motors above all.
VOID
StadiaRumbleWorkItem(WDFWORKITEM WorkItem)
{
    PDEVICE_CONTEXT context = GetDeviceContext(WdfWorkItemGetParentObject(WorkItem));
    NTSTATUS status = STATUS_SUCCESS;

    AcquireSRWLockExclusive(&context->RumbleLock);
    while (NT_SUCCESS(status)) {
        UCHAR strong;
        UCHAR weak;
        BOOLEAN changed;

        AcquireSRWLockShared(&context->Lock);
        strong = context->RumbleStrong;
        weak = context->RumbleWeak;
        changed = context->RumbleActive &&
                  (strong != context->RumbleSentStrong || weak != context->RumbleSentWeak);
        ReleaseSRWLockShared(&context->Lock);
        if (!changed) {
            break;
        }

        // Motor speeds are 16 bit little endian; x * 257 scales 8 to 16 bits.
        UCHAR report[] = {STADIA_RUMBLE_REPORT_ID, strong, strong, weak, weak};
        status = context->Transport->SendOutputReport(context, report, sizeof(report));

        AcquireSRWLockExclusive(&context->Lock);
        context->RumbleFailed = !NT_SUCCESS(status);
        if (NT_SUCCESS(status)) {
            context->RumbleSentStrong = strong;
            context->RumbleSentWeak = weak;
            context->RumbleWrites++;
        } else {
            context->LastError = status;
        }
        ReleaseSRWLockExclusive(&context->Lock);
    }
    ReleaseSRWLockExclusive(&context->RumbleLock);

    if (!NT_SUCCESS(status)) {
        WdfTimerStart(context->RumbleRetryTimer, WDF_REL_TIMEOUT_IN_MS(RUMBLE_RETRY_DELAY_MS));
    }
}

VOID
StadiaRumbleRetryTimer(WDFTIMER Timer)
{
    WdfWorkItemEnqueue(GetDeviceContext(WdfTimerGetParentObject(Timer))->RumbleWorkItem);
}

NTSTATUS
StadiaPrepareHardware(WDFDEVICE Device, WDFCMRESLIST ResourcesRaw, WDFCMRESLIST ResourcesTranslated)
{
    UNREFERENCED_PARAMETER(ResourcesRaw);
    UNREFERENCED_PARAMETER(ResourcesTranslated);

    return GetDeviceContext(Device)->Transport->PrepareHardware(Device);
}

NTSTATUS
StadiaD0Entry(WDFDEVICE Device, WDF_POWER_DEVICE_STATE PreviousState)
{
    PDEVICE_CONTEXT context = GetDeviceContext(Device);

    UNREFERENCED_PARAMETER(PreviousState);

    // The motors are off after power up, whatever was requested before.
    AcquireSRWLockExclusive(&context->Lock);
    context->RumbleStrong = 0;
    context->RumbleWeak = 0;
    context->RumbleSentStrong = 0;
    context->RumbleSentWeak = 0;
    context->RumbleActive = TRUE;
    ReleaseSRWLockExclusive(&context->Lock);

    return context->Transport->Start(context);
}

NTSTATUS
StadiaD0Exit(WDFDEVICE Device, WDF_POWER_DEVICE_STATE TargetState)
{
    PDEVICE_CONTEXT context = GetDeviceContext(Device);

    UNREFERENCED_PARAMETER(TargetState);

    // Fails harmlessly when the controller is already gone.
    StadiaSetRumble(context, 0, 0);
    WdfWorkItemFlush(context->RumbleWorkItem);

    // No writes from here on: a retry or a game's request that slips in
    // finds the motors inactive.
    AcquireSRWLockExclusive(&context->Lock);
    context->RumbleActive = FALSE;
    ReleaseSRWLockExclusive(&context->Lock);
    WdfTimerStop(context->RumbleRetryTimer, TRUE);
    WdfWorkItemFlush(context->RumbleWorkItem);

    context->Transport->Stop(context);

    // Games must not keep seeing the last buttons held while no input
    // arrives.
    PadReleaseControls(context);
    return STATUS_SUCCESS;
}
