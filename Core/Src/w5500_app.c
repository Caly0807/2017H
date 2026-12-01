#include "w5500_app.h"
#include "dhcp.h"
#include "socket.h"

#include <string.h>

#define DHCP_SOCKET_ID 0U
#define ECHO_SOCKET_ID 1U
#define ECHO_PORT      5000U
#define DHCP_RETRY_MS  3000U
#define SPI_TIMEOUT_MS 20U
#define RESET_LOW_MS   2U
#define RESET_READY_MS 60U

volatile W5500_Diagnostics g_w5500;

static SPI_HandleTypeDef *w5500_spi;
static uint8_t mac[6];
/* Socket 0 has a 2 KiB receive window. The DHCP parser can read that window. */
static _Alignas(uint32_t) uint8_t dhcp_buffer[2048];
static uint8_t echo_buffer[512];
static uint16_t echo_offset, echo_length;
static uint16_t echo_in_flight;
static uint8_t chip_ready, spi_fault, dhcp_running, lease_valid, ip_conflict;
static uint32_t next_probe, dhcp_retry_at, dhcp_tick;
static enum {
    PROBE_ASSERT_RESET,
    PROBE_RELEASE_RESET,
    PROBE_READ_CHIP
} probe_stage;

static void select_chip(void)
{
    HAL_GPIO_WritePin(W5500_CS_GPIO_Port, W5500_CS_Pin, GPIO_PIN_RESET);
}

static void release_chip(void)
{
    HAL_GPIO_WritePin(W5500_CS_GPIO_Port, W5500_CS_Pin, GPIO_PIN_SET);
}

static void record_spi_fault(void)
{
    spi_fault = 1;
    ++g_w5500.spi_errors;
}

static void spi_read(uint8_t *data, uint16_t length)
{
    if (!spi_fault && HAL_SPI_Receive(w5500_spi, data, length, SPI_TIMEOUT_MS) == HAL_OK) {
        return;
    }
    if (!spi_fault) {
        record_spi_fault();
    }
    memset(data, 0, length);
}

static void spi_write(uint8_t *data, uint16_t length)
{
    if (!spi_fault && HAL_SPI_Transmit(w5500_spi, data, length, SPI_TIMEOUT_MS) != HAL_OK) {
        record_spi_fault();
    }
}

static uint8_t spi_read_byte(void)
{
    uint8_t value = 0;
    spi_read(&value, 1);
    return value;
}

static void spi_write_byte(uint8_t value)
{
    spi_write(&value, 1);
}

static int deadline_reached(uint32_t now, uint32_t deadline)
{
    return (int32_t)(now - deadline) >= 0;
}

static void publish_ipv4(const uint8_t ip[4], const uint8_t subnet[4], const uint8_t gateway[4])
{
    for (unsigned i = 0; i < 4; ++i) {
        g_w5500.ip[i] = ip[i];
        g_w5500.subnet[i] = subnet[i];
        g_w5500.gateway[i] = gateway[i];
    }
}

static void reset_echo(void)
{
    echo_offset = 0;
    echo_length = 0;
    echo_in_flight = 0;
    g_w5500.socket_status = SOCK_CLOSED;
}

static void clear_lease(void)
{
    uint8_t zero[4] = {0};
    lease_valid = 0;
    publish_ipv4(zero, zero, zero);
    reset_echo();
}

static void apply_lease(void)
{
    uint8_t ip[4], subnet[4], gateway[4];
    getIPfromDHCP(ip);
    getSNfromDHCP(subnet);
    getGWfromDHCP(gateway);
    if (!(ip[0] | ip[1] | ip[2] | ip[3])) {
        return;
    }
    close(ECHO_SOCKET_ID);
    reset_echo();
    setSUBR(subnet);
    setGAR(gateway);
    setSIPR(ip);
    publish_ipv4(ip, subnet, gateway);
    lease_valid = !spi_fault;
}

static void mark_ip_conflict(void)
{
    ip_conflict = 1;
}

static void stop_network(void)
{
    uint8_t zero[4] = {0};
    if (dhcp_running) {
        DHCP_stop();
        dhcp_running = 0;
    }
    close(ECHO_SOCKET_ID);
    setSIPR(zero);
    setSUBR(zero);
    setGAR(zero);
    clear_lease();
}

static void probe_chip(void)
{
    uint8_t socket_kib[8] = {2, 2, 0, 0, 0, 0, 0, 0};
    uint8_t readback[6];

    g_w5500.version = getVERSIONR();
    if (spi_fault || g_w5500.version != 0x04 || wizchip_init(socket_kib, socket_kib) != 0) {
        return;
    }
    setSHAR(mac);
    getSHAR(readback);
    chip_ready = !spi_fault && memcmp(mac, readback, sizeof mac) == 0;
}

static void echo_error(int32_t result)
{
    g_w5500.last_socket_error = result;
    close(ECHO_SOCKET_ID);
    reset_echo();
}

