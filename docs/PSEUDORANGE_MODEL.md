# Pseudorange and transmit-time synchronization

The simulator evaluates one corrected pseudorange for every channel at the
start and end of each dynamics interval:

```text
rho = geometric_range - c * satellite_clock + optional_ionosphere
```

Satellite position is evaluated at the iterated transmit time and rotated to
the receive-time ECEF frame to account for Earth rotation.  The rate used by
the signal generator is the finite difference of the complete model:

```text
rho_rate = (rho_end - rho_start) / interval_seconds
carrier  = IF - carrier_frequency * rho_rate / c
code     = chip_rate * (1 - rho_rate / c)
```

Using the complete pseudorange difference keeps clock and enabled ionosphere
terms consistent with the generated carrier and code.  Code phase remains
continuous between samples; it is not hard-reset during a dynamics update.

NAV data indices are derived once per generated millisecond from the absolute
transmit time of each channel:

```text
transmit_time[channel] = receive_time - rho[channel] / c
```

Consequently `nav_sf_start`, `sf_id`, `bit_ptr`, and `ms_count` cannot drift
away from the code delay.  No common fixed propagation delay is used: MEO,
IGSO, GEO, BDS, and GPS channels retain their individual propagation times.

Run the long-duration timing regression with:

```bash
make test-channel-time-sync
```

The test propagates a channel for ten simulated minutes and compares its code
phase and NAV indices against the absolute transmit-time solution.
