#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
typedef void *i2s_chan_handle_t;
typedef struct { void *data,*dma_buf; size_t size; } i2s_event_data_t;
typedef bool (*i2s_callback_t)(i2s_chan_handle_t,i2s_event_data_t *,void *);
typedef struct { i2s_callback_t on_recv,on_recv_q_ovf; } i2s_event_callbacks_t;
typedef struct { unsigned bclk_hz; } i2s_chan_info_t;
typedef struct { int id,role,dma_desc_num,dma_frame_num; } i2s_chan_config_t;
#define I2S_NUM_0 0
#define I2S_ROLE_MASTER 0
#define I2S_CHANNEL_DEFAULT_CONFIG(i,r) { .id=(i),.role=(r) }
#define I2S_DATA_BIT_WIDTH_16BIT 16
#define I2S_SLOT_MODE_MONO 1
#define I2S_PDM_SLOT_LEFT 1
#define I2S_PDM_DSR_16S 16
typedef struct { unsigned sample_rate_hz; int dn_sample_mode; } i2s_clk_t;
typedef struct { int data_bit_width,slot_mode,slot_mask; } i2s_slot_t;
typedef struct { int clk,din; } i2s_pdm_rx_gpio_config_t;
typedef struct { i2s_clk_t clk_cfg; i2s_slot_t slot_cfg; i2s_pdm_rx_gpio_config_t gpio_cfg; } i2s_pdm_rx_config_t;
#define I2S_PDM_RX_CLK_DEFAULT_CONFIG(r) { .sample_rate_hz=(r) }
#define I2S_PDM_RX_SLOT_PCM_FMT_DEFAULT_CONFIG(w,m) { .data_bit_width=(w),.slot_mode=(m) }
esp_err_t i2s_new_channel(const i2s_chan_config_t *,i2s_chan_handle_t *,i2s_chan_handle_t *);
esp_err_t i2s_channel_init_pdm_rx_mode(i2s_chan_handle_t,const i2s_pdm_rx_config_t *);
esp_err_t i2s_channel_register_event_callback(i2s_chan_handle_t,const i2s_event_callbacks_t *,void *);
esp_err_t i2s_channel_get_info(i2s_chan_handle_t,i2s_chan_info_t *);
esp_err_t i2s_channel_enable(i2s_chan_handle_t);
esp_err_t i2s_channel_read(i2s_chan_handle_t,void *,size_t,size_t *,uint32_t);
esp_err_t i2s_channel_disable(i2s_chan_handle_t);
esp_err_t i2s_del_channel(i2s_chan_handle_t);

esp_err_t i2s_channel_reconfig_pdm_rx_gpio(i2s_chan_handle_t,const i2s_pdm_rx_gpio_config_t *);
