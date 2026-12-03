// Local copy of adafruit/esp-perfetto-logic components/logic_capture
// (c367aaa) with fixes for the ESP32-S31, not upstream yet:
// - the DMA frame end (EOF) is kept past the requested data: the S31 never
//   writes the last ~4 KB before each EOF (found with a 0x55 sentinel fill),
//   which left stale data (the previous capture, or zeros) at the end of
//   every capture;
// - the buffer's cache lines are invalidated after the DMA stops;
// - reading runs one DMA node past the requested size.
// Drop it once these are upstream and main/idf_component.yml pins them.
#include <string.h>
#include <inttypes.h>
#include "logic_capture.h"
#include "driver/parlio_rx.h"
#include "esp_heap_caps.h"
#include "esp_check.h"
#include "esp_clk_tree.h"
#include "esp_cache.h"
#include "esp_memory_utils.h"
#include "esp_log.h"
#include "hal/cache_hal.h"
#include "hal/cache_ll.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "soc/parl_io_reg.h"

static const char *TAG = "logic_capture";

#define DEFAULT_BUF_SIZE    (16 * 1024)
#define PARLIO_QUEUE_DEPTH  10
struct logic_capture {
    parlio_rx_unit_handle_t rx_unit;
    parlio_rx_delimiter_handle_t delimiter;
    uint8_t *dma_buf;
    size_t dma_buf_size;                    // total DMA buffer (capture_size + padding)
    size_t capture_size;                    // requested capture size (returned to caller)
    volatile size_t bytes_written;          // total bytes DMA has completed (ISR)
    SemaphoreHandle_t data_ready;           // signalled by ISR on each chunk
    uint32_t sample_rate_hz;
    uint32_t channel_count;
    bool use_enable_pin;
    bool running;
};

static bool on_partial_recv(parlio_rx_unit_handle_t rx_unit, const parlio_rx_event_data_t *edata, void *user_data)
{
    logic_capture_handle_t handle = (logic_capture_handle_t)user_data;
    handle->bytes_written += edata->recv_bytes;
    BaseType_t woken = pdFALSE;
    xSemaphoreGiveFromISR(handle->data_ready, &woken);
    return woken == pdTRUE;
}

