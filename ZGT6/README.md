# ZGT6 接收板

独立接收工程，MCU 为 `STM32H723ZGT6`（LQFP144）。这是整个装置的**接收端采集主控**：ADS1256 两路交替采样，固件预留 AIN1 作为幅度检波电压输入、AIN2 作为后续扩展通道。当前工程没有实现发射端频率 DAC 编码、频率恢复或幅频曲线；AIN2 是否接入以及接收什么信号，必须等硬件方案确定后再配置。串口只用 USART2。

发射端是仓库根目录的 2017H 工程（AD9959 + AD8367），两块板通过射频线或 1.5 m 双绞线连接。

## 工程文件

- `ZGT6.ioc`：CubeMX 工程，MCU 为 STM32H723ZGTx，工具链 CMake。
- `Core/Src/main.c`：SPI1 / USART2 / GPIO / EXTI 初始化。
- `Core/Src/ads1256.c`：ADS1256 复位、寄存器校验、自校准、24 位读取。
- `Core/Src/adc_console.c`：串口命令与双通道报告。
- `cmake/`、`CMakeLists.txt`、`CMakePresets.json`：构建配置。

## 接线

| ADS1256 模块端 | H723ZGT6 或信号端 |
| --- | --- |
| `SCLK` | `PA5`（SPI1 SCK，1.25 MHz，Mode 1） |
| `DOUT` | `PA6`（SPI1 MISO） |
| `DIN` | `PA7`（SPI1 MOSI） |
| `CS` | `PC9`（空闲高电平） |
| `DRDY` | `PB0`（下降沿中断，EXTI0） |
| `SYNC` / `PDWN` | `PC6`（正常为高电平） |
| `RST` / `RESET` | `PC7`（正常为高电平） |
| `+5V` | 模块的稳压 5 V 电源，数字接口使用 3.3 V 电平 |
| `GND` | H723 `GND` 和电源地 |
| `AGND` | 接收端模拟电路信号地 |
| `AIN1` / `IN1` | 计划接 AD835 平方检波后低通输出；接线与量程需实测确认 |
| `AIN2` / `IN2` | 固件第二采样通道；目前未定义为频率输入，也没有已验证的频率恢复信号 |

两路均相对于 ADS1256 `AINCOM` 测量。沿用原模块时 `AINCOM` 由模块板接 `AGND`。更换模块时按实板原理图核对。

| 外设端 | H723ZGT6 |
| --- | --- |
| 3.3 V USB–TTL `RXD` | `PA2`（USART2 TX） |
| 3.3 V USB–TTL `TXD` | `PA3`（USART2 RX） |
| USB–TTL `GND` | `GND` |
| ST-LINK `SWDIO` | `PA13` |
| ST-LINK `SWCLK` | `PA14` |
| ST-LINK `GND` | `GND` |
| ST-LINK `VTref`（若有） | 目标板 `3.3V` |

## 环境准备

- **STM32CubeCLT 1.20.0**：自带 ARM GCC、CMake、Ninja，只需把这三个目录加进 PATH。
- **STM32CubeProgrammer**：烧录和校验。
- **STM32CubeMX 6.16.1**：只在需要改外设时用；打开 `ZGT6.ioc` 前确认固件包是 STM32Cube FW_H7 V1.12.1。

本机装在 `D:/STM32CubeCLT_1.20.0`，`.vscode/settings.json` 和 `.vscode/tasks.json` 里写死了这个路径，队友电脑不同的话要改成自己的。`build/` 不进仓库，编译后本地生成。

```
cmake --preset Debug
cmake --build --preset Debug --parallel 8
```

产物：`build/Debug/ZGT6.elf`、`ZGT6.hex`、`ZGT6.bin`。

## 烧录

在 VS Code 中打开 `ZGT6` 文件夹，按 `Ctrl+Shift+P`，选择 `Tasks: Run Task` → `STM32: Build and Flash (ST-LINK)`。任务会配置 Debug、编译、下载并校验 `ZGT6.hex`，最后复位接收板。

或直接在工程根目录运行 `cmake --preset Debug` / `cmake --build --preset Debug`，再用 STM32CubeProgrammer 的 ST-LINK/SWD 下载 `build/Debug/ZGT6.hex`。

## 首次上电的验证顺序

按这个顺序做，出问题好定位：

1. **只烧录、不接 ADS1256**：串口应能收到初始化提示，说明 USART2 和时钟正常。
2. **接 ADS1256**（5 V、共地、SPI1 三线、CS、DRDY、SYNC/RST 拉高）：发 `ADC STATUS`，应显示 **`ID=3`**、DRDY 计数持续增加。读不到 3 就停下来查：CS 是否一直为高、DRDY 有没有下降沿、SCLK 是不是 Mode 1、SYNC/RST 是否都接到 3.3 V。
3. **清零校验**：`AIN1`、`AIN2` 短接到 `AGND`，`ADC ON`，两路读数应接近 0 mV。
4. **已知直流校验**：用万用表确认过的 200 mV 和 500 mV 分别加到 `AIN1`、`AIN2`，读数应跟随；互换两路后读数也应互换。
5. **接模拟前端**：确认检波器输出无负压且不超 ADC 输入范围后，接低通输出到 `AIN1`。`AIN2` 暂不接未经确认的信号。

## 串口命令

串口使用 `115200 8N1`，关闭流控。命令末尾发送 CR 或 LF。

| 命令 | 功能 |
| --- | --- |
| `ADC STATUS` | 显示芯片 ID、参数、DRDY 计数及两路最近读数 |
| `ADC READ` | 显示两路最新的 `RAW`、`U`、`AGE`、`N` 和 `SAT` |
| `ADC ON` / `ADC OFF` | 开关每 200 ms 的双路串口报告，后台轮询持续进行 |
| `ADC INIT` | 复位模块、校验寄存器并重新执行芯片自校准 |
| `ADC VREF 2500` | 设置软件换算用的参考电压，单位 mV，按实测 `VREFP−VREFN` 填写 |

## 已知限制

- 默认 `VREF=2500mV`、PGA=1、输入缓冲关闭。`100 SPS` 是 ADC 数据率寄存器设定，两路交替采样，**实际每路更新速率低于 50 SPS**。
- 两路轮询读取，但只有在输入接线、参考电压和模拟地确认后，显示电压才有物理意义；AIN2 当前没有确定的系统用途。
- 两路均使用芯片自校准；旧板的外部 AIN1 校准系数（`9.615 mV / 1.004039`）在本工程中**未启用**。
- 没有实现频率编码/恢复、块平均、无丢样缓存和曲线输出；自动扫频与示波器 XY 显示尚未加入。
