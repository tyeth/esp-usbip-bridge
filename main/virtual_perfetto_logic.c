#include "virtual_perfetto_logic.h"

#include <stdio.h>
#include <string.h>
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/stream_buffer.h"
#include "freertos/idf_additions.h"
#include "cJSON.h"

#include "virtual_device.h"
#include "virtual_cdc.h"
#include "sump.h"
#include "sump_io.h"
#include "logic_capture.h"

static const char *TAG = "vdev_perfetto";

#define IO_RX_SIZE  256
#define IO_TX_SIZE  (32 * 1024)

/* ---- USB descriptors for a CDC-ACM device ---- */

static const uint8_t s_device_desc[] = {
    18,                         /* bLength */
    0x01,                       /* bDescriptorType = DEVICE */
    0x00, 0x02,                 /* bcdUSB = 2.00 */
    0x02,                       /* bDeviceClass = CDC */
    0x00,                       /* bDeviceSubClass */
    0x00,                       /* bDeviceProtocol */
    64,                         /* bMaxPacketSize0 */
    0xFE, 0xCA,                 /* idVendor  = 0xCAFE (test) */
    0x01, 0x40,                 /* idProduct = 0x4001 */
    0x00, 0x01,                 /* bcdDevice = 1.00 */
    1,                          /* iManufacturer */
    2,                          /* iProduct */
    3,                          /* iSerialNumber */
    1,                          /* bNumConfigurations */
};

/* Configuration descriptor: CDC control interface + CDC data interface.
   Total length = 9 (config) + 9 (intf0) + 5+5+4+5 (CDC func) + 7 (ep notify)
                + 9 (intf1) + 7 (ep bulk out) + 7 (ep bulk in) = 67 bytes */
static const uint8_t s_config_desc[] = {
    /* Configuration descriptor */
    9, 0x02,
    67, 0x00,                   /* wTotalLength */
    2,                          /* bNumInterfaces */
    1,                          /* bConfigurationValue */
    0,                          /* iConfiguration */
    0x80,                       /* bmAttributes = bus-powered */
    50,                         /* bMaxPower = 100 mA */

    /* Interface 0: CDC Communication */
    9, 0x04,
    0,                          /* bInterfaceNumber */
    0,                          /* bAlternateSetting */
    1,                          /* bNumEndpoints */
    0x02,                       /* bInterfaceClass = CDC */
    0x02,                       /* bInterfaceSubClass = ACM */
    0x00,                       /* bInterfaceProtocol */
    0,                          /* iInterface */

    /* CDC Header Functional Descriptor */
    5, 0x24, 0x00, 0x20, 0x01,

    /* CDC Call Management Functional Descriptor */
    5, 0x24, 0x01, 0x00, 0x01,

    /* CDC Abstract Control Management Functional Descriptor */
    4, 0x24, 0x02, 0x02,

    /* CDC Union Functional Descriptor */
    5, 0x24, 0x06, 0x00, 0x01,

    /* Endpoint 3 IN — Notification (interrupt) */
    7, 0x05,
    0x83,                       /* bEndpointAddress = EP3 IN */
    0x03,                       /* bmAttributes = interrupt */
    8, 0x00,                    /* wMaxPacketSize = 8 */
    255,                        /* bInterval */

    /* Interface 1: CDC Data */
    9, 0x04,
    1,                          /* bInterfaceNumber */
    0,                          /* bAlternateSetting */
    2,                          /* bNumEndpoints */
    0x0A,                       /* bInterfaceClass = CDC Data */
    0x00,                       /* bInterfaceSubClass */
    0x00,                       /* bInterfaceProtocol */
    0,                          /* iInterface */

    /* Endpoint 2 OUT — Bulk */
    7, 0x05,
    0x02,                       /* bEndpointAddress = EP2 OUT */
    0x02,                       /* bmAttributes = bulk */
    64, 0x00,                   /* wMaxPacketSize = 64 */
    0,                          /* bInterval */

    /* Endpoint 1 IN — Bulk */
    7, 0x05,
    0x81,                       /* bEndpointAddress = EP1 IN */
    0x02,                       /* bmAttributes = bulk */
    64, 0x00,                   /* wMaxPacketSize = 64 */
    0,                          /* bInterval */
};

