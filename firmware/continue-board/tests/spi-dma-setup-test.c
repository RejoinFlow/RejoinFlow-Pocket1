#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define SPI_MASTER_ISR_ATTR

enum { SPI_TRANS_USE_RXDATA = 1, SPI_TRANS_USE_TXDATA = 2 };
typedef enum { ESP_OK, ESP_ERR_NO_MEM = 0x101, ESP_ERR_INVALID_ARG } esp_err_t;

typedef struct {
    uint32_t flags;
    unsigned length;
    unsigned rxlength;
    const void *tx_buffer;
    void *rx_buffer;
    uint32_t tx_data[1];
    uint32_t rx_data[1];
} spi_transaction_t;

typedef struct {
    spi_transaction_t *trans;
    const uint32_t *buffer_to_send;
    uint32_t *buffer_to_rcv;
} spi_trans_priv_t;

typedef struct { bool dma_enabled; } spi_bus_attr_t;
typedef struct { const spi_bus_attr_t *bus_attr; } spi_host_t;

typedef enum {
    FAIL_TX,
    FAIL_RX,
    FAIL_AFTER_RX_ALLOCATION,
    DMA_SUCCESS,
    NO_DMA
} setup_case_t;

static const uint32_t tx_data[] = {0x10203040, 0x50607080};
static const uint32_t expected_rx[] = {0xa5a5a5a5, 0x5a5a5a5a};
static uint32_t rx_data[2];
static uint32_t tx_bounce[2];
static uint32_t rx_bounce[2];
static setup_case_t setup_case;
static bool tx_owned;
static bool rx_owned;
static unsigned setup_calls;
static unsigned free_calls;

static esp_err_t setup_dma_priv_buffer(spi_host_t *host, uint32_t *buffer,
                                      uint32_t length, bool tx, uint32_t flags,
                                      uint32_t **result)
{
    assert(host->bus_attr->dma_enabled);
    assert(flags == 0);
    assert(length == sizeof(rx_data));
    assert(*result == buffer);
    ++setup_calls;

    if (tx) {
        assert(buffer == tx_data && setup_calls == 1);
        if (setup_case == FAIL_TX) return ESP_ERR_NO_MEM;
        tx_owned = true;
        *result = tx_bounce;
        return ESP_OK;
    }

    assert(buffer == rx_data && setup_calls == 2);
    if (setup_case == FAIL_RX) return ESP_ERR_NO_MEM;
    rx_owned = true;
    *result = rx_bounce;
    return setup_case == FAIL_AFTER_RX_ALLOCATION ? ESP_ERR_INVALID_ARG : ESP_OK;
}

static void tracked_free(void *buffer)
{
    if (buffer == tx_bounce) {
        assert(tx_owned);
        tx_owned = false;
    } else {
        assert(buffer == rx_bounce && rx_owned);
        rx_owned = false;
    }
    ++free_calls;
}

#define free tracked_free
#include "spi-dma-setup-under-test.h"
#undef free

static void run_case(setup_case_t which, esp_err_t expected_result,
                     unsigned expected_setups, unsigned expected_frees)
{
    assert(!tx_owned && !rx_owned);
    setup_case = which;
    setup_calls = 0;
    free_calls = 0;
    memcpy(rx_data, expected_rx, sizeof(rx_data));
    memset(rx_bounce, 0, sizeof(rx_bounce));

    const spi_bus_attr_t bus = {.dma_enabled = which != NO_DMA};
    spi_host_t host = {.bus_attr = &bus};
    spi_transaction_t transaction = {
        .length = sizeof(tx_data) * 8,
        .rxlength = sizeof(rx_data) * 8,
        .tx_buffer = tx_data,
        .rx_buffer = rx_data
    };
    spi_trans_priv_t descriptor = {.trans = &transaction};

    assert(setup_priv_desc(&host, &descriptor) == expected_result);
    assert(setup_calls == expected_setups);
    assert(free_calls == expected_frees);
    assert(memcmp(rx_data, expected_rx, sizeof(rx_data)) == 0);

    if (which == DMA_SUCCESS) {
        assert(descriptor.buffer_to_send == tx_bounce && tx_owned);
        assert(descriptor.buffer_to_rcv == rx_bounce && rx_owned);
        tracked_free(tx_bounce);
        tracked_free(rx_bounce);
    } else if (which == NO_DMA) {
        assert(descriptor.buffer_to_send == tx_data);
        assert(descriptor.buffer_to_rcv == rx_data);
    } else {
        assert(descriptor.buffer_to_send == NULL);
        assert(descriptor.buffer_to_rcv == NULL);
    }
    assert(!tx_owned && !rx_owned);
}

int main(void)
{
    run_case(FAIL_TX, ESP_ERR_NO_MEM, 1, 0);
    run_case(FAIL_RX, ESP_ERR_NO_MEM, 2, 1);
    run_case(FAIL_AFTER_RX_ALLOCATION, ESP_ERR_INVALID_ARG, 2, 2);
    run_case(DMA_SUCCESS, ESP_OK, 2, 0);
    run_case(NO_DMA, ESP_OK, 0, 0);
    puts("PASS SPI DMA setup releases partial allocations without changing the original receive buffer");
    return 0;
}
