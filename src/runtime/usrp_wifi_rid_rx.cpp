#include "usrp_wifi_rid_rx.h"
#include "usrp_wrapper.h"

// Reuse the verified DSSS/DBPSK/FCS/OpenDroneID decoder implementation while
// replacing its standalone UHD ownership and main entry point below.
#define main rid_usrp_receiver_standalone_main_disabled
#include "../../../rid_position_simulator/native_receiver/rid_usrp_receiver.cpp"
#undef main

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <atomic>
#include <condition_variable>
#include <cstdio>
#include <deque>
#include <mutex>
#include <memory>
#include <set>
#include <sstream>
#include <thread>

uhd::usrp::multi_usrp::sptr usrp_get_dev(void);

namespace {

struct SharedSettings {
  int channel = 0;
  std::string antenna = "RX2";
  double gain_db = 30.0;
  double chunk_seconds = 0.1024;
  double power_threshold = 0.1;
  double observer_lat = 24.795;
  double observer_lon = 120.992;
};

constexpr double kSharedRxRate = 20.8e6;

std::atomic<bool> g_shared_active{false};
std::thread g_shared_thread;
std::mutex g_status_mutex;
std::string g_status = "Stopped";
std::atomic<unsigned long long> g_rx_overflows{0};
std::atomic<unsigned long long> g_decoder_drops{0};
std::atomic<unsigned long long> g_decoded_chunks{0};

void set_shared_status(const std::string &status) {
  std::lock_guard<std::mutex> lock(g_status_mutex);
  g_status = status;
}

double radians(double deg) { return deg * M_PI / 180.0; }

void geometry(const SharedSettings &settings, double lat, double lon,
              double *distance, double *bearing) {
  constexpr double earth_radius = 6371000.0;
  const double lat1 = radians(settings.observer_lat);
  const double lat2 = radians(lat);
  const double dlat = lat2 - lat1;
  const double dlon = radians(lon - settings.observer_lon);
  const double a = std::sin(dlat * 0.5) * std::sin(dlat * 0.5) +
                   std::cos(lat1) * std::cos(lat2) *
                       std::sin(dlon * 0.5) * std::sin(dlon * 0.5);
  *distance = earth_radius * 2.0 *
              std::atan2(std::sqrt(a), std::sqrt(std::max(0.0, 1.0 - a)));
  const double y = std::sin(dlon) * std::cos(lat2);
  const double x = std::cos(lat1) * std::sin(lat2) -
                   std::sin(lat1) * std::cos(lat2) * std::cos(dlon);
  *bearing = std::fmod(std::atan2(y, x) * 180.0 / M_PI + 360.0, 360.0);
}

std::vector<Cf32> normalize_to_20_msps(const std::vector<Cf32> &input,
                                       double actual_rate) {
  if (std::abs(actual_rate - kSampleRate) < 1.0) return input;
  // With the normal GNSS 2.6 MS/s TX rate, B210 selects a 20.8 MHz master
  // clock and produces exactly 20.8 MS/s RX. Convert 26 input samples to 25
  // output samples before invoking the decoder's verified 20->11 resampler.
  if (std::abs(actual_rate - 20.8e6) > 1000.0)
    throw std::runtime_error("unsupported shared RX rate " +
                             std::to_string(actual_rate) +
                             " (expected 20 or 20.8 MS/s)");
  constexpr int radius = 12;
  constexpr int phases = 25;
  constexpr double cutoff = 25.0 / 52.0;
  static const auto weights = [] {
    std::array<std::array<float, 2 * radius>, phases> bank{};
    for (int phase = 0; phase < phases; ++phase) {
      const double fraction = phase / static_cast<double>(phases);
      double sum = 0.0;
      for (int slot = 0; slot < 2 * radius; ++slot) {
        const int tap = slot - radius + 1;
        const double d = fraction - tap;
        const double sinc = std::abs(d) < 1e-12
            ? 2.0 * cutoff
            : std::sin(2.0 * M_PI * cutoff * d) / (M_PI * d);
        const double window = 0.54 + 0.46 * std::cos(M_PI * d / radius);
        bank[phase][slot] = static_cast<float>(sinc * window);
        sum += bank[phase][slot];
      }
      for (float &weight : bank[phase]) weight /= static_cast<float>(sum);
    }
    return bank;
  }();
  const size_t output_size = input.size() * 25 / 26;
  std::vector<Cf32> output(output_size);
  for (size_t m = 0; m < output_size; ++m) {
    const size_t scaled = m * 26;
    const int center = static_cast<int>(scaled / 25);
    const int phase = static_cast<int>(scaled % 25);
    Cf32 value{};
    for (int slot = 0; slot < 2 * radius; ++slot) {
      const int index = center + slot - radius + 1;
      if (index >= 0 && static_cast<size_t>(index) < input.size())
        value += input[static_cast<size_t>(index)] * weights[phase][slot];
    }
    output[m] = value;
  }
  return output;
}

std::string escape_json(const std::string &text) {
  std::string out;
  out.reserve(text.size() + 8);
  for (unsigned char c : text) {
    switch (c) {
      case '"': out += "\\\""; break;
      case '\\': out += "\\\\"; break;
      case '\n': out += "\\n"; break;
      case '\r': out += "\\r"; break;
      case '\t': out += "\\t"; break;
      default:
        if (c >= 0x20) out.push_back(static_cast<char>(c));
        break;
    }
  }
  return out;
}

void publish_positions(int udp, const sockaddr_in &destination,
                       const SharedSettings &settings,
                       const std::vector<RidPosition> &positions) {
  for (const RidPosition &position : positions) {
    double distance = 0.0;
    double bearing = 0.0;
    geometry(settings, position.latitude, position.longitude, &distance, &bearing);
    const std::string id = escape_json(position.uas_id);
    const std::string ssid = escape_json(position.ssid);
    const std::string mac = escape_json(position.mac);
    char json[2048];
    const int length = std::snprintf(
        json, sizeof(json),
        "{\"detected\":true,\"confidence\":0.94,\"source\":\"esp32-rid\","
        "\"emitter\":\"esp32\",\"receiver\":\"usrp-rx2\","
        "\"vendor\":\"odid\",\"model\":\"esp32-wifi-rid\","
        "\"device_id\":\"%s\",\"mac\":\"%s\",\"essid\":\"%s\","
        "\"ssid\":\"%s\",\"remote_id\":true,\"rid\":true,"
        "\"remote_id_id\":\"%s\",\"drone_lat\":%.8f,\"drone_lon\":%.8f,"
        "\"bearing_deg\":%.3f,\"distance_m\":%.3f,\"channel\":6,"
        "\"frame_counter\":%u,\"sample_index\":%.0f}",
        id.c_str(), mac.c_str(), ssid.c_str(), ssid.c_str(), id.c_str(),
        position.latitude, position.longitude,
        bearing, distance, static_cast<unsigned>(position.counter),
        static_cast<double>(position.sample));
    if (length > 0 && static_cast<size_t>(length) < sizeof(json)) {
      sendto(udp, json, static_cast<size_t>(length), MSG_NOSIGNAL,
             reinterpret_cast<const sockaddr *>(&destination), sizeof(destination));
    }
  }
}

void publish_tshark_record(int udp, const sockaddr_in &destination,
                           const TsharkRecord &record) {
  const std::string id = escape_json(record.uas_id);
  const std::string ssid = escape_json(record.ssid);
  const std::string mac = escape_json(record.mac);
  char json[2048];
  const int length = std::snprintf(
      json, sizeof(json),
      "{\"detected\":true,\"confidence\":0.99,\"source\":\"esp32-rid\","
      "\"emitter\":\"esp32\",\"receiver\":\"usrp-rx2\","
      "\"vendor\":\"odid\",\"model\":\"esp32-wifi-rid\","
      "\"device_id\":\"%s\",\"remote_id_id\":\"%s\",\"mac\":\"%s\","
      "\"essid\":\"%s\",\"ssid\":\"%s\",\"remote_id\":true,\"rid\":true,"
      "\"drone_lat\":%.8f,\"drone_lon\":%.8f,\"channel\":6,"
      "\"frame_counter\":%u,\"tshark_frame\":%.0f,"
      "\"capture_only\":true,\"capture_verified\":true,"
      "\"capture_backend\":\"tshark\",\"pcap_path\":\"/tmp/b210-rid-live.pcap\"}",
      id.c_str(), id.c_str(), mac.c_str(), ssid.c_str(), ssid.c_str(), record.latitude,
      record.longitude, record.counter, static_cast<double>(record.frame_number));
  if (length > 0 && static_cast<size_t>(length) < sizeof(json))
    sendto(udp, json, static_cast<size_t>(length), MSG_NOSIGNAL,
           reinterpret_cast<const sockaddr *>(&destination), sizeof(destination));
}

void receiver_main(SharedSettings settings) {
  int udp = -1;
  uhd::rx_streamer::sptr stream;
  try {
    if (!usrp_get_dev() && usrp_ensure_rx_device() != 0)
      throw std::runtime_error("cannot open shared USRP for Crossbow RX2");
    auto dev = usrp_get_dev();
    if (!dev) throw std::runtime_error("shared USRP is not initialized; start GNSS first");
    const size_t rx_channels = dev->get_rx_num_channels();
    if (settings.channel < 0 || static_cast<size_t>(settings.channel) >= rx_channels)
      throw std::runtime_error("requested RX channel is not available");

    // B210 TX and RX synthesizers are independent. Chain A RX2 can run at
    // 2.437 GHz while Chain A TX/RX transmits around L1/B1.
    // 20.8 MS/s shares a valid B210 master clock with all supported GNSS TX
    // rates (2.6, 5.2 and 20.8 MS/s). Normalize to the decoder's 20 MS/s below.
    dev->set_rx_rate(kSharedRxRate, settings.channel);
    dev->set_rx_freq(uhd::tune_request_t(kCenterFrequency), settings.channel);
    dev->set_rx_bandwidth(20e6, settings.channel);
    dev->set_rx_gain(settings.gain_db, settings.channel);
    dev->set_rx_antenna(settings.antenna, settings.channel);
    uhd::stream_args_t stream_args("fc32", "sc16");
    stream_args.channels = {static_cast<size_t>(settings.channel)};
    stream = dev->get_rx_stream(stream_args);

    udp = socket(AF_INET, SOCK_DGRAM, 0);
    if (udp < 0) throw std::runtime_error("cannot create RID UDP socket");
    sockaddr_in destination{};
    destination.sin_family = AF_INET;
    destination.sin_port = htons(39001);
    inet_pton(AF_INET, "127.0.0.1", &destination.sin_addr);
    auto pcap = std::make_unique<PcapTsharkStream>(
        "/tmp/b210-rid-live.pcap",
        [udp, destination](const TsharkRecord &record) {
          publish_tshark_record(udp, destination, record);
        });

    const double actual_rate = dev->get_rx_rate(settings.channel);
    if (std::abs(actual_rate - kSharedRxRate) > 1000.0)
      throw std::runtime_error("B210 selected unsupported shared RX rate " +
                               std::to_string(actual_rate));
    const double actual_tx_rate = dev->get_tx_rate(0);
    const size_t chunk_samples = static_cast<size_t>(
        std::llround(settings.chunk_seconds * actual_rate));
    std::vector<Cf32> receive_buffer(stream->get_max_num_samps());
    std::vector<Cf32> payload;
    payload.reserve(chunk_samples + receive_buffer.size());
    uhd::rx_metadata_t metadata;
    uhd::stream_cmd_t start_command(uhd::stream_cmd_t::STREAM_MODE_START_CONTINUOUS);
    start_command.stream_now = true;
    stream->issue_stream_cmd(start_command);
    {
      char ready[192];
      std::snprintf(ready, sizeof(ready),
                    "Shared B210 TX0 %.1f / RX%d %.1f MS/s (RID -> 20.0 MS/s)",
                    actual_tx_rate / 1e6, settings.channel, actual_rate / 1e6);
      set_shared_status(ready);
    }

    std::deque<std::vector<Cf32>> jobs;
    std::mutex jobs_mutex;
    std::condition_variable jobs_ready;
    bool capture_complete = false;
    std::exception_ptr decoder_error;
    std::thread decoder([&]() {
      try {
        uint64_t base_sample = 0;
        std::set<std::string> recent;
        std::deque<std::string> recent_order;
        for (;;) {
          std::vector<Cf32> raw;
          {
            std::unique_lock<std::mutex> lock(jobs_mutex);
            jobs_ready.wait(lock, [&]() { return capture_complete || !jobs.empty(); });
            if (jobs.empty() && capture_complete) break;
            raw = std::move(jobs.front());
            jobs.pop_front();
          }
          const auto before = std::chrono::steady_clock::now();
          std::vector<Cf32> normalized = normalize_to_20_msps(raw, actual_rate);
          std::vector<RidPosition> decoded =
              decode_chunk(normalized, base_sample, settings.power_threshold);
          base_sample += normalized.size();
          std::vector<RidPosition> unique;
          for (RidPosition &position : decoded) {
            std::ostringstream key;
            key << position.uas_id << ':' << static_cast<unsigned>(position.counter)
                << ':' << std::fixed << std::setprecision(7) << position.latitude
                << ':' << position.longitude;
            if (!recent.insert(key.str()).second) continue;
            recent_order.push_back(key.str());
            if (recent_order.size() > 2000) {
              recent.erase(recent_order.front());
              recent_order.pop_front();
            }
            unique.push_back(std::move(position));
          }
          publish_positions(udp, destination, settings, unique);
          for (const RidPosition &position : unique) pcap->write(position);
          const double elapsed = std::chrono::duration<double>(
              std::chrono::steady_clock::now() - before).count();
          char status[256];
          std::snprintf(status, sizeof(status),
                        "CHUNK,tx=%.3fMSps,rx=%.1fMSps,decode=%.4f,rid=%zu,"
                        "rx_overflow=%llu,decoder_drop=%llu",
                        actual_tx_rate / 1e6, actual_rate / 1e6, elapsed,
                        unique.size(),
                        g_rx_overflows.load(std::memory_order_relaxed),
                        g_decoder_drops.load(std::memory_order_relaxed));
          set_shared_status(status);
          g_decoded_chunks.fetch_add(1, std::memory_order_relaxed);
        }
      } catch (...) {
        decoder_error = std::current_exception();
        g_shared_active.store(false);
      }
    });

    std::exception_ptr capture_error;
    try {
      while (g_shared_active.load()) {
        const size_t got = stream->recv(receive_buffer.data(), receive_buffer.size(), metadata, 0.2);
        if (metadata.error_code == uhd::rx_metadata_t::ERROR_CODE_TIMEOUT) continue;
        if (metadata.error_code == uhd::rx_metadata_t::ERROR_CODE_OVERFLOW) {
          g_rx_overflows.fetch_add(1, std::memory_order_relaxed);
          set_shared_status("WARN,UHD RX overflow");
          continue;
        }
        if (metadata.error_code != uhd::rx_metadata_t::ERROR_CODE_NONE)
          throw std::runtime_error("UHD RX: " + metadata.strerror());
        payload.insert(payload.end(), receive_buffer.begin(), receive_buffer.begin() + got);
        if (payload.size() < chunk_samples) continue;
        std::vector<Cf32> job;
        job.swap(payload);
        payload.reserve(chunk_samples + receive_buffer.size());
        {
          std::lock_guard<std::mutex> lock(jobs_mutex);
          if (jobs.size() >= 8) {
            jobs.pop_front();
            g_decoder_drops.fetch_add(1, std::memory_order_relaxed);
            set_shared_status("WARN,RID decoder queue overflow; dropped oldest chunk");
          }
          jobs.push_back(std::move(job));
        }
        jobs_ready.notify_one();
      }
    } catch (...) {
      capture_error = std::current_exception();
      g_shared_active.store(false);
    }
    uhd::stream_cmd_t stop_command(uhd::stream_cmd_t::STREAM_MODE_STOP_CONTINUOUS);
    stream->issue_stream_cmd(stop_command);
    stream.reset();
    {
      std::lock_guard<std::mutex> lock(jobs_mutex);
      capture_complete = true;
    }
    jobs_ready.notify_one();
    decoder.join();
    if (capture_error) std::rethrow_exception(capture_error);
    if (decoder_error) std::rethrow_exception(decoder_error);
    pcap.reset();
    close(udp);
    udp = -1;
    set_shared_status("Stopped");
  } catch (const std::exception &error) {
    if (stream) {
      try {
        uhd::stream_cmd_t stop_command(uhd::stream_cmd_t::STREAM_MODE_STOP_CONTINUOUS);
        stream->issue_stream_cmd(stop_command);
      } catch (...) {}
    }
    if (udp >= 0) close(udp);
    set_shared_status(std::string("ERROR,") + error.what());
    std::fprintf(stderr, "[usrp-wifi-rid] %s\n", error.what());
  }
  g_shared_active.store(false);
}

} // namespace

