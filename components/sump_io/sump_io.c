#include "sump_io.h"
#include "esp_err.h"
#include "esp_check.h"

static const char *TAG = "sump_io";

esp_err_t sump_io_create(size_t rx_size, size_t tx_size, sump_io_t *io)
{
    ESP_RETURN_ON_FALSE(io, ESP_ERR_INVALID_ARG, TAG, "null io");

    // Trigger level 1: wake reader as soon as any data arrives
    io->rx = xStreamBufferCreate(rx_size, 1);
    ESP_RETURN_ON_FALSE(io->rx, ESP_ERR_NO_MEM, TAG, "failed to create rx stream");

    io->tx = xStreamBufferCreate(tx_size, 1);
    if (!io->tx) {
        vStreamBufferDelete(io->rx);
        io->rx = NULL;
        ESP_RETURN_ON_FALSE(false, ESP_ERR_NO_MEM, TAG, "failed to create tx stream");
    }

    return ESP_OK;
}

void sump_io_destroy(sump_io_t *io)
{
    if (!io) return;
    if (io->rx) {
        vStreamBufferDelete(io->rx);
        io->rx = NULL;
    }
    if (io->tx) {
        vStreamBufferDelete(io->tx);
        io->tx = NULL;
    }
}
