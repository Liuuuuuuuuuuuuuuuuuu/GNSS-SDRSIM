#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "channel.h"
#include "globals.h"
#include "orbits.h"

int prn_max = 63;
int utc_bdt_diff = 4;
int utc_gpst_diff = 18;
double g_t_tx = 0.0;
double g_bds_if_offset_hz = 0.0;
double g_gps_if_offset_hz = 0.0;
bds_ephemeris_t eph[MAX_SAT];
uint8_t prn_code[MAX_SAT][CODE_LEN];
uint8_t gps_prn_code[GPS_EPH_SLOTS][GPS_CA_LEN];

void get_subframe_bits(int prn, int sf_id, int week, double sow,
                       double frame_len, uint8_t *out)
{
    (void)prn; (void)sf_id; (void)week; (void)sow; (void)frame_len;
    memset(out, 0, 300);
}

void get_subframe_bits_gps(int prn, int sf_id, int week, double sow,
                           double frame_len, uint8_t *out)
{
    get_subframe_bits(prn, sf_id, week, sow, frame_len, out);
}

static double wrapped_chip_error(double actual, double expected)
{
    double error = fmod(actual - expected, (double)CODE_LEN);
    if(error > CODE_LEN / 2.0) error -= CODE_LEN;
    if(error < -CODE_LEN / 2.0) error += CODE_LEN;
    return error;
}

static void require_close(const char *name, double actual, double expected,
                          double tolerance)
{
    if(fabs(actual - expected) > tolerance) {
        fprintf(stderr, "%s: actual %.12f expected %.12f\n",
                name, actual, expected);
        exit(1);
    }
}

int main(void)
{
    const double rx0 = 1000.0 * 604800.0 + 12345.6789;
    const double rho0 = 21400000.0;
    const double rho_rate = 850.0;
    const double dt = 0.001;
    const int duration_ms = 10 * 60 * 1000;
    channel_t channel;

    g_t_tx = rx0;
    channel_reset(&channel, 19, rho0, 0);
    channel.pseudorange_rate = rho_rate;
    channel.code_rate = CHIPRATE * (1.0 - rho_rate / CLIGHT);

    for(int k = 1; k <= duration_ms; ++k) {
        channel.code_phase += channel.code_rate * dt;
        while(channel.code_phase >= CODE_LEN) channel.code_phase -= CODE_LEN;
        while(channel.code_phase < 0.0) channel.code_phase += CODE_LEN;

        channel.pseudorange = rho0 + rho_rate * (k * dt);
        const double rx = rx0 + k * dt;
        channel_sync_navigation(&channel, channel.pseudorange, rx);
    }

    const double rx_end = rx0 + duration_ms * dt;
    const double rho_end = rho0 + rho_rate * duration_ms * dt;
    const double tx_end = rx_end - rho_end / CLIGHT;
    const double sow_end = tx_end - floor(tx_end / 604800.0) * 604800.0;
    const double expected_phase =
        (sow_end * 1000.0 - floor(sow_end * 1000.0)) * CODE_LEN;
    require_close("10-minute code phase",
                  wrapped_chip_error(channel.code_phase, expected_phase),
                  0.0, 0.5);

    const double sf_start = floor(sow_end / 6.0) * 6.0;
    const int ms_in_subframe = (int)((sow_end - sf_start) * 1000.0);
    if(channel.bit_ptr != (uint16_t)(ms_in_subframe / 20) ||
       channel.ms_count != (uint8_t)(ms_in_subframe % 20)) {
        fprintf(stderr, "NAV index mismatch: bit=%u ms=%u expected bit=%d ms=%d\n",
                channel.bit_ptr, channel.ms_count,
                ms_in_subframe / 20, ms_in_subframe % 20);
        return 1;
    }
    require_close("per-channel transmit time", channel.pseudorange,
                  rho_end, 1e-6);

    puts("channel time synchronization test passed");
    return 0;
}
