#ifndef USRP_WIFI_RID_RX_H
#define USRP_WIFI_RID_RX_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Start the 20 MS/s 802.11b OpenDroneID receiver on an RX channel of the
 * shared GNSS-SDRSIM USRP.  In passive Crossbow standby the shared handle is
 * opened RX-only, then reused if the GNSS transmitter is launched later.
 */
int usrp_wifi_rid_start(int channel, const char *antenna, double gain_db,
                        double chunk_seconds, double power_threshold,
                        double observer_lat, double observer_lon);
void usrp_wifi_rid_stop(void);
int usrp_wifi_rid_is_active(void);
int usrp_wifi_rid_get_status(char *buffer, size_t buffer_size);
void usrp_wifi_rid_get_counters(unsigned long long *rx_overflows,
                                unsigned long long *decoder_drops,
                                unsigned long long *decoded_chunks);

#ifdef __cplusplus
}
#endif

#endif
