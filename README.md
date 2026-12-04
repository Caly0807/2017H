# 2017H 远程幅频特性测试装置

2017 年全国大学生电子设计竞赛本科组 H 题。装置由两块独立的板子组成，中间通过射频线（调通后换成 1.5 m 双绞线）连接。

| 目录 | 主控 | 角色 | 主要器件 |
| --- | --- | --- | --- |
| 仓库根目录 | STM32H743VGT6 | **发射端**：信号源、放大器控制、频率信息编码 | AD9959（DDS）、AD8367（放大器）、W5500（发挥 3 用） |
| [`ZGT6/`](ZGT6/README.md) | STM32H723ZGT6 | **接收端采集主控**：ADS1256 双通道采集 | ADS1256；检波器输入按硬件方案确认 |

接收端是独立工程，有自己的 `CMakeLists.txt`、`.ioc` 和 README，与根目录发射端工程互不影响。系统现状与完整数据流说明见 [`docs/system-architecture.md`](docs/system-architecture.md)。

## 快速上手（队友第一次拿到仓库）

```powershell
git clone https://github.com/T-Darren/2017H.git
cd 2017H
```

1. **装工具链**：STM32CubeCLT 1.20.0（自带 ARM GCC、CMake、Ninja）、STM32CubeProgrammer。只有需要改外设时才装 STM32CubeMX 6.16.1。
2. **改路径**：把 `.vscode/settings.json` 和 `.vscode/tasks.json` 里的工具路径改成自己电脑上的安装位置（默认写的是 `D:/STM32CubeCLT_1.20.0`）。
3. **编译**：在工程目录运行 `cmake --preset Debug` 和 `cmake --build --preset Debug --parallel 8`，产物在 `build/Debug/`。
4. **烧录**：VS Code 里 `Tasks: Run Task` → `STM32: Build and Flash (ST-LINK)`，或用 STM32CubeProgrammer 下载 `build/Debug/*.hex`。
5. **串口**：USART2，115200 8N1，接 USB-TTL（3.3 V 电平，TX/RX 交叉、共地），发 `ADC STATUS` 确认通信。

两块板分别按各自 README 接线：发射端见下方，接收端见 [ZGT6/README.md](ZGT6/README.md)。

## 当前状态

| 部分 | 状态 |
| --- | --- |
| AD9959 信号源、串口控制 | 已实测输出，1 MHz 起 |
| AD8367 放大器 | 模块已验证，增益控制待接 MCU |
| AD835 平方检波 + 低通 + ADS1256 | 队友此前的 H743 接收方案报告曾跑通；H723 新接收固件仍需重新验证模拟链路 |
| H723 接收端 ZGT6 双通道采集 | H723 工程已构建并烧录校验；串口、ADS1256 与实际电压尚未完成本轮验收 |
| 自动扫频、示波器 XY 显示 | 尚未实现；接收端 AIN2 也没有已验证的频率输入链路 |
| 双绞线传输、局域网显示 | 未开始 |

## 发射端工程文件（仓库根目录）

- `2017H.ioc`：STM32CubeMX 工程及引脚配置。
- `Core/`：应用代码、AD9959 / ADS1256 驱动和串口命令。
- `Drivers/`：工程使用的 CMSIS 与 STM32H7 HAL 驱动，随仓库提供。
- `cmake/`、`CMakeLists.txt`、`CMakePresets.json`：构建配置。
- `.vscode/`、`.settings/`：VS Code STM32 开发配置。
- [DDS 接线与命令](README_AD9959.md)、[ADC 接线与命令](README_ADS1256.md)：硬件及串口使用说明。
- [W5500 接线与联调](README_W5500.md)：SPI4 接线、DHCP 和 TCP 回显验证步骤。
- `docs/handoff/`：历次交接记录，含实测数据和待办。

## 环境与编译

当前使用 STM32CubeMX 6.16.1、STM32CubeCLT 1.20.0、ARM GCC、CMake 和 Ninja。先将 ARM GCC、CMake、Ninja 的可执行文件目录加入终端 PATH，然后在工程根目录运行：

