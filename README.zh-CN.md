# WinStadia

[English](README.md) | 简体中文 | [日本語](README.ja.md) | [한국어](README.ko.md)

让 Google Stadia 手柄（需已刷蓝牙固件）在 Windows 上被识别为 Xbox 手柄或 DualShock 4，USB 和蓝牙都能用。最初是为米哈游的游戏做的，这些游戏要么不认 Stadia 手柄，要么按键错乱；不过凡是走 XInput 的程序都能用上。

这是一个 UMDF 驱动：没有内核代码，不用开 test signing 模式，也没有后台进程。实现 XInput 的常规做法是由内核 bus driver 虚拟出一个手柄，但个人开发者没法给这类驱动签名；而大家一直在用的 ViGEmBus 也已经停止维护。

## 原理

蓝牙 Xbox 手柄本质上就是 HID 手柄，靠系统自带的 filter driver xinputhid 挂在它的 HID stack 上层，把它变成 XInput 设备。WinStadia 是一个 HID transport minidriver，位于 Stadia 手柄 HID stack 的最底层，对上呈现蓝牙 Xbox One S 手柄的 ID、report descriptor 和 report；它的 INF 也像微软给真手柄写的 INF 那样，把 xinputhid 装到上层。震动则沿反方向传下来。

DualShock 4 版改为呈现一个 USB 连接的 DualShock 4，上层什么也不挂，游戏和 Steam 直接按 raw HID 与它通信。

两个版本里，上层的 HID class driver 都接触不到真正的 Stadia 手柄。它查询设备的 ID、字符串和 report descriptor 时，winstadia.dll 都用被呈现手柄的那一份来回答；Stadia 的每个 input report 在往上传之前，都会被改写成被呈现手柄的格式，游戏写下来的 output report 则被转换回 Stadia 的震动报告。

走 USB 时，它取代 hidusb，通过 WinUSB 读写 interrupt endpoint。走蓝牙时，它位于系统自带的 HID over GATT 驱动之上，像 HID class driver 一样从中读取 input report。震动则绕开这个驱动，直接走它自己内部使用的那个私有蓝牙接口。

三种情况下的驱动栈，从应用往下：

```mermaid
flowchart TB
    subgraph xbox["WinStadia Xbox 版"]
        direction TB
        x_app["游戏：XInput"] --> x_xi["xinputhid"] --> x_hid["hidclass"] --> x_umdf["mshidumdf"] --> x_ws["winstadia.dll<br/>report：Stadia 转 Xbox"]
        x_ws -->|USB| x_usb["WinUSB"] --> x_ccgp["usbccgp"]
        x_ws -->|Bluetooth| x_gatt["HidOverGatt.dll"] --> x_le["BthLEEnum"]
    end
    subgraph ds4["WinStadia DualShock 4 版"]
        direction TB
        d_app["游戏、Steam：raw HID"] --> d_hid["hidclass"] --> d_umdf["mshidumdf"] --> d_ws["winstadia.dll<br/>report：Stadia 转 DS4"]
        d_ws -->|USB| d_usb["WinUSB"] --> d_ccgp["usbccgp"]
        d_ws -->|Bluetooth| d_gatt["HidOverGatt.dll"] --> d_le["BthLEEnum"]
    end
    subgraph inbox["系统自带驱动"]
        direction TB
        i_app["游戏：DirectInput、raw HID"] --> i_hid["hidclass"]
        i_hid -->|USB| i_usb["hidusb"] --> i_ccgp["usbccgp"]
        i_hid -->|Bluetooth| i_umdf["mshidumdf"] --> i_gatt["HidOverGatt.dll"] --> i_le["BthLEEnum"]
    end
    classDef winstadia stroke-width:3px
    class d_ws,x_ws winstadia
```

## 按键映射

| Stadia | Xbox | DualShock 4 |
|---|---|---|
| A、B、X、Y | 相同 | ×、○、□、△ |
| L1、R1 | LB、RB | L1、R1 |
| L2、R2 | LT、RT | L2、R2 |
| 摇杆按下 | 相同 | L3、R3 |
| Options 键（左） | 视图键 | Share 键 |
| Menu 键（右） | 菜单键 | Options 键 |
| Stadia 键 | Xbox 键 | PS 键 |
| 截图键 | 无映射 | 触摸板按下 |
| Assistant 键 | 无映射 | 无映射 |

## 限制

- xinputhid 要求的 report 格式没有公开文档，WinStadia 是照着真手柄抄的，Windows 更新后可能失效。
- 蓝牙震动是按 vtable 槽位调用 Windows 的一个私有接口，槽位在 build 26200 上逆向得出，在 26220 和 26300 上实测可用。Windows 更新同样可能让它失效；有线连接不受影响。
- 所有程序看到的都是模拟出来的手柄，包括 Steam Input、浏览器，以及 Google 用来切换固件的网页工具。用那个工具之前请先卸载本驱动。
- 截图键和 Assistant 键在 XInput 里没有对应按键。DualShock 4 版没有体感、触摸板和灯条。
- 游戏看到的只是一个普通手柄，不涉及内核代码或注入，但反作弊会怎么判定仍无法保证。
- 仅支持 64 位 Windows 11。

## 安装

从 [Releases](https://github.com/aisk/WinStadia/releases) 下载 `WinStadia.zip`，解压后按想要模拟的手柄运行对应命令。

```powershell
powershell -ExecutionPolicy Bypass -File install.ps1 -Pad Xbox
powershell -ExecutionPolicy Bypass -File install.ps1 -Pad DualShock4
```

不带 `-Pad` 时默认装 Xbox 版。两个版本同时只能装一个，装其中一个会自动卸掉另一个，所以想切换时直接运行另一条命令即可。

安装脚本会自动申请管理员权限，无需重启。安装时会现场给驱动包签名：证书在本机临时生成、只被本机信任，私钥用完立即删除。如果手柄正被别的程序占用，驱动就无法接管，这时重新插拔手柄；蓝牙连接则把蓝牙关掉再打开。还不行就重启 Windows。

`install.ps1 -Uninstall` 会恢复系统自带驱动并删除证书。

Release 由 GitHub Actions 构建，可用 `gh attestation verify WinStadia.zip --repo aisk/WinStadia` 验证。

## 构建

需要 Visual Studio C++ 生成工具和 Windows SDK 10.0.26100。构建脚本首次运行时会把 NuGet 版 WDK（约 110 MB）下载到 `.wdk`。

```powershell
powershell -ExecutionPolicy Bypass -File driver\build.ps1
powershell -ExecutionPolicy Bypass -File driver\install.ps1
```

## 故障排查

`status.ps1` 和安装脚本放在一起，在源码仓库里则位于 `driver` 目录。它通过一个厂商自定义的 feature report 读取驱动状态，包括：是否收到输入、上一次震动写入是否失败、面向手柄一侧最近一次的 NTSTATUS，以及 USB 下读取输入失败的次数和驱动是如何恢复的。加 `-Watch` 会打印 Stadia 的原始 input report。运行时手柄需要处于连接状态。

Xbox 版只能通过 XInput 测试震动，因为 xinputhid 会拦截上层发来的 HID output 写入。

## 许可证

GPLv3，详见 [LICENSE](LICENSE)。