extern "C" int usrp_wifi_rid_start(int channel, const char *antenna,
                                    double gain_db, double chunk_seconds,
                                    double power_threshold, double observer_lat,
                                    double observer_lon) {
  if (g_shared_active.load()) return 0;
  SharedSettings settings;
  settings.channel = channel;
  settings.antenna = (antenna && antenna[0]) ? antenna : "RX2";
  settings.gain_db = std::max(0.0, std::min(100.0, gain_db));
  settings.chunk_seconds = std::max(0.02, std::min(2.0, chunk_seconds));
  settings.power_threshold = std::max(0.0001, power_threshold);
  settings.observer_lat = observer_lat;
  settings.observer_lon = observer_lon;
  g_rx_overflows.store(0, std::memory_order_relaxed);
  g_decoder_drops.store(0, std::memory_order_relaxed);
  g_decoded_chunks.store(0, std::memory_order_relaxed);
  if (g_shared_thread.joinable()) g_shared_thread.join();
  set_shared_status("Opening shared USRP for Crossbow RX2");
  g_shared_active.store(true);
  g_shared_thread = std::thread(receiver_main, settings);
  return 0;
}

extern "C" void usrp_wifi_rid_stop(void) {
  g_shared_active.store(false);
  if (g_shared_thread.joinable()) g_shared_thread.join();
}

extern "C" int usrp_wifi_rid_is_active(void) {
  return g_shared_active.load() ? 1 : 0;
}

extern "C" int usrp_wifi_rid_get_status(char *buffer, size_t buffer_size) {
  if (!buffer || buffer_size == 0) return -1;
  std::lock_guard<std::mutex> lock(g_status_mutex);
  std::snprintf(buffer, buffer_size, "%s", g_status.c_str());
  return 0;
}

extern "C" void usrp_wifi_rid_get_counters(
    unsigned long long *rx_overflows, unsigned long long *decoder_drops,
    unsigned long long *decoded_chunks) {
  if (rx_overflows)
    *rx_overflows = g_rx_overflows.load(std::memory_order_relaxed);
  if (decoder_drops)
    *decoder_drops = g_decoder_drops.load(std::memory_order_relaxed);
  if (decoded_chunks)
    *decoded_chunks = g_decoded_chunks.load(std::memory_order_relaxed);
}