```powershell
cmake --preset Debug
cmake --build --preset Debug --parallel 8
```

生成文件位于 `build/Debug/2017H.elf`、`2017H.hex`、`2017H.bin`。BIN 下载起始地址为 `0x08000000`；HEX 和 ELF 已包含地址信息。

本机 STM32CubeCLT 安装在 `D:/STM32CubeCLT_1.20.0`。队友安装路径不同时，需要调整 `.vscode/settings.json` 和 `.vscode/tasks.json` 中的工具路径。`build/` 包含本机构建缓存和备份，不纳入 Git；每台电脑首次克隆后独立配置和编译。

## VS Code 烧录

用 VS Code 打开工程文件夹，执行 `Tasks: Run Task` → `STM32: Build and Flash (ST-LINK)`。任务依次配置 Debug、编译、通过 ST-LINK 下载并校验 `2017H.hex`，最后复位运行。

仅编译时执行 `STM32: Build 2017H`。首次打开或移动本地工程目录后，若 CMake 提示缓存路径不一致，执行 `CMake: Delete Cache and Reconfigure`，或在工具链 PATH 配置完成后运行 `cmake --fresh --preset Debug`。

## 串口快速测试

USART2 使用 PA2 TX / PD6 RX，参数为 **115200、8N1、无流控**。USB-TTL 使用 3.3V 逻辑电平，TX/RX 交叉连接并共地；每条命令追加回车或换行。

```text
STATUS
SET 100kHz 512 0
ADC STATUS
ADC ON
ADC OFF
```

DDS 默认硬件 CH2、100kHz、幅度码 512、相位 0°；幅度码范围 0～1023，实际输出电压需用示波器确认。ADC 默认芯片 AIN1 对 AINCOM，100SPS、PGA=1，SYNC=PC6、RST=PC7。`ADC ON/OFF` 控制周期性串口显示，后台采集继续运行。

ADC 默认换算参考值为 2500mV，下载新固件后上电生效；旧固件可先用 `ADC VREF 2500` 临时调整。2026-11-27 加入本次实测的初步直流校准：`U(mV)=(U_UNCAL(mV)-9.615)×1.004039`，仅在 AIN1、PGA=1、100SPS、2500mV 参考时启用，`ADC STATUS` 显示 `CAL=ON`。串口保留原始 `RAW` 和未补偿电压 `U_UNCAL`；202mV 独立验证点校准后约 200.888mV，仍有约 -1.112mV 偏差，尚未完成全量程精度验证。`U` 是检波低通后的电压，尚未反算原高频信号幅值或功率，采集未加入软件平均。系数、适用条件及复核方法见 README_ADS1256.md。

2026-11-27 用户反馈此前 40MHz 检波采集时的抖动已消除。具体处理原因未记录，本次未独立进行硬件复测，不将其归因于上述直流校准。

## 协作流程

```powershell
git clone https://github.com/T-Darren/2017H.git
cd 2017H
git switch -c feature/your-change
```

修改前同步 `main` 的最新内容；在个人分支完成改动并编译后，推送分支，在 GitHub 创建 Pull Request 供队友检查后合并。私有仓库需要仓库所有者先在 GitHub 的 Settings → Collaborators 中添加队友，队友接受邀请后才能克隆和推送。

CubeMX 重新生成时启用保留 USER CODE，保留顶层 CMake 中四个自定义驱动与串口源文件，以及固件导出命令。提交源代码、`.ioc`、驱动与必要配置，避免提交本机缓存、账号凭据和编译目录。

## 仓库里没有的东西

- `build/`：本机编译产物，`git clone` 后自行生成。
- 模块资料、原理图 PDF、实测截图：体积大或涉密，需要时由持有人单独提供。
- 任何 `CMakeUserPresets.json`、`.env`、密钥文件：已在 `.gitignore` 中排除。
