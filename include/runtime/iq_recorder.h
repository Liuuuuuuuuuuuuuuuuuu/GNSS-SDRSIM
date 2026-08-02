#ifndef IQ_RECORDER_H
#define IQ_RECORDER_H

#include <stddef.h>
#include <stdint.h>

#include "bdssim.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Start one headerless interleaved-I/Q recording for the current START-to-STOP
 * session. The sample representation follows cfg->byte_output:
 *   true  -> signed 8-bit I,Q (sc8)
 *   false -> signed 16-bit little-endian I,Q (sc16_le)
 *
 * Returns 0 when recording started, 1 when disabled, and -1 on an error.
 */
int iq_recorder_start(const sim_config_t *cfg, double center_frequency_hz);

/* Append num_samples complex samples from the generator's interleaved SC16 buffer. */
size_t iq_recorder_write(const int16_t *iq_data, size_t num_samples);

/* Finish the current session and write/update its JSON sidecar. */
void iq_recorder_stop(void);

/* Non-zero only while a recording file is open. */
int iq_recorder_is_active(void);

#ifdef __cplusplus
}
#endif

#endif /* IQ_RECORDER_H */
