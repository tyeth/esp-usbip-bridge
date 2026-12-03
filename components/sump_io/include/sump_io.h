// Local copy of adafruit/esp-perfetto-logic components/sump_io (c367aaa),
// shadowing the managed component, with sump_io_write() fixed to write all
// of a buffer larger than the TX stream buffer.  Drop it once the fix is
// upstream and main/idf_component.yml pins a commit with it.
#pragma once

#include <stddef.h>
#include <stdint.h>
#include "freertos/FreeRTOS.h"
#include "freertos/stream_buffer.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    StreamBufferHandle_t rx;  // host -> device (commands)
    StreamBufferHandle_t tx;  // device -> host (data)
} sump_io_t;

/**
 * @brief Create a sump_io with internally allocated stream buffers
 *
 * @param rx_size Size of the RX (command) buffer in bytes
 * @param tx_size Size of the TX (data) buffer in bytes
 * @param[out] io Populated I/O handle
 * @return ESP_OK on success
 */
esp_err_t sump_io_create(size_t rx_size, size_t tx_size, sump_io_t *io);

/**
 * @brief Free stream buffers created by sump_io_create
 */
void sump_io_destroy(sump_io_t *io);

// Convenience wrappers

static inline size_t sump_io_read(sump_io_t *io, void *buf, size_t len, TickType_t timeout)
{
    return xStreamBufferReceive(io->rx, buf, len, timeout);
}

// Writes all of data unless the timeout expires.  xStreamBufferSend() on a
// stream buffer waits for at most the buffer's capacity of space and returns
// how much it wrote, so one call with len larger than the TX buffer (a whole
// capture handed over by logic_capture_read()) wrote the first ~32 KB and the
// caller, which ignores the count, dropped the rest.
static inline size_t sump_io_write(sump_io_t *io, const void *data, size_t len, TickType_t timeout)
{
    const uint8_t *p = (const uint8_t *)data;
    size_t done = 0;
    while (done < len) {
        size_t n = xStreamBufferSend(io->tx, p + done, len - done, timeout);
        if (n == 0) {
            break;      // timed out
        }
        done += n;
    }
    return done;
}

static inline void sump_io_reset_tx(sump_io_t *io)
{
    xStreamBufferReset(io->tx);
}

#ifdef __cplusplus
}
#endif