esp_err_t logic_capture_init(const logic_capture_config_t *config, logic_capture_handle_t *out_handle)
{
    ESP_RETURN_ON_FALSE(config && out_handle, ESP_ERR_INVALID_ARG, TAG, "null argument");

    // Find highest used channel
    int max_chan = -1;
    for (int i = LOGIC_CAPTURE_MAX_CHANNELS - 1; i >= 0; i--) {
        if (config->data_gpio[i] >= 0) {
            max_chan = i;
            break;
        }
    }
    ESP_RETURN_ON_FALSE(max_chan >= 0, ESP_ERR_INVALID_ARG, TAG, "no data GPIOs specified");

    // Data width must be power of 2
    uint32_t data_width = 1;
    while (data_width <= (uint32_t)max_chan) {
        data_width <<= 1;
    }

    esp_err_t ret = ESP_OK;
    struct logic_capture *handle = calloc(1, sizeof(struct logic_capture));
    ESP_RETURN_ON_FALSE(handle, ESP_ERR_NO_MEM, TAG, "no memory for handle");

    handle->channel_count = data_width;
    handle->use_enable_pin = (config->enable_gpio >= 0);

    // eof_data_len controls the chunk size for partial receive callbacks.
    // Must be a multiple of DMA node size (4032) so nodes divide evenly
    // with no stash buffer tail.
    size_t eof_len = 4032 * 16;  // 64512

    // Allocate DMA buffer — prefer PSRAM for large captures, fall back to internal.
    // Add one extra eof_len of padding so DMA has runway to finish its current
    // chunk after we've received enough data, before we stop it.
    size_t capture_size = config->buf_size ? config->buf_size : DEFAULT_BUF_SIZE;
    uint32_t ext_alignment = cache_hal_get_cache_line_size(CACHE_LL_LEVEL_EXT_MEM, CACHE_TYPE_DATA);
    uint32_t int_alignment = cache_hal_get_cache_line_size(CACHE_LL_LEVEL_INT_MEM, CACHE_TYPE_DATA);
    uint32_t alignment = ext_alignment > int_alignment ? ext_alignment : int_alignment;
    if (alignment < 4) alignment = 4;
    capture_size &= ~(alignment - 1);
    // Put the frame end (EOF) past the data handed back: on the ESP32-S31 the
    // DMA never writes the last ~4 KB before each EOF.  A frame is at most
    // 64512 bytes, so captures up to LOGIC_CAPTURE_CLEAN_MAX_BYTES come back
    // whole; longer ones have that hole at every 64512-byte boundary.
    size_t frame = ((capture_size + LOGIC_CAPTURE_EOF_MARGIN + 4031) / 4032) * 4032;
    if (frame < eof_len) eof_len = frame;
    size_t buf_size = capture_size + eof_len;
    handle->dma_buf = heap_caps_aligned_calloc(alignment, 1, buf_size,
                                                MALLOC_CAP_DMA | MALLOC_CAP_SPIRAM);
    if (!handle->dma_buf) {
        // Fall back to internal SRAM
        handle->dma_buf = heap_caps_aligned_calloc(alignment, 1, buf_size,
                                                    MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    }
    ESP_GOTO_ON_FALSE(handle->dma_buf, ESP_ERR_NO_MEM, err, TAG, "no memory for DMA buffer");
    handle->dma_buf_size = buf_size;
    handle->capture_size = capture_size;

    // Determine sample rate
    uint32_t src_freq_hz = 0;
    esp_clk_tree_src_get_freq_hz(PARLIO_CLK_SRC_DEFAULT, ESP_CLK_TREE_SRC_FREQ_PRECISION_CACHED, &src_freq_hz);
    uint32_t sample_rate = config->sample_rate_hz ? config->sample_rate_hz : src_freq_hz;
    if (sample_rate > src_freq_hz) {
        sample_rate = src_freq_hz;
    }
    handle->sample_rate_hz = sample_rate;

    // Configure PARLIO RX unit
    parlio_rx_unit_config_t rx_cfg = {
        .trans_queue_depth = PARLIO_QUEUE_DEPTH,
        .max_recv_size = buf_size,
        .data_width = data_width,
        .clk_src = PARLIO_CLK_SRC_DEFAULT,
        .exp_clk_freq_hz = sample_rate,
        .clk_in_gpio_num = GPIO_NUM_NC,
        .clk_out_gpio_num = GPIO_NUM_NC,
        .valid_gpio_num = handle->use_enable_pin ? config->enable_gpio : GPIO_NUM_NC,
        .flags.clk_gate_en = false,
    };
    memcpy(rx_cfg.data_gpio_nums, config->data_gpio, sizeof(rx_cfg.data_gpio_nums));

    ESP_GOTO_ON_ERROR(parlio_new_rx_unit(&rx_cfg, &handle->rx_unit), err, TAG, "failed to create RX unit");

    // Create delimiter
    if (handle->use_enable_pin) {
        // Level delimiter: capture while enable pin is active
        parlio_rx_level_delimiter_config_t level_cfg = {
            .valid_sig_line_id = data_width, // First line above the data lines
            .sample_edge = PARLIO_SAMPLE_EDGE_POS,
            .bit_pack_order = PARLIO_BIT_PACK_ORDER_LSB,
            .eof_data_len = eof_len,
            .timeout_ticks = 0,
            .flags.active_low_en = config->enable_active_low,
        };
        ESP_GOTO_ON_ERROR(parlio_new_rx_level_delimiter(&level_cfg, &handle->delimiter),
                          err, TAG, "failed to create level delimiter");
    } else {
        // Soft delimiter: continuous capture, no enable signal
        parlio_rx_soft_delimiter_config_t soft_cfg = {
            .sample_edge = PARLIO_SAMPLE_EDGE_POS,
            .bit_pack_order = PARLIO_BIT_PACK_ORDER_LSB,
            .eof_data_len = eof_len,
            .timeout_ticks = 0,
        };
        ESP_GOTO_ON_ERROR(parlio_new_rx_soft_delimiter(&soft_cfg, &handle->delimiter),
                          err, TAG, "failed to create soft delimiter");
    }

    // Register callbacks
    parlio_rx_event_callbacks_t cbs = {
        .on_partial_receive = on_partial_recv,
    };
    ESP_GOTO_ON_ERROR(parlio_rx_unit_register_event_callbacks(handle->rx_unit, &cbs, handle),
                      err, TAG, "failed to register callbacks");

    // Create binary semaphore for ISR -> reader notification
    handle->data_ready = xSemaphoreCreateBinary();
    ESP_GOTO_ON_FALSE(handle->data_ready, ESP_ERR_NO_MEM, err, TAG, "no memory for semaphore");

    *out_handle = handle;
    return ESP_OK;

err:
    logic_capture_deinit(handle);
    return ret;
}

esp_err_t logic_capture_start(logic_capture_handle_t handle)
{
    ESP_RETURN_ON_FALSE(handle, ESP_ERR_INVALID_ARG, TAG, "null handle");
    ESP_RETURN_ON_FALSE(!handle->running, ESP_ERR_INVALID_STATE, TAG, "already running");

    handle->bytes_written = 0;
    xSemaphoreTake(handle->data_ready, 0);  // clear any stale signal
    REG_WRITE(PARL_IO_INT_CLR_REG, PARL_IO_RX_FIFO_WOVF_INT_CLR);  // clear stale overflow

    ESP_RETURN_ON_ERROR(parlio_rx_unit_enable(handle->rx_unit, true), TAG, "failed to enable RX unit");

    if (!handle->use_enable_pin) {
        ESP_RETURN_ON_ERROR(parlio_rx_soft_delimiter_start_stop(handle->rx_unit, handle->delimiter, true),
                            TAG, "failed to start soft delimiter");
    }

    parlio_receive_config_t recv_cfg = {
        .delimiter = handle->delimiter,
        .flags.partial_rx_en = true,
    };
    ESP_RETURN_ON_ERROR(parlio_rx_unit_receive(handle->rx_unit, handle->dma_buf, handle->dma_buf_size, &recv_cfg),
                        TAG, "failed to start receive");

    handle->running = true;
    return ESP_OK;
}

esp_err_t logic_capture_read(logic_capture_handle_t handle, const uint8_t **data, size_t *size, int timeout_ms)
{
    ESP_RETURN_ON_FALSE(handle && data && size, ESP_ERR_INVALID_ARG, TAG, "null argument");

    TickType_t ticks = (timeout_ms < 0) ? portMAX_DELAY : pdMS_TO_TICKS(timeout_ms);

    // Wait until we have enough data. The DMA buffer has one extra chunk of
    // padding beyond capture_size, giving us time to stop before it wraps.
    // Run one DMA node (<= 4095 bytes) past capture_size before stopping, so
    // the node holding the last requested bytes is surely complete.  (The
    // stale data seen at the end of S31 captures was the EOF hole; see
    // logic_capture_init().)
    size_t want = handle->capture_size + 4096;
    if (want > handle->dma_buf_size) {
        want = handle->dma_buf_size;
    }
    while (handle->bytes_written < want) {
        if (xSemaphoreTake(handle->data_ready, ticks) != pdTRUE) {
            return ESP_ERR_TIMEOUT;
        }
    }

    // Stop DMA before it wraps into the padding and overwrites the beginning
    logic_capture_stop(handle);

    // Drop any cached copy of the buffer before the CPU reads what the DMA
    // wrote (the PARLIO driver only syncs internal memory on some targets).
    // Harmless where the buffer is not cached.
    if (esp_ptr_external_ram(handle->dma_buf) || esp_ptr_internal(handle->dma_buf)) {
        esp_err_t err = esp_cache_msync(handle->dma_buf, handle->dma_buf_size,
                                        ESP_CACHE_MSYNC_FLAG_DIR_M2C | ESP_CACHE_MSYNC_FLAG_UNALIGNED);
        if (err != ESP_OK && err != ESP_ERR_NOT_SUPPORTED) {
            ESP_LOGW(TAG, "cache invalidate failed: %s", esp_err_to_name(err));
        }
    }

    *data = handle->dma_buf;
    *size = handle->capture_size;
    return ESP_OK;
}

esp_err_t logic_capture_stop(logic_capture_handle_t handle)
{
    ESP_RETURN_ON_FALSE(handle, ESP_ERR_INVALID_ARG, TAG, "null handle");
    if (!handle->running) return ESP_OK;

    // Check for PARLIO RX FIFO overflow before stopping
    uint32_t int_raw = REG_READ(PARL_IO_INT_RAW_REG);
    if (int_raw & PARL_IO_RX_FIFO_WOVF_INT_RAW) {
        ESP_LOGE(TAG, "PARLIO RX FIFO overflow detected — captured data is corrupt");
        REG_WRITE(PARL_IO_INT_CLR_REG, PARL_IO_RX_FIFO_WOVF_INT_CLR);
    }

    if (!handle->use_enable_pin) {
        parlio_rx_soft_delimiter_start_stop(handle->rx_unit, handle->delimiter, false);
    }
    parlio_rx_unit_disable(handle->rx_unit);
    handle->running = false;
    return ESP_OK;
}

esp_err_t logic_capture_deinit(logic_capture_handle_t handle)
{
    if (!handle) return ESP_OK;

    if (handle->running) {
        logic_capture_stop(handle);
    }
    if (handle->delimiter) {
        parlio_del_rx_delimiter(handle->delimiter);
    }
    if (handle->rx_unit) {
        parlio_del_rx_unit(handle->rx_unit);
    }
    if (handle->data_ready) {
        vSemaphoreDelete(handle->data_ready);
    }
    if (handle->dma_buf) {
        free(handle->dma_buf);
    }
    free(handle);
    return ESP_OK;
}

uint32_t logic_capture_get_sample_rate(logic_capture_handle_t handle)
{
    return handle ? handle->sample_rate_hz : 0;
}

uint32_t logic_capture_get_channel_count(logic_capture_handle_t handle)
{
    return handle ? handle->channel_count : 0;
}
