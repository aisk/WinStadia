# WinStadia

[English](README.md) | [简体中文](README.zh-CN.md) | [日本語](README.ja.md) | 한국어

블루투스 펌웨어를 올린 Google Stadia 컨트롤러를 Windows에서 Xbox 컨트롤러나 DualShock 4로 인식시킵니다. USB와 블루투스 모두 지원합니다. 컨트롤러를 아예 인식하지 못하거나 버튼을 엉뚱하게 받아들이는 miHoYo 게임 때문에 만들었지만, XInput을 쓰는 게임이라면 어디서든 효과가 있습니다.

UMDF 드라이버라서 커널 코드도, 테스트 서명 모드도, 백그라운드 프로세스도 필요 없습니다. XInput 장치로 보이게 하는 흔한 방법은 커널 버스 드라이버로 가상 컨트롤러를 만드는 것인데, 이런 드라이버는 개인이 서명할 수 없고, 다들 쓰던 ViGEmBus는 더 이상 유지보수되지 않습니다.

## 작동 방식

블루투스로 연결한 Xbox 컨트롤러는 HID 게임패드이고, 그 HID stack 위에 올라가는 Windows 기본 필터 드라이버 xinputhid가 이를 XInput 장치로 바꿔 줍니다. WinStadia는 Stadia 컨트롤러의 HID stack 맨 아래에 자리 잡는 HID transport minidriver입니다. 블루투스 Xbox One S 컨트롤러의 ID, report descriptor, report를 그대로 내보내고, Microsoft가 정품 컨트롤러용 INF에서 하듯 INF로 xinputhid를 그 위에 올립니다. 진동은 이 경로를 거꾸로 거쳐 전달됩니다.

DualShock 4 빌드는 대신 USB DualShock 4로 보이며, 위에는 아무것도 올리지 않습니다. 게임과 Steam은 raw HID로 직접 통신합니다.

두 빌드 모두 위쪽의 HID class driver는 실제 Stadia 컨트롤러를 보지 못합니다. 장치의 ID, 문자열, report descriptor를 물어 오면 winstadia.dll이 흉내 내는 컨트롤러의 것으로 대답합니다. Stadia의 input report는 위로 올리기 전에 하나하나 그 컨트롤러의 형식으로 바꾸고, 게임이 쓰는 output report는 다시 Stadia의 진동 보고서로 바꿉니다.

USB에서는 hidusb를 대신해 WinUSB로 interrupt endpoint와 통신합니다. 블루투스에서는 Windows 기본 HID over GATT 드라이버 위에 올라가, HID class driver가 하는 방식대로 거기서 input report를 읽어 옵니다. 진동은 이 드라이버를 거치지 않고, 이 드라이버가 내부에서 쓰는 비공개 블루투스 인터페이스로 직접 보냅니다.

각 경우의 드라이버 스택을 애플리케이션부터 아래로 나타내면 다음과 같습니다.

```mermaid
flowchart TB
    subgraph xbox["WinStadia Xbox 빌드"]
        direction TB
        x_app["게임: XInput"] --> x_xi["xinputhid"] --> x_hid["hidclass"] --> x_umdf["mshidumdf"] --> x_ws["winstadia.dll<br/>report: Stadia → Xbox"]
        x_ws -->|USB| x_usb["WinUSB"] --> x_ccgp["usbccgp"]
        x_ws -->|Bluetooth| x_gatt["HidOverGatt.dll"] --> x_le["BthLEEnum"]
    end
    subgraph ds4["WinStadia DualShock 4 빌드"]
        direction TB
        d_app["게임, Steam: raw HID"] --> d_hid["hidclass"] --> d_umdf["mshidumdf"] --> d_ws["winstadia.dll<br/>report: Stadia → DS4"]
        d_ws -->|USB| d_usb["WinUSB"] --> d_ccgp["usbccgp"]
        d_ws -->|Bluetooth| d_gatt["HidOverGatt.dll"] --> d_le["BthLEEnum"]
    end
    subgraph inbox["Windows 기본 드라이버"]
        direction TB
        i_app["게임: DirectInput, raw HID"] --> i_hid["hidclass"]
        i_hid -->|USB| i_usb["hidusb"] --> i_ccgp["usbccgp"]
        i_hid -->|Bluetooth| i_umdf["mshidumdf"] --> i_gatt["HidOverGatt.dll"] --> i_le["BthLEEnum"]
    end
    classDef winstadia stroke-width:3px
    class d_ws,x_ws winstadia
```

## 버튼 매핑