static void poll_echo(void)
{
    uint8_t status = getSn_SR(ECHO_SOCKET_ID);
    int32_t result;
    g_w5500.socket_status = status;

    switch (status) {
    case SOCK_CLOSED:
        reset_echo();
        result = socket(ECHO_SOCKET_ID, Sn_MR_TCP, ECHO_PORT, SF_IO_NONBLOCK);
        if (result < 0) {
            g_w5500.last_socket_error = result;
        }
        break;
    case SOCK_INIT:
        result = listen(ECHO_SOCKET_ID);
        if (result < 0) {
            echo_error(result);
        }
        break;
    case SOCK_ESTABLISHED:
    case SOCK_CLOSE_WAIT:
        if (echo_in_flight) {
            uint8_t irq = getSn_IR(ECHO_SOCKET_ID);
            if (irq & Sn_IR_TIMEOUT) {
                echo_error(SOCKERR_TIMEOUT);
                break;
            }
            if (!(irq & Sn_IR_SENDOK)) {
                break;
            }
            /* ioLibrary clears SENDOK before starting the next send. */
            g_w5500.bytes_echoed += echo_in_flight;
            echo_in_flight = 0;
        }
        if (echo_offset == echo_length) {
            uint16_t available = getSn_RX_RSR(ECHO_SOCKET_ID);
            if (!available) {
                if (status == SOCK_CLOSE_WAIT) {
                    result = disconnect(ECHO_SOCKET_ID);
                    if (result < 0) {
                        echo_error(result);
                    }
                }
                break;
            }
            if (available > sizeof echo_buffer) {
                available = sizeof echo_buffer;
            }
            result = recv(ECHO_SOCKET_ID, echo_buffer, available);
            if (result < 0) {
                echo_error(result);
            }
            if (result <= 0) {
                break;
            }
            echo_offset = 0;
            echo_length = (uint16_t)result;
        }
        result = send(ECHO_SOCKET_ID, echo_buffer + echo_offset, echo_length - echo_offset);
        if (result > 0) {
            echo_offset += (uint16_t)result;
            echo_in_flight = (uint16_t)result;
        } else if (result < 0) {
            echo_error(result);
        }
        break;
    default:
        /* LISTEN and the TCP handshake/teardown states advance in hardware. */
        break;
    }
}

void W5500_AppInit(SPI_HandleTypeDef *spi)
{
    uint32_t uid[3] = {HAL_GetUIDw0(), HAL_GetUIDw1(), HAL_GetUIDw2()};
    uint64_t hash = UINT64_C(14695981039346656037);
    for (unsigned word = 0; word < 3; ++word) {
        for (unsigned byte = 0; byte < 4; ++byte) {
            hash ^= (uint8_t)(uid[word] >> (byte * 8));
            hash *= UINT64_C(1099511628211);
        }
    }
    mac[0] = 0x02;  /* Locally administered unicast MAC. */
    g_w5500.mac[0] = mac[0];
    for (unsigned i = 1; i < sizeof mac; ++i) {
        mac[i] = (uint8_t)(hash >> ((i - 1) * 8));
        g_w5500.mac[i] = mac[i];
    }

    w5500_spi = spi;
    reg_wizchip_cs_cbfunc(select_chip, release_chip);
    reg_wizchip_spi_cbfunc(spi_read_byte, spi_write_byte);
    reg_wizchip_spiburst_cbfunc(spi_read, spi_write);
    reg_dhcp_cbfunc(apply_lease, apply_lease, mark_ip_conflict);
    next_probe = HAL_GetTick();
}

void W5500_AppPoll(void)
{
    uint32_t now = HAL_GetTick();
    if (!chip_ready) {
        if (!deadline_reached(now, next_probe)) {
            return;
        }
        g_w5500.state = W5500_PROBING;
        if (probe_stage == PROBE_ASSERT_RESET) {
            spi_fault = 0;
            release_chip();
            HAL_GPIO_WritePin(W5500_RST_GPIO_Port, W5500_RST_Pin, GPIO_PIN_RESET);
            next_probe = HAL_GetTick() + RESET_LOW_MS;
            probe_stage = PROBE_RELEASE_RESET;
            return;
        }
        if (probe_stage == PROBE_RELEASE_RESET) {
            HAL_GPIO_WritePin(W5500_RST_GPIO_Port, W5500_RST_Pin, GPIO_PIN_SET);
            next_probe = HAL_GetTick() + RESET_READY_MS;
            probe_stage = PROBE_READ_CHIP;
            return;
        }
        probe_chip();
        probe_stage = PROBE_ASSERT_RESET;
        next_probe = HAL_GetTick() + 1000U;
        dhcp_retry_at = HAL_GetTick();
        g_w5500.state = chip_ready ? W5500_WAIT_LINK : W5500_SPI_FAULT;
        return;
    }

    g_w5500.version = getVERSIONR();
    uint8_t phy = getPHYCFGR();
    if (spi_fault || g_w5500.version != 0x04) {
        chip_ready = 0;
        dhcp_running = 0;
        clear_lease();
        g_w5500.phy_link = 0;
        g_w5500.state = W5500_SPI_FAULT;
        next_probe = now + 1000U;
        return;
    }

    g_w5500.phy_link = (phy & PHYCFGR_LNK_ON) != 0;
    if (!g_w5500.phy_link) {
        if (dhcp_running) {
            stop_network();
        }
        dhcp_retry_at = now;
        g_w5500.state = W5500_WAIT_LINK;
        return;
    }

    if (!dhcp_running) {
        if (!deadline_reached(now, dhcp_retry_at)) {
            return;
        }
        DHCP_init(DHCP_SOCKET_ID, dhcp_buffer);
        dhcp_running = 1;
        ip_conflict = 0;
        dhcp_tick = now;
    }

    while ((uint32_t)(now - dhcp_tick) >= 1000U) {
        DHCP_time_handler();
        dhcp_tick += 1000U;
    }
    g_w5500.dhcp_result = DHCP_run();
    if (ip_conflict || g_w5500.dhcp_result == DHCP_FAILED) {
        stop_network();
        dhcp_retry_at = HAL_GetTick() + DHCP_RETRY_MS;
        ++g_w5500.dhcp_retries;
        g_w5500.state = W5500_DHCP_RETRY;
        return;
    }
    g_w5500.state = lease_valid ? W5500_READY : W5500_DHCP;
    if (lease_valid && !spi_fault) {
        poll_echo();
    }
}
