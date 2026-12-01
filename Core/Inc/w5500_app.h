#ifndef W5500_APP_H
#define W5500_APP_H

#include "main.h"

/* Add g_w5500 to the debugger's Live Expressions. */
typedef enum {
    W5500_PROBING,
    W5500_SPI_FAULT,
    W5500_WAIT_LINK,
    W5500_DHCP,
    W5500_DHCP_RETRY,
    W5500_READY
} W5500_State;

typedef struct {
    W5500_State state;
    uint8_t version;
    uint8_t phy_link;
    uint8_t mac[6];
    uint8_t ip[4];
    uint8_t subnet[4];
    uint8_t gateway[4];
    uint8_t dhcp_result;
    uint8_t socket_status;
    int32_t last_socket_error;
    uint32_t spi_errors;
    uint32_t dhcp_retries;
    uint32_t bytes_echoed;
} W5500_Diagnostics;

extern volatile W5500_Diagnostics g_w5500;

void W5500_AppInit(SPI_HandleTypeDef *spi);
void W5500_AppPoll(void);

#endif
