#pragma once
#include <stddef.h>
#define ESP_OK 0
#define SPI2_HOST 2
#define SPI_DMA_DISABLED 0
typedef void *spi_device_handle_t;
typedef struct { size_t length; const void *tx_buffer; } spi_transaction_t;
typedef struct {int mosi_io_num,miso_io_num,sclk_io_num,quadwp_io_num,quadhd_io_num,max_transfer_sz;} spi_bus_config_t;
typedef struct {int clock_speed_hz,mode,spics_io_num,queue_size;} spi_device_interface_config_t;
int spi_bus_initialize(int,const spi_bus_config_t*,int);
int spi_bus_add_device(int,const spi_device_interface_config_t*,spi_device_handle_t*);
int spi_bus_remove_device(spi_device_handle_t);int spi_bus_free(int);
int spi_device_polling_transmit(spi_device_handle_t,spi_transaction_t*);

#define SPI_DMA_CH_AUTO 3
int spi_device_acquire_bus(spi_device_handle_t,uint32_t);
void spi_device_release_bus(spi_device_handle_t);
