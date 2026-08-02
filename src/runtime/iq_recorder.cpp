#include "iq_recorder.h"

#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <mutex>
#include <sstream>
#include <string>
#include <vector>

#include <unistd.h>

namespace {

struct RecorderState {
    std::mutex mutex;
    std::ofstream iq;
    std::vector<char> file_buffer;
    std::vector<int8_t> sc8_buffer;
    std::filesystem::path iq_path;
    std::filesystem::path metadata_path;
    std::string started_utc;
    std::string stopped_utc;
    std::string rinex_bds;
    std::string rinex_gps;
    uint64_t samples = 0;
    double sample_rate_hz = 0.0;
    double center_frequency_hz = 0.0;
    double latitude_deg = 0.0;
    double longitude_deg = 0.0;
    double height_m = 0.0;
    unsigned seed = 0;
    uint8_t signal_mode = SIG_MODE_BDS;
    bool sc8 = false;
    bool failed = false;
};

RecorderState g_recorder;

std::string utc_now()
{
    const auto now = std::chrono::system_clock::now();
    const std::time_t value = std::chrono::system_clock::to_time_t(now);
    std::tm utc{};
    gmtime_r(&value, &utc);
    std::ostringstream out;
    out << std::put_time(&utc, "%Y-%m-%dT%H:%M:%SZ");
    return out.str();
}

std::string filename_timestamp()
{
    const auto now = std::chrono::system_clock::now();
    const auto millis = std::chrono::duration_cast<std::chrono::milliseconds>(
        now.time_since_epoch()) % 1000;
    const std::time_t value = std::chrono::system_clock::to_time_t(now);
    std::tm utc{};
    gmtime_r(&value, &utc);
    std::ostringstream out;
    out << std::put_time(&utc, "%Y%m%dT%H%M%S")
        << std::setfill('0') << std::setw(3) << millis.count() << 'Z';
    return out.str();
}

const char *mode_name(uint8_t mode)
{
    switch (mode) {
        case SIG_MODE_GPS: return "gps_l1ca";
        case SIG_MODE_MIXED: return "bds_b1i_gps_l1ca";
        default: return "bds_b1i";
    }
}

std::string json_escape(const std::string &value)
{
    std::ostringstream out;
    for (const unsigned char ch : value) {
        switch (ch) {
            case '"': out << "\\\""; break;
            case '\\': out << "\\\\"; break;
            case '\b': out << "\\b"; break;
            case '\f': out << "\\f"; break;
            case '\n': out << "\\n"; break;
            case '\r': out << "\\r"; break;
            case '\t': out << "\\t"; break;
            default:
                if (ch < 0x20) {
                    out << "\\u" << std::hex << std::setw(4)
                        << std::setfill('0') << static_cast<int>(ch)
                        << std::dec << std::setfill(' ');
                } else {
                    out << static_cast<char>(ch);
                }
        }
    }
    return out.str();
}

void write_metadata_locked(const char *status)
{
    if (g_recorder.metadata_path.empty()) return;

    std::ofstream meta(g_recorder.metadata_path, std::ios::out | std::ios::trunc);
    if (!meta) {
        std::cerr << "[IQ record][warn] 無法寫入 metadata: "
                  << g_recorder.metadata_path << std::endl;
        return;
    }

    const uint64_t bytes_per_sample = g_recorder.sc8 ? 2U : 4U;
    const double duration = g_recorder.sample_rate_hz > 0.0
        ? static_cast<double>(g_recorder.samples) / g_recorder.sample_rate_hz
        : 0.0;

    meta << std::setprecision(15)
         << "{\n"
         << "  \"status\": \"" << status << "\",\n"
         << "  \"iq_file\": \"" << json_escape(g_recorder.iq_path.filename().string()) << "\",\n"
         << "  \"format\": \"" << (g_recorder.sc8 ? "sc8" : "sc16_le") << "\",\n"
         << "  \"layout\": \"interleaved_iq\",\n"
         << "  \"sample_rate_hz\": " << g_recorder.sample_rate_hz << ",\n"
         << "  \"center_frequency_hz\": " << g_recorder.center_frequency_hz << ",\n"
         << "  \"signal_mode\": \"" << mode_name(g_recorder.signal_mode) << "\",\n"
         << "  \"complex_samples\": " << g_recorder.samples << ",\n"
         << "  \"bytes\": " << (g_recorder.samples * bytes_per_sample) << ",\n"
         << "  \"duration_seconds\": " << duration << ",\n"
         << "  \"started_utc\": \"" << g_recorder.started_utc << "\",\n"
         << "  \"stopped_utc\": \"" << g_recorder.stopped_utc << "\",\n"
         << "  \"latitude_deg\": " << g_recorder.latitude_deg << ",\n"
         << "  \"longitude_deg\": " << g_recorder.longitude_deg << ",\n"
         << "  \"height_m\": " << g_recorder.height_m << ",\n"
         << "  \"seed\": " << g_recorder.seed << ",\n"
         << "  \"rinex_bds\": \"" << json_escape(g_recorder.rinex_bds) << "\",\n"
         << "  \"rinex_gps\": \"" << json_escape(g_recorder.rinex_gps) << "\"\n"
         << "}\n";
}

int8_t sc16_to_sc8(int16_t sample)
{
    int value = static_cast<int>(sample);
    value = (value >= 0) ? ((value + 128) / 256) : ((value - 128) / 256);
    if (value > 127) value = 127;
    if (value < -128) value = -128;
    return static_cast<int8_t>(value);
}

} // namespace

