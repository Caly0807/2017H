# STM32H743 接入 NiRen W5500

移植自 `D:\STM\W5500\W5500_test`。STM32H743 通过 SPI4 Mode 0、8 位、MSB first、1 MHz 与 W5500 通信。模块连上开启 DHCP 的路由器 LAN 口后自动获取 IPv4，随后在 TCP `5000` 端口提供单客户端回显。拔插网线后重新申请地址。

## 接线

| W5500 | STM32H743 | 用途 |
| --- | --- | --- |
| SCLK | PE2 | SPI4 时钟 |
| MISO | PE5 | SPI4 主机输入 |
| MOSI | PE6 | SPI4 主机输出 |
| SCS | PE3 | 软件片选，低电平有效，空闲为高 |
| RST | PE1 | 低电平复位 |
| INT | PE4，可留空 | 低电平中断输出，H7 配置为上拉输入，固件轮询 |
| GND | GND | 模块与 H7 共地 |
| 5V 或 3.3V | 稳定的对应电源 | 按模块丝印选一路供电 |

NiRen 模块用 `5V` 供电时，`3.3V` 排针为板载稳压输出，留空即可。由外部 `3.3V` 供电时，`5V` 排针留空。SPI 与控制线使用 H7 的 3.3 V 逻辑电平。

## 联调

1. 在 VS Code 打开 `D:\STM\2017H`，运行 `STM32: Build and Flash (ST-LINK)`。
2. 接上网线，使用现有的 USART2 串口，参数为 115200、8N1。发送 `W5500 STATUS` 并回车。连接成功时应看到 `VER=0x04`、`LINK=1`，DHCP 完成后状态为 `READY`，`IP` 字段为路由器分配的 IPv4 地址。
3. 电脑接入同一局域网。在 NetAssist 中选择 TCP Client，连接该地址的 `5000` 端口。发送 `hello W5500`，应收到相同内容，且 `ECHO_BYTES` 增加。
4. 拔插网线，等 DHCP 重新完成后复测。地址有可能变化，以 `W5500 STATUS` 为准。可同时发送 `ADC STATUS` 和 `STATUS` 检查原来的 ADC 和 DDS。

| 状态或字段 | 检查项 |
| --- | --- |
| `SPI_FAULT` 或版本为 `0x00` / `0xFF` | 核对模块供电、共地、SCS、RST 与三根 SPI 线 |
| `WAIT_LINK` | 核对网线、路由器 LAN 口与模块链路灯 |
| `DHCP` 或 `DHCP_RETRY` | 核对路由器的 DHCP 服务和租约 |
| `SOCK=0x14` / `SOCK=0x17` | 分别为 TCP 监听和已连接 |

调试器也可监视 `g_w5500`。W5500 复位等待由主循环按时间推进，DHCP 租约探测仍可能短时等待，因此申请地址时串口输出和 ADC 轮询间隔可能变长。当前网口用于 TCP 回显联调，ADC 数据仍从 USART2 查看。

驱动沿用 G4 工程中的 WIZnet ioLibrary。上游版本为 `e1791974e76d0b00cbac9e349ed92477b8d41386`，许可证见 `ThirdParty/ioLibrary_Driver/license.txt`。保留 G4 工程的 DHCP 报文检查，地址冲突后的重试等待由应用层处理。
