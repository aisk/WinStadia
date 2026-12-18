# WinStadia

[English](README.md) | [简体中文](README.zh-CN.md) | 日本語 | [한국어](README.ko.md)

Bluetooth ファームウェアを入れた Google Stadia コントローラーを、Windows で Xbox コントローラーまたは DualShock 4 として認識させるドライバーです。USB と Bluetooth の両方に対応しています。コントローラーを認識しなかったりボタン配置がおかしくなったりする miHoYo のゲームのために作りましたが、XInput に対応したソフトならどれでも恩恵があります。

UMDF ドライバーなので、カーネルコードも test signing モードも常駐プロセスも要りません。XInput で使えるようにする定番の方法はカーネルの bus driver で仮想コントローラーを作ることですが、個人ではその署名が取れず、皆が使っていた ViGEmBus も保守が終わっています。

## 仕組み

Bluetooth 接続の Xbox コントローラーは HID ゲームパッドで、その HID stack の上に Windows 標準の filter driver である xinputhid が載り、XInput 機器に変換しています。WinStadia は Stadia コントローラーの HID stack の最下層に入る HID transport minidriver で、Bluetooth 接続の Xbox One S コントローラーと同じ ID、report descriptor、report を見せます。さらに Microsoft が本物向けの INF でしているのと同じように、INF で xinputhid を上に載せます。振動はこれと逆の経路で届きます。

DualShock 4 版は代わりに USB 接続の DualShock 4 として見せ、上には何も載せません。ゲームや Steam は raw HID として直接やり取りします。

どちらの版でも、上の HID class driver から本物の Stadia コントローラーは見えません。デバイスの ID、文字列、report descriptor を問い合わせられると、winstadia.dll は WinStadia が見せているコントローラーのものを返します。Stadia の input report は上に渡す前に一つずつその形式へ書き換え、ゲームが書き込む output report は Stadia の振動用レポートに変換し直します。

USB では hidusb を置き換え、WinUSB 経由で interrupt endpoint とやり取りします。Bluetooth では Windows 標準の HID over GATT ドライバーの上に載り、HID class driver と同じやり方でそこから input report を読み取ります。振動だけはこのドライバーを通さず、ドライバー自身が内部で使っている非公開の Bluetooth インターフェースを直接使います。

それぞれのドライバースタックをアプリ側から下へ並べると次のとおりです。

```mermaid
flowchart TB
    subgraph xbox["WinStadia Xbox 版"]
        direction TB
        x_app["ゲーム：XInput"] --> x_xi["xinputhid"] --> x_hid["hidclass"] --> x_umdf["mshidumdf"] --> x_ws["winstadia.dll<br/>report：Stadia → Xbox"]
        x_ws -->|USB| x_usb["WinUSB"] --> x_ccgp["usbccgp"]
        x_ws -->|Bluetooth| x_gatt["HidOverGatt.dll"] --> x_le["BthLEEnum"]
    end
    subgraph ds4["WinStadia DualShock 4 版"]
        direction TB
        d_app["ゲーム、Steam：raw HID"] --> d_hid["hidclass"] --> d_umdf["mshidumdf"] --> d_ws["winstadia.dll<br/>report：Stadia → DS4"]
        d_ws -->|USB| d_usb["WinUSB"] --> d_ccgp["usbccgp"]
        d_ws -->|Bluetooth| d_gatt["HidOverGatt.dll"] --> d_le["BthLEEnum"]
    end
    subgraph inbox["Windows 標準"]
        direction TB
        i_app["ゲーム：DirectInput、raw HID"] --> i_hid["hidclass"]
        i_hid -->|USB| i_usb["hidusb"] --> i_ccgp["usbccgp"]
        i_hid -->|Bluetooth| i_umdf["mshidumdf"] --> i_gatt["HidOverGatt.dll"] --> i_le["BthLEEnum"]
    end
    classDef winstadia stroke-width:3px
    class d_ws,x_ws winstadia
```

## ボタンの割り当て

