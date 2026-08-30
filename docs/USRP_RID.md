# USRP Remote ID integration

GNSS-SDRSIM can decode 802.11b OpenDroneID on the same B210 that transmits GNSS.
Press **Ctrl+U** in the GNSS-SDRSIM window to open the USRP receiver settings.

The settings dialog controls:

- receiver executable and UHD device arguments;
- RX channel, antenna and gain;
- decode chunk duration and power threshold;
- observer latitude/longitude used to calculate radar bearing and range;
- optional automatic start.

`Share GNSS-SDRSIM's open B210` is required for the primary B210. The GUI
migrates old `sharedDevice=false` settings to the shared mode and does not
allow the option to be disabled. No second UHD device handle or receiver
process is created:

- GNSS uses RF chain A TX channel 0 and its `TX/RX` antenna port;
- RID uses the same RF chain A RX channel 0 and its `RX2` antenna port at
  2437 MHz / 20.8 MS/s;
- TX and RX use the same `multi_usrp` instance;
- the 802.11b receiver is stopped before the USRP object is closed or retuned.

20.8 MS/s is compatible with every GNSS-SDRSIM TX rate (2.6, 5.2 and
20.8 MS/s). A 26→25 polyphase stage converts it to the decoder's required
20.0 MS/s clock before DSSS processing. Capture and decoding run on separate
threads so CUDA/DSSS work does not pause USB reception.

Crossbow **START** opens the shared B210 handle and TX streamer without
scheduling or sending IQ. The RID controller then attaches RX2 to that handle
for passive monitoring. Switching to SPOOF and pressing **START** reuses the
same handle; it does not reopen the B210. Ctrl+U remains available for receiver
gain, antenna and observer settings. Auto-start waits until the shared device
is fully initialized.

### Physical connection used by the local setup

When both connectors are in the **RF A** group, use UHD channel `0`:

```text
RF A TX/RX  -> GNSS TX antenna
RF A RX2    <- attenuator <- ESP32 RF output
RF B ports  -> unused
```

If RX2 is instead physically under the RF B group, select channel `1` in the
Ctrl+U dialog. Ettus specifies a maximum of -15 dBm into any B200/B210 RF input:
https://kb.ettus.com/B200/B210/B200mini/B205mini/B206mini . For a direct coax
connection, required attenuation is at least `ESP32 output dBm + 15 dB`; include
additional margin and verify the level at RX2 where possible.

The standalone receiver is retained for bench testing with a physically
different USRP. It must not be launched against the B210 already opened by
GNSS-SDRSIM. Build it with:

```bash
cd /home/user/GNSS-SDRSIM-next-gui-hardening-refresh-20260803
make usrp-rid-receiver
```

The optional Make target extracts the receiver implementation from the sibling
`rid_position_simulator/native_receiver` source tree and produces the local
`bin/usrp-rid-receiver`. Override `USRP_RID_SOURCE_DIR=/path/to/native_receiver`
when the source project is stored elsewhere. It is intentionally not part of
the default `all` target.

The controller reads `RID,uas_id,lat,lon,counter,sample` events, validates the
coordinates, calculates geometry relative to the configured observer and emits
the normal GNSS-SDRSIM JSON schema to `127.0.0.1:39001` with source
`esp32-rid`, emitter `esp32`, and receiver `usrp-rx2`. Targets therefore use
the existing identity tracking, expiry, Crossbow target list and radar rendering.

## Live PCAP and tshark verification

Every CRC-valid 802.11 Beacon reconstructed from B210 IQ is also written with a
minimal radiotap header to `/tmp/b210-rid-live.pcap`. The same packet is streamed
directly to a persistent `tshark -r -` process; there is no disk-read polling in
the live path. The OpenDroneID dissector extracts the actual SSID, Basic ID,
latitude, longitude, message counter, and tshark frame number.

Live capture storage is bounded. Each file is limited to 100 MiB and only five
files are kept: the active file plus `.1` through `.4`, with `.1` being the most
recent closed file. Rotation deletes `.4` before shifting the remaining files.
Manually exported captures under `logs/` are not part of this automatic set.

The radar keeps the native decoder as its low-latency coordinate source. A
second `capture_only` metadata event marks the matching target as tshark-verified
without appending a duplicate trajectory point. The Crossbow Live Capture table
shows `TSHARK / RX2` only after that verification event has arrived.

Inspect the current capture independently with:

```bash
tshark -r /tmp/b210-rid-live.pcap -Y opendroneid \
  -T fields -E occurrence=f -e frame.number -e wlan.ssid \
  -e OpenDroneID.basicID_id_asc -e OpenDroneID.loc_lat \
  -e OpenDroneID.loc_lon -e OpenDroneID.counter
```

`tshark` does not demodulate B210 IQ. The CUDA/C++ receiver must first recover
and FCS-check the 802.11 PSDU; tshark is the independent protocol parsing and
display stage.

## RX resource arbitration

The B210's RX channels share the RX tuning/streaming domain. The internal BLE
AoA receiver and the 20 MS/s Wi-Fi RID receiver are therefore mutually
exclusive: starting one stops the other. External USB Wi-Fi monitor adapters
and Bluetooth HCI bridges remain independent and may continue running.

The external-process fallback must use a second USRP. Selecting the same B210
from two processes will fail with a UHD device-busy error.

Serial `POS` messages from the ESP32 are ground truth and are intentionally not
accepted by this RF detection path. Use `/home/user/esp32-rid-console` for ESP32
control and monitoring.

## Full-duplex stress test

With the TX antenna disconnected, the transport can be tested using zero IQ at
zero TX gain:

```bash
make test-usrp-full-duplex
```

The local MyB210/USB 3 test covered TX rates 2.6, 5.2 and 20.8 MS/s while RX
remained at 20.8 MS/s in `sc16`. After setting `num_recv_frames=128`, all three
rates completed without steady-state TX underflow, TX sequence error, RX
overflow or decoder queue drop. The worst case (20.8 + 20.8 MS/s) was also run
for 30 seconds with 292 chunks and zero transport/decode drops.
