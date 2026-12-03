#pragma once

#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"
#include "driver/gpio.h"

#ifdef __cplusplus
extern "C" {
#endif

#define LOGIC_CAPTURE_MAX_CHANNELS 16

/** Room left between the end of the requested data and the DMA frame end. */
#define LOGIC_CAPTURE_EOF_MARGIN 8192
/** Largest capture (bytes) whose data never crosses a DMA frame end (one
    64512-byte frame minus the margin).  Larger captures lose ~4 KB before
    each 64512-byte boundary on the ESP32-S31. */
#define LOGIC_CAPTURE_CLEAN_MAX_BYTES (4032 * 16 - LOGIC_CAPTURE_EOF_MARGIN)

typedef struct logic_capture *logic_capture_handle_t;

typedef struct {
    uint32_t sample_rate_hz;                              ///< Sample rate in Hz (0 = max available)
    int data_gpio[LOGIC_CAPTURE_MAX_CHANNELS];            ///< GPIO for each channel, -1 for unused
    gpio_num_t enable_gpio;                               ///< Input enable/valid pin, -1 if unused
    bool enable_active_low;                               ///< True if enable pin is active-low
    uint32_t buf_size;                                    ///< DMA receive buffer size in bytes
} logic_capture_config_t;

/**
 * @brief Initialize the logic capture peripheral
 *
 * @param config Configuration
 * @param[out] handle Returned handle
 * @return ESP_OK on success
 */
esp_err_t logic_capture_init(const logic_capture_config_t *config, logic_capture_handle_t *handle);

/**
 * @brief Start capturing logic signals
 *
 * Begins continuous capture. Use logic_capture_read() to retrieve data.
 *
 * @param handle Capture handle
 * @return ESP_OK on success
 */
esp_err_t logic_capture_start(logic_capture_handle_t handle);

/**
 * @brief Read captured data (blocks until data available)
 *
 * @param handle Capture handle
 * @param[out] data Pointer set to captured data buffer (valid until next read)
 * @param[out] size Number of bytes available
 * @param timeout_ms Timeout in ms (-1 = forever)
 * @return ESP_OK on success, ESP_ERR_TIMEOUT on timeout
 */
esp_err_t logic_capture_read(logic_capture_handle_t handle, const uint8_t **data, size_t *size, int timeout_ms);

/**
 * @brief Stop capturing
 *
 * @param handle Capture handle
 * @return ESP_OK on success
 */
esp_err_t logic_capture_stop(logic_capture_handle_t handle);

/**
 * @brief Deinitialize and free resources
 *
 * @param handle Capture handle
 * @return ESP_OK on success
 */
esp_err_t logic_capture_deinit(logic_capture_handle_t handle);

/**
 * @brief Get the actual sample rate achieved after clock divider rounding
 *
 * @param handle Capture handle
 * @return Actual sample rate in Hz
 */
uint32_t logic_capture_get_sample_rate(logic_capture_handle_t handle);

/**
 * @brief Get the number of active channels (data width)
 *
 * @param handle Capture handle
 * @return Number of channels (power of 2)
 */
uint32_t logic_capture_get_channel_count(logic_capture_handle_t handle);

#ifdef __cplusplus
}
#endif