| Stadia | Xbox | DualShock 4 |
|---|---|---|
| A, B, X, Y | 同じ | ×, ○, □, △ |
| L1, R1 | LB, RB | L1, R1 |
| L2, R2 | LT, RT | L2, R2 |
| スティック押し込み | 同じ | L3, R3 |
| Options（左） | View | SHARE |
| Menu（右） | Menu | OPTIONS |
| Stadia | Xbox ボタン | PS ボタン |
| Capture | 割り当てなし | タッチパッド押し込み |
| Assistant | 割り当てなし | 割り当てなし |

## 制限

- xinputhid が期待する report の形式は公開されていません。WinStadia は実機をそのまま真似ているだけなので、Windows Update で動かなくなる可能性があります。
- Bluetooth での振動は、非公開の Windows インターフェースを vtable のスロット位置で呼び出しています。build 26200 で割り出したもので、26220 と 26300 でも動作を確認済みです。こちらも Windows Update で動かなくなる可能性がありますが、有線接続には影響しません。
- WinStadia が見せるコントローラーは Steam Input やブラウザー、ファームウェアを切り替える Google の Web ツールも含め、あらゆるソフトから見えます。そのツールを使う前には WinStadia を削除してください。
- Capture と Assistant には XInput 側に対応するボタンがありません。DualShock 4 版にはモーションセンサー、タッチパッド、ライトバーがありません。
- ゲームからは普通のコントローラーに見え、カーネルコードも注入も使っていません。それでもチート対策がどう判定するかは保証できません。
- 64 ビット版 Windows 11 専用です。

## 導入

[Releases](https://github.com/aisk/WinStadia/releases) から `WinStadia.zip` を入手して展開し、見せたいコントローラーを指定して導入スクリプトを実行します。

```powershell
powershell -ExecutionPolicy Bypass -File install.ps1 -Pad Xbox
powershell -ExecutionPolicy Bypass -File install.ps1 -Pad DualShock4
```

`-Pad` を省略すると Xbox 版を導入します。同時に導入できるのは片方だけで、一方を導入するともう一方は削除されます。切り替えたいときは、もう一方のコマンドを実行するだけです。

管理者権限への昇格は自動で行われ、再起動も不要です。パッケージは導入時に署名します。証明書はその場で作成し、この PC だけが信頼するもので、秘密鍵は直後に削除します。コントローラーを何かが開いたままだと、ドライバーが入れ替われません。その場合はコントローラーを挿し直すか、Bluetooth 接続なら Bluetooth を一度切ってから入れ直してください。それでも駄目なら Windows を再起動してください。

`install.ps1 -Uninstall` を実行すると Windows 標準のドライバーに戻り、証明書も削除されます。

配布版は GitHub Actions でビルドしており、`gh attestation verify WinStadia.zip --repo aisk/WinStadia` で確認できます。

## ビルド

Visual Studio の C++ Build Tools と Windows SDK 10.0.26100 が必要です。ビルドスクリプトは初回実行時に NuGet 版の WDK（約 110 MB）を `.wdk` に取得します。

```powershell
powershell -ExecutionPolicy Bypass -File driver\build.ps1
powershell -ExecutionPolicy Bypass -File driver\install.ps1
```

## 問題の切り分け

`status.ps1` は導入スクリプトと同じ場所にあります（リポジトリでは `driver` 内）。vendor feature report を通じてドライバーの状態を読み出すもので、入力が届いているか、直近の振動の書き込みが失敗したか、コントローラー側との通信で最後に得た NTSTATUS、さらに USB 接続では 入力の読み取りが何回失敗し、どう復旧したかがわかります。`-Watch` を付けると、Stadia の生の input report を表示します。コントローラーを接続した状態で実行してください。

Xbox 版では xinputhid が上からの HID output の書き込みを遮断するため、振動は XInput 経由でしか試せません。

## ライセンス

GPLv3 です。詳しくは [LICENSE](LICENSE) を参照してください。