_Static_assert(sizeof(s_config_desc) == 67, "config descriptor size mismatch");

/* ---- Static instances ---- */

static sump_io_t s_io;
static virtual_cdc_ctx_t s_cdc_ctx;
static virtual_device_t s_vdev;
static bool s_started;
/* Boot self-test: one short capture with the default pins, so a build whose
   capture path can't work says so in /api/capabilities instead of a host
   seeing SUMP runs that return no data. */
static esp_err_t s_selftest_err = ESP_ERR_INVALID_STATE;
static const char *s_selftest_stage = "not run";

/* Boot-time channel pins, D0-D7 from Kconfig; D8-D15 unmapped. */
static const int k_default_gpios[LOGIC_CAPTURE_MAX_CHANNELS] = {
    CONFIG_LOGIC_CAPTURE_GPIO_D0,
    CONFIG_LOGIC_CAPTURE_GPIO_D1,
    CONFIG_LOGIC_CAPTURE_GPIO_D2,
    CONFIG_LOGIC_CAPTURE_GPIO_D3,
    CONFIG_LOGIC_CAPTURE_GPIO_D4,
    CONFIG_LOGIC_CAPTURE_GPIO_D5,
    CONFIG_LOGIC_CAPTURE_GPIO_D6,
    CONFIG_LOGIC_CAPTURE_GPIO_D7,
    -1, -1, -1, -1, -1, -1, -1, -1,
};

/* The SUMP stream buffers, in PSRAM where there is any.  sump_io_create()
   makes them with plain xStreamBufferCreate(), whose storage comes from
   internal RAM: 32 KB of TX buffer that the S31's internal DMA-capable
   heap can't spare (PARLIO's descriptors and stash buffers need it at
   every capture). */
