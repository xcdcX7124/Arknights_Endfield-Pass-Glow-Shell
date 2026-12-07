# 终末地通行证 发光壳 / Arknights: Endfield Pass Glow Shell

> 一块会「感知运动」的通行证：晃动即亮，静止自动进入低功耗模式，手机可实时调灯效与灵敏度。
> 主控 STM32F103 + FreeRTOS，实测静止待机最低 **0.8 mA**。

![MCU](https://img.shields.io/badge/MCU-STM32F103C8-3b6ea5)
![RTOS](https://img.shields.io/badge/RTOS-FreeRTOS-1f7a4d)
![IDE](https://img.shields.io/badge/IDE-Keil%20MDK5%20(AC5)-c05a1e)
![License](https://img.shields.io/badge/Code%20License-MIT-lightgrey)
![Hardware](https://img.shields.io/badge/Hardware%20License-CERN--OHL--S%20v2-blue)

---

## 效果展示

| 成品正面 | 手持视角 |
|---|---|
| ![成品正面](docs/images/photo-front.jpg) | ![手持视角](docs/images/photo-angle.jpg) |

| 点亮状态 | 内部结构 |
|---|---|
| ![点亮状态](docs/images/photo-lit.jpg) | ![内部结构](docs/images/photo-inside.jpg) |

*黑色外壳 + 黄绿色端头丝印 `ENDFIELD` / `ARKNIGHTS`，亚克力窗口内是通行证立绘；点亮时整块面板透光，背面打开可见锂电池、主控板与蓝牙模块。*


---

## 项目简介

一个可用于《明日方舟：终末地》通行证的**自发光保护壳（二次创作道具）**。它在保护通行证不被刮花损坏的同时实现了跟随书包晃动进行闪烁：

- MPU6050 通过**硬件运动中断**判断是否被移动，通过 EXTI 触发一次呼吸灯动画；
- 动画结束后若保持静止且蓝牙关闭，MCU 进入 **STOP 模式**，尽可能地降低功耗延长续航；
- 通过 BLE 串口可以从手机/上位机改灯效参数，参数保存在片内 Flash，**掉电也不丢失**；
- 单键长按 1 s 开关蓝牙，允许参数自定义的同时避免了蓝牙模块常开的功耗，避免平时白耗电。

本项目基于 FreeRTOS 运行，稳态约 6 个任务并存，除模式 2 常亮外全部由中断通知或信号量驱动，没有空转轮询。

---

## 功能特性

| 功能 | 说明 |
|---|---|
| 运动感应亮灯 | MPU6050 硬件运动中断（PA9）→ 呼吸灯爬升 + 下降 |
| 三种灯效模式 | `0` 运动检测闪烁 / `1` 持续闪烁 / `2` 常亮 |
| 蓝牙调参 | 上位机/手机端改最大/最小亮度、单次时长、间隔、次数、灵敏度 |
| 参数掉电保存 | 片内 Flash 双页环形日志 + CRC，写入失败不影响上一版配置 |
| 长按开关蓝牙 | 1 s 长按切换，50 ms 消抖、300 ms 防重入 |
| STOP 低功耗 | 动画结束且蓝牙关闭时进入，静止待机最低 0.8 mA |
| 调试灯反馈 | PC13 在收到参数包后闪 3 次，提高用户体验 |

---

## 硬件设计

### 引脚分配

| 功能 | 引脚 | 配置 | 备注 |
|---|---|---|---|
| LED PWM | **PB5** | 复用推挽 | TIM3_CH2，部分重映射；72 MHz / 720 / 100 → **1 kHz PWM** |
| MPU6050 SCL | **PB10** | 复用开漏 | I2C2 硬件外设 |
| MPU6050 SDA | **PB11** | 复用开漏 | I2C2 硬件外设 |
| MPU6050 INT | **PA9** | 下拉输入 | EXTI9，**上升沿**触发 |
| 蓝牙 TX | **PB6** | 复用推挽 | USART1 重映射 |
| 蓝牙 RX | **PB7** | 上拉输入 | USART1 重映射 |
| 蓝牙 RST | **PB8** | 开漏输出 | 拉低 3 s 后释放完成唤醒 |
| 蓝牙开关按键 | **PB9** | 下拉输入 | 按键接 3V3，长按 1 s，**轮询**读取不走中断 |
| 调试指示灯 | **PC13** | 推挽输出 | 低电平点亮 |

> MPU6050 走的是**硬件 I2C2**，不是软件模拟。早期曾出现整包数据读成 `-11823` 的通讯异常，最终通过「I2C 互斥锁 + AF/BERR/ARLO/OVR 错误检查 + 总线超时复位」解决，细节见 [DevNote.txt](DevNote.txt)。

### 结构与尺寸

| 项目 | 数值 |
|---|---|
| 外形（ver1.0 建模） | 长 120.447 mm × 宽 17.146 mm × 高 7.2 mm |
| 电池 | 500 mAh，6 mm × 14 mm × 52 mm |
| 顶盖 | 双层亚克力（底层遮光贴图 + 顶层透明面板） |

### 硬件文件

| 内容 | 位置 |
|---|---|
| Gerber、BOM、嘉立创工程 | [`JLC/PCB/`](JLC/PCB/) |
| 3D 模型（STL ver1.0 / ver2.0） | [`JLC/3D/`](JLC/3D/) |
| 亚克力面板 SVG / PNG / PSD | [`JLC/3D/亚克力设计/`](JLC/3D/亚克力设计/) |
| 引脚定义原始记录 | [`PinLayout.txt`](PinLayout.txt) |

---

## 软件架构

### 运行环境

| 项 | 值 |
|---|---|
| MCU | STM32F103C8（Cortex-M3，64 KB Flash / 20 KB RAM） |
| 系统时钟 | 72 MHz（STOP 唤醒后调用 `SystemInit()` 重新恢复） |
| RTOS | FreeRTOS，`heap_4`，堆 17 KB，Tick 1 kHz，**Tickless Idle已启用** |
| 外设库 | STM32F10x 标准外设库（`USE_STDPERIPH_DRIVER`） |
| 编译器 | Keil MDK5 + ARMCC **V5.06 update 7（AC5）**，工程 `uAC6 = 0` |
| 占用（最近一次构建） | Code 24 544 B / RO 732 B / RW 256 B / ZI 19 344 B |

### 任务表

| 任务 | 优先级 | 栈 | 触发方式 | 职责 |
|---|---|---|---|---|
| `MPU6050_Motion` | 2 | 512 | EXTI9 任务通知 | 读 `INT_STATUS`，确认运动事件后通知灯效任务 |
| `LED_Ctrl_Mode0` | 2 | 512 | 运动任务通知 | 呼吸灯动画，结束时尝试进 STOP |
| `LED_Ctrl_Mode1` | 2 | 512 | 直接运行 | 无限循环呼吸 |
| `LED_Ctrl_Mode2` | 2 | 512 | 直接运行 | 常亮（10 ms 轮询按键） |
| `Bluetooth_Transmit` | 2 | 512 | 串口包通知 / 3 s 超时 | 解析指令、回传配置、触发延迟落盘 |
| `Bluetooth_PowerOnTask` | 2 | 512 | 上电运行 2 s 后 | 发 `AT+PWRM` 让模块休眠，最多重试 10 次后自删除 |
| `Bluetooth_WakeupTask` | 2 | 512 | 长按通知 | 唤醒（RST 拉低 3 s）/ 休眠（等 `AT+PWRM` 回 OK） |
| `Bluetooth_ModeSwitchTask` | 3 | 512 | 收到 `key,mode` | 删除旧的灯效任务，按新模式重建 |
| `LED_PC13` | 2 | 256 | 收包通知 | 闪 3 次作为参数已生效的提示 |

三个 `LED_Ctrl_Mode*` 任务**同时只会存在一个**，切换模式时由 `Bluetooth_ModeSwitchTask` 删除重建。

### 关键设计点

**1. 运动检测参数**（`MPU6050.h`）

| 寄存器 | 值 | 含义 |
|---|---|---|
| `MOT_THR` | `0x08`（可被 `sens` 指令覆盖） | 1 LSB = 1 mg，即默认 **8 mg** |
| `MOT_DUR` | `0x64` | 1 LSB = 1 ms，即 **100 ms** |
| `MOT_COUNT` | `0x01` | 非合格采样时计数 -1 |
| `ACCEL_CONFIG` | `0x19` | AFS_SEL=3（±16 g），DHPF 开启 5 Hz |
| `PWR_MGMT_1` | `0x08` | TEMP_DIS=1，CLKSEL=0（内部 8 MHz 振荡） |
| `PWR_MGMT_2` | `0x07` | **仅关陀螺仪三轴**，加速度计三轴全开（运动检测走 DHPF 通路） |

> 上述阈值为寄存器默认值附近的经验值，可按需用 `sens` 指令调整。

**2. STOP 模式进出**（`LED_EnterStopMode()`）

退出条件全部满足才进入：灯效模式为 0 + 动画已结束 + 蓝牙未开 + 不在唤醒流程中。进入前依次检查：

1. PWM 占空比清零；
2. `ConfigStore_FlushPending()` 把延迟保存的配置落盘，防掉电丢失；
3. 读清 MPU6050 的 `INT_STATUS`，保证 STOP 期间 INT 保持低电平，下一次运动才能产生新上升沿；
4. 清 EXTI9 pending，避免被残留中断立刻唤醒；
5. `vTaskSuspendAll()` → `PWR_EnterSTOPMode(PWR_Regulator_LowPower, WFI)`；
6. 被 PA9 上升沿唤醒后先调用 `SystemInit()` 唤醒，再调用 `xTaskResumeAll()`恢复任务调度。

**3. 配置存储**（`ConfigStore`）

Flash 末尾划出 2 × 1 KB 两页做**环形日志**。每次保存追加一条记录：`Magic + Seq + Version + data + CRC + ValidFlag`，其中 **ValidFlag 最后单独写入** —— 只有整条记录写完才会变成有效，因此写入过程中掉电不会污染上一版配置；加载时取 Seq 更新的那条，页切换时先擦另一页。

---

## 蓝牙控制协议

**物理层**：USART1，9600 bps，8N1，无流控，**重映射**到 PB6/PB7。

**帧格式**：`[` 开始，`]` 结束，中间为 ASCII 逗号分隔字段。蓝牙模块工作在**串口透传模式**，上位机/手机端直接把参数整帧写到串口即可，稳定可靠。

### 下发指令

| 指令 | 作用 | 取值范围 |
|---|---|---|
| `[key,mode]` | 切换灯效模式（循环 0 → 1 → 2 → 0） | — |
| `[slider,max,<v>]` | 呼吸灯最大亮度 | 0 – 100 |
| `[slider,min,<v>]` | 呼吸灯最小亮度 | 0 – 100（自动夹在 max 以下） |
| `[slider,last,<v>]` | 单次爬升/下降时长 | 单位 0.1 s |
| `[slider,gap,<v>]` | 每轮之间的间隔 | 单位 0.1 s |
| `[slider,cot,<v>]` | 一轮闪烁的次数 | ≥ 0 |
| `[slider,sens,<v>]` | MPU6050 运动阈值 `MOT_THR` | 0 – 255（越大越不灵敏） |

> 时长换算：单段（min → max）耗时 ≈ `last × 100 ms`，间隔 = `gap × 100 ms`。例如 `last=10`、`max-min=50` 时，每一级 PWM 步进约 20 ms，整段约 1 s。

### 回传

每处理完一帧，回传一行当前完整配置（`\r\n` 结尾）：

```
mode=0;max=50;min=0;last=10;gap=0;cot=3;sens=8
```

字段与上表一一对应，可直接被上位机解析后回填 UI。

### 交互示例

```
手机 → 设备:  [slider,max,80]
设备 → 手机:  mode=0;max=80;min=0;last=10;gap=0;cot=3;sens=8
手机 → 设备:  [key,mode]
设备 → 手机:  mode=1;max=80;min=0;last=10;gap=0;cot=3;sens=8
```

参数改动后**不会立刻写 Flash**，而是延迟 3 s 合并成一次写入（期间有新改动则重新计时）；进入 STOP 或关机流程时会强制落盘。

---

## 快速开始

### 1. 环境

- Keil MDK 5 + **ARM Compiler 5（AC5）**。工程 `uAC6 = 0`，用 AC6 需自行适配；
- 安装 `Keil.STM32F1xx_DFP` 器件包（器件选 **STM32F103C8**）；
- 下载器：ST-Link（SWD），工程内已带 `DebugConfig/Target_1_STM32F103C8_1.0.0.dbgconf`。

### 2. 编译烧录

```
打开 project.uvprojx → Target 1 → F7 编译 → F8 下载
```

当前构建结果：`Code=24544  RO-data=732  RW-data=256  ZI-data=19344`。

### 3. 上电自检

| 现象 | 含义 |
|---|---|
| PC13 保持熄灭 | 正常（低电平点亮，仅在收到参数包时闪 3 次） |
| 上电约 2 s 内蓝牙切换无反应 | `Bluetooth_PowerOnTask` 正在给模块发 `AT+PWRM` |
| 晃动 → 呼吸灯亮一次后熄灭 | 运动检测正常，动画结束后已进 STOP |
| 长按 1 s → 灯闪 2 次 | 蓝牙开关已切换（开或关都有反馈） |

### 4. 首次使用建议

1. 先不接蓝牙，晃动确认灯效与灵敏度是否可接受；
2. 手机连上模块后发 `[key,mode]` 确认回包，再逐个调参数。
3. 感觉灵敏度不合适时，用 `sens` 指令调整（值越大越不灵敏，默认 8）；

---

## 功耗优化记录

测试条件：万用表串在电池正极，通过电池向GPIO进行外部供电。数值为原始开发记录，非精密仪器数据。

| 阶段 | 静止待机 | LED 最亮 |
|---|---|---|
| 初版（OLED + 陀螺仪 + 温度计全开） | 58 – 59 mA | 81 mA |
| 注释 `OLED_Init()` | 无变化 | 74 mA |
| 关陀螺仪/温度计、LED 任务改阻塞、开 Tickless | 37 – 45 mA | 68 mA |
| 关 APB1 / TIM2 时钟 | 34 – 36 mA | 67 mA |
| 拔掉 ST-Link（关键一步） | **14.2 mA** | 49 mA |
| 引入 STOP 模式 | **0.8 mA** | — |

踩过的坑：

- **0.8 mA → 3 mA 回退**：开过一次蓝牙后待机功耗再也降不下来。原因是 UART 时钟关得比 `AT+PWRM` 指令发完更早，模块没真正休眠。改成等 `TC` 标志 + 等模块回 `OK` 再关时钟后恢复。
- **MPU6050 整包读成 -11823**：I2C 通讯异常。加互斥锁后大幅缓解，最终靠错误标志检查与总线超时复位彻底解决。
- **面包板干扰**：早期偶发卡死有一部分来自面包板接触电阻，不能全归因于代码。

---

## 目录结构

```
├─ User/            main.c（全部任务与逻辑）、中断向量表、外设配置头
├─ Hardware/        MPU6050 / BT311 蓝牙 / LED / ConfigStore 驱动
├─ FreeRTOS/        内核源码 + CM3 移植层 + FreeRTOSConfig.h
├─ Library/         STM32F10x 标准外设库
├─ Startup/         启动文件 startup_stm32f10x_md.s 与 CMSIS
├─ System/          （空目录，保留位）
├─ JLC/
│  ├─ PCB/          Gerber、BOM、嘉立创工程 .epro2
│  └─ 3D/           STL 模型、亚克力面板源文件（SVG/PNG/PSD）
├─ Objects/         Keil 编译产物（已在 .gitignore 排除）
├─ Listings/        Keil 列表文件（已在 .gitignore 排除）
├─ DebugConfig/     Keil 调试器配置
├─ docs/images/     README 用图
├─ DevNote.txt      开发手记：功耗、结构、踩坑的原始时间线
└─ PinLayout.txt    引脚分配速查
```


---

## 已知问题与 TODO

| 问题 | 现状 | 解决思路 | 
|---|---|---|
| 按键结构不牢固，集成度不够高 | 按钮暂无合适固定结构，MPU6050因设计顺序原因采用飞线，未能集成到PCB | 第二个版本需重新设计PCB排布，提高集成度 |
| 3D打印模型存在装配公差 | 高仿通行证与官方尺寸有差异，右侧斜角、Type-C 开口、开关位均需手工打磨 | 改进现有3D模型，重新测量尺寸并作修改提高适配性 |
| RAM 余量低 | 当前 RAM 余量不足 1 KB | 加功能前需先优化栈/堆或裁剪 FreeRTOS 组件 |
| 无专用软件/小程序 | 目前只能使用蓝牙串口小程序使用，用户体验一般 | 后续单独开发软件/小程序并针对性进行易用性优化 |
| 无固件升级 | 目前只能 SWD 烧录，没有 IAP/DFU | 专用软件/小程序后加入OTA功能实现固件更新 |
| 蓝牙模块开关靠轮询 | 因为PCB走线限制无法启用EXTI，当前在灯效任务中采用10 ms 轮询实现功能 | 后续优化PCB、更改引脚后启用EXTI外部中断 |

---

## 致谢

- **江协科技（江科大）** —— STM32、MPU6050 读写与蓝牙串口部分的入门参考
- **FreeRTOS** 与 **ST STM32F10x 标准外设库**
- 最小系统板设计参考：[oshwhub @hrs67/stm32-minimum-board](https://oshwhub.com/hrs67/stm32-minimum-board)
- 亚克力面板美术素材：ICON/LOGO 取自《明日方舟：终末地》官网；MAIN-LOGO 为 **@陈谈（森空岛）/ @锦州南阳餐馆（Bilibili）** 依原素材重绘，非官方素材

> 本项目为**非官方二次创作**，与鹰角网络及《明日方舟：终末地》官方无关，仅供学习与个人收藏交流。游戏相关名称、图标、标识版权归原权利人所有。

---

## License

Copyright (c) 2026 **xcdcX7124**

| 范围 | 许可 |
|---|---|
| 固件源码（`User/`、`Hardware/` 等） | **MIT**，全文见 [LICENSE](LICENSE) |
| 硬件设计文件（`JLC/` 下原理图、PCB、Gerber、BOM、3D 模型、亚克力面板） | **CERN-OHL-S v2**，全文见 [LICENSE-hardware](LICENSE-hardware) |

> **硬件文件采用强互惠许可**：可以复刻、修改，也可以商业制造与销售，但修改后的设计文件必须以同一许可（CERN-OHL-S）公开，并在分发产品时提供 Complete Source。
>
> **禁止以本项目名义进行商业宣传**：不得使用本项目名称、作者 ID、本仓库链接作为商品卖点、店铺宣传、众筹或带货页面的背书，也不得暗示本项目作者的参与或认可。事实性说明（如「基于 xcdcX7124 的开源设计复刻」）不在此限。
>
> 游戏相关名称、图标与标识版权归鹰角网络所有，不包含在上述任何许可范围内。
