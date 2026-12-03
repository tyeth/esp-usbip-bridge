#ifndef VIRTUAL_PERFETTO_LOGIC_H
#define VIRTUAL_PERFETTO_LOGIC_H

#include "esp_err.h"

/* Register a virtual CDC-ACM device that runs the SUMP/Perfetto logic
   analyzer internally.  The device appears as a USB serial port to the
   USB/IP host.  Call after usb_backend_start(). */
esp_err_t virtual_perfetto_logic_start(void);

/* The analyser as GET /api/capabilities lists it (features.logic_analyzer):
   max_rate_hz (the SUMP divider base, the same value as SUMP metadata key
   0x23), channels (the most a capture can map), default_gpios (D0.. at
   boot, -1 = unmapped), usbip_busid and vid/pid.  `features` is the cJSON
   object to add it to; does nothing before virtual_perfetto_logic_start()
   succeeds. */
struct cJSON;
void virtual_perfetto_logic_describe(struct cJSON *features);

#endif