| Stadia | Xbox | DualShock 4 |
|---|---|---|
| A, B, X, Y | 동일 | ×, ○, □, △ |
| L1, R1 | LB, RB | L1, R1 |
| L2, R2 | LT, RT | L2, R2 |
| 스틱 누르기 | 동일 | L3, R3 |
| Options (왼쪽) | View | Share |
| Menu (오른쪽) | Menu | Options |
| Stadia | Xbox 버튼 | PS |
| Capture | 매핑 없음 | 터치패드 클릭 |
| Assistant | 매핑 없음 | 매핑 없음 |

## 제한 사항

- xinputhid가 기대하는 report 형식은 문서화되어 있지 않습니다. WinStadia는 실제 컨트롤러를 그대로 따라 한 것이라 Windows 업데이트로 동작하지 않게 될 수 있습니다.
- 블루투스 진동은 Windows 비공개 인터페이스를 vtable 슬롯 번호로 호출합니다. 빌드 26200에서 알아냈고 26220과 26300에서 동작을 확인했습니다. 이 부분도 Windows 업데이트로 깨질 수 있지만, 유선 연결에는 영향이 없습니다.
- Steam Input, 브라우저, 펌웨어를 바꾸는 Google 웹 도구를 포함해 모든 프로그램에 WinStadia가 보여 주는 컨트롤러로 보입니다. 그 도구를 쓰기 전에는 먼저 제거하세요.
- Capture와 Assistant는 XInput에 대응하는 버튼이 없습니다. DualShock 4 빌드에는 모션 센서, 터치패드, 라이트 바가 없습니다.
- 커널 코드나 인젝션 없이 게임에는 평범한 컨트롤러로 보입니다. 그래도 안티치트가 이를 어떻게 판단할지는 보장할 수 없습니다.
- 64비트 Windows 11 전용입니다.

## 설치

[릴리스](https://github.com/aisk/WinStadia/releases)에서 `WinStadia.zip`을 받아 압축을 풀고, 원하는 컨트롤러에 맞는 명령으로 설치하세요.

```powershell
powershell -ExecutionPolicy Bypass -File install.ps1 -Pad Xbox
powershell -ExecutionPolicy Bypass -File install.ps1 -Pad DualShock4
```

`-Pad`를 생략하면 Xbox 빌드가 설치됩니다. 한 번에 하나만 설치할 수 있고 하나를 설치하면 다른 하나는 제거되므로, 전환할 때도 다른 쪽 명령을 실행하면 됩니다.

관리자 권한은 스스로 요청하며 재부팅은 필요 없습니다. 패키지는 설치 과정에서 서명됩니다. 이때 쓰는 인증서는 그 자리에서 만들어 이 PC에서만 신뢰하며, 개인 키는 서명 직후 삭제합니다. 다른 프로그램이 컨트롤러를 붙잡고 있으면 드라이버가 넘겨받지 못합니다. 그럴 때는 컨트롤러를 다시 연결하거나, 블루투스라면 블루투스를 껐다 켜세요. 그래도 안 되면 Windows를 재시작하세요.

`install.ps1 -Uninstall`을 실행하면 Windows 기본 드라이버로 되돌리고 인증서를 삭제합니다.

릴리스는 GitHub Actions에서 빌드되며, `gh attestation verify WinStadia.zip --repo aisk/WinStadia`로 확인할 수 있습니다.

## 빌드

Visual Studio C++ 빌드 도구와 Windows SDK 10.0.26100이 필요합니다. 빌드 스크립트를 처음 실행하면 NuGet WDK(약 110 MB)를 `.wdk`에 받아 옵니다.

```powershell
powershell -ExecutionPolicy Bypass -File driver\build.ps1
powershell -ExecutionPolicy Bypass -File driver\install.ps1
```

## 문제 해결

`status.ps1`은 설치 스크립트와 같은 폴더에 있고, 소스 체크아웃에서는 `driver` 폴더에 있습니다. vendor feature report로 드라이버 상태를 읽어서 입력이 들어오는지, 마지막 진동 쓰기가 실패했는지, 컨트롤러 쪽에서 받은 마지막 NTSTATUS가 무엇인지 보여 줍니다. USB에서는 입력 읽기가 몇 번 실패했고 드라이버가 어떻게 복구했는지도 알려 줍니다. `-Watch`를 붙이면 Stadia의 raw input report를 출력합니다. 컨트롤러가 연결되어 있어야 합니다.

Xbox 빌드에서는 xinputhid가 위쪽에서 오는 HID output 쓰기를 막기 때문에, 진동은 XInput으로만 테스트할 수 있습니다.

## 라이선스

GPLv3. [LICENSE](LICENSE)를 참고하세요.
