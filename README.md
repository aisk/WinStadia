# WinStadia

English | [简体中文](README.zh-CN.md) | [日本語](README.ja.md) | [한국어](README.ko.md)

Makes a Google Stadia controller (with the Bluetooth firmware) show up as an Xbox controller or a DualShock 4 on Windows, over USB and Bluetooth. It was built for miHoYo games, which ignore the controller or get its buttons wrong, but anything that speaks XInput benefits.

It is a UMDF driver. No kernel code, no test signing mode, no background process. The usual route to XInput is a virtual controller from a kernel bus driver, which individuals cannot sign, and ViGEmBus, the one everybody used, is no longer maintained.

## How it works

Xbox controllers on Bluetooth are HID gamepads, and the inbox filter driver xinputhid on top of their HID stack turns them into XInput devices. WinStadia is a HID transport minidriver at the bottom of the Stadia controller's HID stack. It presents the IDs, report descriptor and reports of an Xbox One S controller on Bluetooth, and its INF puts xinputhid on top, the way Microsoft's INF does for the real thing. Rumble travels the other way.

The DualShock 4 build presents a DualShock 4 on USB instead, with nothing on top. Games and Steam talk to it as raw HID.

In both builds the HID class driver above never sees the Stadia controller. When it asks for the device's IDs, strings and report descriptor, winstadia.dll answers with those of the presented controller. Every Stadia input report is rewritten into that controller's report format before it goes up, and the output reports games write are turned back into the Stadia's rumble report.

On USB it replaces hidusb and talks to the interrupt endpoints through WinUSB. On Bluetooth it sits on top of the inbox HID over GATT driver and reads input reports from it the way the HID class driver would. Rumble goes around that driver, through the private Bluetooth interface it uses itself.

The driver stacks, from the application down:

```mermaid
flowchart TB
    subgraph xbox["WinStadia Xbox"]
        direction TB
        x_app["Games: XInput"] --> x_xi["xinputhid"] --> x_hid["hidclass"] --> x_umdf["mshidumdf"] --> x_ws["winstadia.dll<br/>reports: Stadia to Xbox"]
        x_ws -->|USB| x_usb["WinUSB"] --> x_ccgp["usbccgp"]
        x_ws -->|Bluetooth| x_gatt["HidOverGatt.dll"] --> x_le["BthLEEnum"]
    end
    subgraph ds4["WinStadia DualShock 4"]
        direction TB
        d_app["Games, Steam: raw HID"] --> d_hid["hidclass"] --> d_umdf["mshidumdf"] --> d_ws["winstadia.dll<br/>reports: Stadia to DS4"]
        d_ws -->|USB| d_usb["WinUSB"] --> d_ccgp["usbccgp"]
        d_ws -->|Bluetooth| d_gatt["HidOverGatt.dll"] --> d_le["BthLEEnum"]
    end
    subgraph inbox["Inbox drivers"]
        direction TB
        i_app["Games: DirectInput, raw HID"] --> i_hid["hidclass"]
        i_hid -->|USB| i_usb["hidusb"] --> i_ccgp["usbccgp"]
        i_hid -->|Bluetooth| i_umdf["mshidumdf"] --> i_gatt["HidOverGatt.dll"] --> i_le["BthLEEnum"]
    end
    classDef winstadia stroke-width:3px
    class d_ws,x_ws winstadia
```

## Button mapping

| Stadia | Xbox | DualShock 4 |
|---|---|---|
| A, B, X, Y | same | ×, ○, □, △ |
| L1, R1 | LB, RB | L1, R1 |
| L2, R2 | LT, RT | L2, R2 |
| stick clicks | same | L3, R3 |
| Options (left) | View | Share |
| Menu (right) | Menu | Options |
| Stadia | Xbox button | PS |
| Capture | unmapped | touchpad click |
| Assistant | unmapped | unmapped |

## Limits

- The report format xinputhid expects is undocumented. WinStadia copies a real controller, and a Windows update could break that.
- Rumble over Bluetooth calls a private Windows interface by vtable slot, recovered on build 26200 and seen working on 26220 and 26300. A Windows update could break that too; the cable is unaffected.
- Everything sees the presented controller, including Steam Input, browsers and Google's web tool for switching firmware. Uninstall before using that.
- Capture and Assistant have no counterpart in XInput. The DualShock 4 has no motion sensors, touchpad or light bar.
- Games see an ordinary controller, with no kernel code or injection involved. What anti-cheat makes of it is still not guaranteed.
- 64-bit Windows 11 only.

## Install

Download `WinStadia.zip` from the [releases](https://github.com/aisk/WinStadia/releases), unpack it and run the installer for the controller you want presented.

```powershell
powershell -ExecutionPolicy Bypass -File install.ps1 -Pad Xbox
powershell -ExecutionPolicy Bypass -File install.ps1 -Pad DualShock4
```

Without `-Pad` it installs the Xbox build. Only one can be installed at a time, installing one removes the other, so running the other command is also how to switch.

It elevates itself and needs no reboot. The package is signed during the install, with a certificate made on the spot that only this machine trusts and whose private key is deleted right after. If something holds the controller open, the driver cannot take over. Replug the controller then, or over Bluetooth switch Bluetooth off and on. If that is not enough, restart Windows.

`install.ps1 -Uninstall` brings back the inbox drivers and removes the certificate.

Releases are built by GitHub Actions, which `gh attestation verify WinStadia.zip --repo aisk/WinStadia` confirms.

## Build

Needs the Visual Studio C++ build tools and Windows SDK 10.0.26100. The build script fetches the NuGet WDK (about 110 MB) into `.wdk` on first run.

```powershell
powershell -ExecutionPolicy Bypass -File driver\build.ps1
powershell -ExecutionPolicy Bypass -File driver\install.ps1
```

## Troubleshooting

`status.ps1` sits next to the installer, in `driver` in a checkout. It reads the driver's state through a vendor feature report. That covers whether input arrives, whether the last rumble write failed and the last NTSTATUS from the side facing the controller, and over USB how often the input reader failed and how the driver recovered. With `-Watch` it prints the raw Stadia input reports. The controller has to be connected.

With the Xbox build rumble can only be tested through XInput, because xinputhid blocks HID output writes from above.

## License

GPLv3, see [LICENSE](LICENSE).