static StreamBufferHandle_t stream_create(size_t size)
{
    StreamBufferHandle_t sb = NULL;
#if CONFIG_SPIRAM
    sb = xStreamBufferCreateWithCaps(size, 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#endif
    if (sb == NULL) {
        sb = xStreamBufferCreateWithCaps(size, 1, MALLOC_CAP_DEFAULT);
    }
    return sb;
}

static void io_destroy(sump_io_t *io)
{
    if (io->rx) {
        vStreamBufferDeleteWithCaps(io->rx);
        io->rx = NULL;
    }
    if (io->tx) {
        vStreamBufferDeleteWithCaps(io->tx);
        io->tx = NULL;
    }
}

static esp_err_t io_create(size_t rx_size, size_t tx_size, sump_io_t *io)
{
    /* Trigger level 1: wake the reader as soon as any data arrives (as
       sump_io_create()). */
    io->rx = stream_create(rx_size);
    io->tx = stream_create(tx_size);
    if (io->rx == NULL || io->tx == NULL) {
        io_destroy(io);
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

esp_err_t virtual_perfetto_logic_start(void)
{
    /* Create stream-buffer I/O for SUMP. */
    esp_err_t err = io_create(IO_RX_SIZE, IO_TX_SIZE, &s_io);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "stream buffers: %s", esp_err_to_name(err));
        return err;
    }

    /* Set up CDC context. */
    memset(&s_cdc_ctx, 0, sizeof(s_cdc_ctx));
    s_cdc_ctx.rx = s_io.rx;
    s_cdc_ctx.tx = s_io.tx;
    s_cdc_ctx.device_desc = s_device_desc;
    s_cdc_ctx.config_desc = s_config_desc;
    s_cdc_ctx.config_desc_len = sizeof(s_config_desc);
    s_cdc_ctx.str_manufacturer = "Espressif";
    s_cdc_ctx.str_product = "ESP Perfetto Logic Analyzer";
    s_cdc_ctx.str_serial = "VIRTUAL-001";
    s_cdc_ctx.bulk_in_ep = 0x81;
    s_cdc_ctx.bulk_out_ep = 0x02;
    s_cdc_ctx.notify_ep = 0x83;

    /* Default line coding: 115200 8N1. */
    uint32_t baud = 115200;
    memcpy(s_cdc_ctx.line_coding, &baud, 4);
    s_cdc_ctx.line_coding[4] = 0;  /* 1 stop bit */
    s_cdc_ctx.line_coding[5] = 0;  /* no parity */
    s_cdc_ctx.line_coding[6] = 8;  /* 8 data bits */

    /* Set up virtual device. */
    memset(&s_vdev, 0, sizeof(s_vdev));
    s_vdev.ops = &virtual_cdc_ops;
    s_vdev.ctx = &s_cdc_ctx;

    /* Fill device descriptor fields for USB/IP export. */
    s_vdev.desc.speed = 2; /* full-speed */
    s_vdev.desc.id_vendor = 0xCAFE;
    s_vdev.desc.id_product = 0x4001;
    s_vdev.desc.bcd_device = 0x0100;
    s_vdev.desc.device_class = 0x02;    /* CDC */
    s_vdev.desc.device_subclass = 0x00;
    s_vdev.desc.device_protocol = 0x00;
    s_vdev.desc.num_configurations = 1;
    s_vdev.desc.configuration_value = 1;
    s_vdev.desc.num_interfaces = 2;

    /* Interface descriptors for USB/IP device list. */
    s_vdev.desc.interfaces[0].interface_class = 0x02;     /* CDC */
    s_vdev.desc.interfaces[0].interface_subclass = 0x02;  /* ACM */
    s_vdev.desc.interfaces[0].interface_protocol = 0x00;
    s_vdev.desc.interfaces[1].interface_class = 0x0A;     /* CDC Data */
    s_vdev.desc.interfaces[1].interface_subclass = 0x00;
    s_vdev.desc.interfaces[1].interface_protocol = 0x00;

    /* Endpoint descriptors for USB/IP. */
    s_vdev.desc.num_endpoints = 3;
    s_vdev.desc.endpoints[0].address = 0x83;
    s_vdev.desc.endpoints[0].attributes = 0x03;  /* interrupt */
    s_vdev.desc.endpoints[0].max_packet_size = 8;
    s_vdev.desc.endpoints[0].interval = 255;
    s_vdev.desc.endpoints[1].address = 0x02;
    s_vdev.desc.endpoints[1].attributes = 0x02;  /* bulk */
    s_vdev.desc.endpoints[1].max_packet_size = 64;
    s_vdev.desc.endpoints[1].interval = 0;
    s_vdev.desc.endpoints[2].address = 0x81;
    s_vdev.desc.endpoints[2].attributes = 0x02;  /* bulk */
    s_vdev.desc.endpoints[2].max_packet_size = 64;
    s_vdev.desc.endpoints[2].interval = 0;

    /* Register the virtual device. */
    err = virtual_device_register(&s_vdev);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "virtual_device_register failed: %s", esp_err_to_name(err));
        io_destroy(&s_io);
        return err;
    }

    logic_capture_config_t capture_defaults = {
        .sample_rate_hz = CONFIG_LOGIC_CAPTURE_SAMPLE_RATE_HZ,
        .enable_gpio = CONFIG_LOGIC_CAPTURE_ENABLE_GPIO,
#if CONFIG_LOGIC_CAPTURE_ENABLE_ACTIVE_LOW
        .enable_active_low = true,
#else
        .enable_active_low = false,
#endif
        .buf_size = 16 * 1024,
    };
    memcpy(capture_defaults.data_gpio, k_default_gpios, sizeof(k_default_gpios));

    size_t free_psram = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    ESP_LOGI(TAG, "Free PSRAM: %u bytes", (unsigned)free_psram);

    sump_config_t sump_cfg = {
        .io = &s_io,
        .capture_defaults = capture_defaults,
        .max_sample_rate_hz = CONFIG_LOGIC_CAPTURE_MAX_SAMPLE_RATE_HZ,
        /* SUMP 0x21: the largest capture that comes back whole (no DMA
           frame end inside it), not free PSRAM, which hosts read as how
           deep a capture may be. */
        .sample_memory_bytes = LOGIC_CAPTURE_CLEAN_MAX_BYTES,
        .device_name = "esp-perfetto-logic",
        /* Internal RAM (xTaskCreate): 32 KB, as on the P4, cost the S31
           a third of its free internal DMA memory.  About 2 KB is used. */
        .task_stack_size = 8192,
    };

    /* Self-test before SUMP owns the capture unit: 16 KB at the default
       rate (32 ms for 4 channels), read back, stopped and freed. */
    {
        logic_capture_handle_t cap = NULL;
        s_selftest_stage = "init";
        s_selftest_err = logic_capture_init(&capture_defaults, &cap);
        if (s_selftest_err == ESP_OK) {
            s_selftest_stage = "start";
            s_selftest_err = logic_capture_start(cap);
        }
        if (s_selftest_err == ESP_OK) {
            const uint8_t *data;
            size_t size;
            s_selftest_stage = "read";
            s_selftest_err = logic_capture_read(cap, &data, &size, 1000);
        }
        if (cap) {
            logic_capture_deinit(cap);
        }
        if (s_selftest_err == ESP_OK) {
            s_selftest_stage = "ok";
        }
        ESP_LOGI(TAG, "capture self-test: %s (%s)", s_selftest_stage, esp_err_to_name(s_selftest_err));
    }

    sump_handle_t sump;
    err = sump_init(&sump_cfg, &sump);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "sump_init failed: %s", esp_err_to_name(err));
        return err;
    }

    s_started = true;
    ESP_LOGI(TAG, "Virtual perfetto-logic device started on %s", s_vdev.desc.busid);
    return ESP_OK;
}