extern "C" {

int iq_recorder_start(const sim_config_t *cfg, double center_frequency_hz)
{
    if (!cfg || !cfg->record_iq) return 1;

    std::lock_guard<std::mutex> lock(g_recorder.mutex);
    if (g_recorder.iq.is_open()) {
        std::cerr << "[IQ record][warn] 上一個錄製工作尚未關閉" << std::endl;
        return -1;
    }

    const char *configured_dir = std::getenv("GNSS_IQ_RECORD_DIR");
    const std::filesystem::path output_dir =
        (configured_dir && configured_dir[0] != '\0')
            ? std::filesystem::path(configured_dir)
            : std::filesystem::path("iq_recordings");

    std::error_code ec;
    std::filesystem::create_directories(output_dir, ec);
    if (ec) {
        std::cerr << "[IQ record][error] 無法建立目錄 " << output_dir
                  << ": " << ec.message() << std::endl;
        return -1;
    }

    const std::string stem = filename_timestamp() + "_" + mode_name(cfg->signal_mode)
        + "_" + (cfg->byte_output ? "sc8" : "sc16")
        + "_p" + std::to_string(static_cast<long long>(getpid()));

    g_recorder.iq_path = output_dir / (stem + ".bin");
    g_recorder.metadata_path = output_dir / (stem + ".json");
    g_recorder.file_buffer.resize(1024U * 1024U);
    g_recorder.iq.rdbuf()->pubsetbuf(g_recorder.file_buffer.data(),
                                     static_cast<std::streamsize>(
                                         g_recorder.file_buffer.size()));
    g_recorder.iq.open(g_recorder.iq_path,
                       std::ios::out | std::ios::binary | std::ios::trunc);
    if (!g_recorder.iq) {
        std::cerr << "[IQ record][error] 無法開啟 " << g_recorder.iq_path
                  << ": " << std::strerror(errno) << std::endl;
        g_recorder.iq_path.clear();
        g_recorder.metadata_path.clear();
        return -1;
    }

    g_recorder.started_utc = utc_now();
    g_recorder.stopped_utc.clear();
    g_recorder.rinex_bds = cfg->rinex_file_bds;
    g_recorder.rinex_gps = cfg->rinex_file_gps;
    g_recorder.samples = 0;
    g_recorder.sample_rate_hz = cfg->fs;
    g_recorder.center_frequency_hz = center_frequency_hz;
    g_recorder.latitude_deg = cfg->llh[0];
    g_recorder.longitude_deg = cfg->llh[1];
    g_recorder.height_m = cfg->llh[2];
    g_recorder.seed = cfg->seed;
    g_recorder.signal_mode = cfg->signal_mode;
    g_recorder.sc8 = cfg->byte_output;
    g_recorder.failed = false;
    write_metadata_locked("recording");

    std::cout << "[IQ record] 開始: " << g_recorder.iq_path
              << " (" << (g_recorder.sc8 ? "sc8" : "sc16_le") << ")"
              << std::endl;
    return 0;
}

size_t iq_recorder_write(const int16_t *iq_data, size_t num_samples)
{
    if (!iq_data || num_samples == 0) return 0;

    std::lock_guard<std::mutex> lock(g_recorder.mutex);
    if (!g_recorder.iq.is_open() || g_recorder.failed) return 0;

    if (g_recorder.sc8) {
        g_recorder.sc8_buffer.resize(num_samples * 2);
        for (size_t i = 0; i < g_recorder.sc8_buffer.size(); ++i) {
            g_recorder.sc8_buffer[i] = sc16_to_sc8(iq_data[i]);
        }
        g_recorder.iq.write(
            reinterpret_cast<const char *>(g_recorder.sc8_buffer.data()),
            static_cast<std::streamsize>(g_recorder.sc8_buffer.size()));
    } else {
        g_recorder.iq.write(reinterpret_cast<const char *>(iq_data),
                            static_cast<std::streamsize>(
                                num_samples * 2 * sizeof(int16_t)));
    }

    if (!g_recorder.iq) {
        g_recorder.failed = true;
        std::cerr << "[IQ record][error] 寫入失敗，停止本次備份: "
                  << g_recorder.iq_path << std::endl;
        return 0;
    }

    g_recorder.samples += num_samples;
    return num_samples;
}

void iq_recorder_stop(void)
{
    std::lock_guard<std::mutex> lock(g_recorder.mutex);
    if (!g_recorder.iq.is_open()) return;

    g_recorder.iq.flush();
    g_recorder.iq.close();
    g_recorder.stopped_utc = utc_now();
    write_metadata_locked(g_recorder.failed ? "write_error" : "complete");

    std::cout << "[IQ record] 完成: " << g_recorder.iq_path
              << "，complex samples=" << g_recorder.samples << std::endl;
}

int iq_recorder_is_active(void)
{
    std::lock_guard<std::mutex> lock(g_recorder.mutex);
    return g_recorder.iq.is_open() ? 1 : 0;
}

} // extern "C"
