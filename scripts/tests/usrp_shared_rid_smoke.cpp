#include "usrp_wifi_rid_rx.h"
#include "usrp_wrapper.h"

#include <chrono>
#include <cstdio>
#include <cstring>
#include <thread>

int main() {
  // Crossbow standby must be able to open RX2 before GNSS TX exists.
  if (usrp_wifi_rid_start(0, "RX2", 30.0, 0.1024, 0.1,
                          24.795, 120.992) != 0) {
    std::fprintf(stderr, "[shared-rid-smoke] RX-only start failed\n");
    return 1;
  }
  std::this_thread::sleep_for(std::chrono::seconds(2));
  char rx_only_status[512] = {0};
  usrp_wifi_rid_get_status(rx_only_status, sizeof(rx_only_status));
  std::printf("[shared-rid-smoke] RX-only: %s\n", rx_only_status);
  if (std::strncmp(rx_only_status, "ERROR,", 6) == 0) {
    usrp_wifi_rid_stop();
    usrp_close();
    return 2;
  }

  // Creates the GNSS TX channel/stream but deliberately sends no IQ samples.
  if (usrp_init(1575.42e6, 2.6e6, 0.0, 0, USRP_SAMPLE_FMT_SHORT) != 0) {
    std::fprintf(stderr, "[shared-rid-smoke] USRP init failed\n");
    return 3;
  }
  const int started = usrp_wifi_rid_start(0, "RX2", 30.0, 0.1024, 0.1,
                                          24.795, 120.992);
  if (started != 0) {
    std::fprintf(stderr, "[shared-rid-smoke] RX start failed\n");
    usrp_close();
    return 4;
  }
  std::this_thread::sleep_for(std::chrono::seconds(3));
  char status[512] = {0};
  usrp_wifi_rid_get_status(status, sizeof(status));
  std::printf("[shared-rid-smoke] %s\n", status);
  const bool failed = std::strncmp(status, "ERROR,", 6) == 0;
  const bool tx_rate_changed = std::strstr(status, "tx=2.600MSps") == nullptr;
  usrp_wifi_rid_stop();
  usrp_close();
  return failed ? 5 : (tx_rate_changed ? 6 : 0);
}
