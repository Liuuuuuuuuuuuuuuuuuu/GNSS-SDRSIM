#include "usrp_wifi_rid_rx.h"
#include "usrp_wrapper.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <thread>
#include <vector>

int main(int argc, char **argv) {
  const double tx_rate = argc > 1 ? std::atof(argv[1]) : 2.6e6;
  const double duration_s = argc > 2 ? std::atof(argv[2]) : 5.0;
  const int rx_channel = argc > 3 ? std::atoi(argv[3]) : 0;
  if (tx_rate <= 0.0 || duration_s <= 0.0) return 64;

  // Zero baseband, zero gain: exercises USB/FPGA/host transport without an
  // intentional RF waveform. Do not attach a TX antenna during this test.
  if (usrp_init(1575.42e6, tx_rate, 0.0, 0, USRP_SAMPLE_FMT_SHORT) != 0)
    return 1;
  if (usrp_wifi_rid_start(rx_channel, "RX2", 30.0, 0.1024, 0.1,
                          24.795, 120.992) != 0) {
    usrp_close();
    return 2;
  }

  constexpr double chunk_s = 0.02;
  const size_t samples = static_cast<size_t>(std::llround(tx_rate * chunk_s));
  std::vector<int16_t> zeros(samples * 2, 0);
  for (int i = 0; i < 20; ++i) usrp_send(zeros.data(), samples);

  const auto begin = std::chrono::steady_clock::now();
  auto next = begin;
  while (std::chrono::duration<double>(std::chrono::steady_clock::now() - begin).count()
         < duration_s) {
    next += std::chrono::milliseconds(20);
    usrp_send(zeros.data(), samples);
    std::this_thread::sleep_until(next);
  }
  std::this_thread::sleep_for(std::chrono::milliseconds(100));

  unsigned long long rx_overflows = 0, decoder_drops = 0, decoded_chunks = 0;
  usrp_wifi_rid_get_counters(&rx_overflows, &decoder_drops, &decoded_chunks);
  const unsigned long long tx_underflows = usrp_tx_underflow_count();
  const unsigned long long tx_sequence = usrp_tx_sequence_error_count();
  char status[512] = {0};
  usrp_wifi_rid_get_status(status, sizeof(status));
  std::printf("FULL_DUPLEX tx_ch=0 rx_ch=%d tx=%.1fMSps duration=%.1fs tx_underflow=%llu "
              "tx_seq=%llu rx_overflow=%llu decoder_drop=%llu chunks=%llu status=%s\n",
              rx_channel, tx_rate / 1e6, duration_s, tx_underflows, tx_sequence,
              rx_overflows, decoder_drops, decoded_chunks, status);
  usrp_wifi_rid_stop();
  usrp_close();
  return (tx_underflows || tx_sequence || rx_overflows || decoder_drops) ? 3 : 0;
}