void virtual_perfetto_logic_describe(struct cJSON *features)
{
    if (!s_started || features == NULL) {
        return;
    }
    cJSON *f = cJSON_AddObjectToObject(features, "logic_analyzer");
    cJSON_AddNumberToObject(f, "version", 1);
    /* available: the boot self-test captured data; else error names the
       stage that failed and its esp_err. */
    cJSON_AddBoolToObject(f, "available", s_selftest_err == ESP_OK);
    if (s_selftest_err != ESP_OK) {
        char why[64];
        snprintf(why, sizeof(why), "%s: %s", s_selftest_stage, esp_err_to_name(s_selftest_err));
        cJSON_AddStringToObject(f, "error", why);
    }
    cJSON_AddStringToObject(f, "protocol", "sump");
    cJSON_AddNumberToObject(f, "max_rate_hz", CONFIG_LOGIC_CAPTURE_MAX_SAMPLE_RATE_HZ);
    cJSON_AddNumberToObject(f, "channels", LOGIC_CAPTURE_MAX_CHANNELS);
    /* The capture ceiling: bytes, and samples at the boot pin map's width
       (a power of two covering the highest mapped channel; 4 for D0-D3). */
    unsigned width = 1;
    int top = -1;
    for (int i = 0; i < LOGIC_CAPTURE_MAX_CHANNELS; i++) {
        if (k_default_gpios[i] >= 0) {
            top = i;
        }
    }
    while ((int)width <= top) {
        width <<= 1;
    }
    cJSON_AddNumberToObject(f, "max_capture_bytes", LOGIC_CAPTURE_CLEAN_MAX_BYTES);
    cJSON_AddNumberToObject(f, "max_samples", (double)LOGIC_CAPTURE_CLEAN_MAX_BYTES * 8 / width);
    cJSON *pins = cJSON_AddArrayToObject(f, "default_gpios");
    int last = LOGIC_CAPTURE_MAX_CHANNELS - 1;
    while (last > 0 && k_default_gpios[last] < 0) {
        last--;
    }
    for (int i = 0; i <= last; i++) {
        cJSON_AddItemToArray(pins, cJSON_CreateNumber(k_default_gpios[i]));
    }
    cJSON_AddStringToObject(f, "usbip_busid", s_vdev.desc.busid);
    char vid_pid[10];
    snprintf(vid_pid, sizeof(vid_pid), "%04x:%04x", s_vdev.desc.id_vendor, s_vdev.desc.id_product);
    cJSON_AddStringToObject(f, "vid_pid", vid_pid);
}
