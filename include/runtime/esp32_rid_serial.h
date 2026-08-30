#ifndef ESP32_RID_SERIAL_H
#define ESP32_RID_SERIAL_H

#ifdef __cplusplus
extern "C" {
#endif

/* Send `CONFIG,lat,lon,xmin,xmax,ymin,ymax,radius` to the ESP32 RID
 * controller (esp32_rid_controller protocol) over its USB-serial port, so
 * the simulated UAV scene stays centered on the Crossbow observer position.
 * Best-effort / no-op if no ESP32 serial port is found or open fails.
 * Safe to call on every observer-position update: deduped and rate-limited
 * internally so repeated identical calls do not flood the serial link. */
void esp32_rid_serial_set_observer_pos(double lat_deg, double lon_deg);

/* Close the serial port if open. Call on app exit. */
void esp32_rid_serial_close(void);

#ifdef __cplusplus
}
#endif

#endif
