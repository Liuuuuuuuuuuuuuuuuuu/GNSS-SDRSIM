#include "iq_recorder.h"

#include <cassert>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>

#include <unistd.h>

namespace fs = std::filesystem;

static std::vector<fs::path> files_with_extension(const fs::path &dir,
                                                  const char *extension)
{
    std::vector<fs::path> result;
    for (const auto &entry : fs::directory_iterator(dir)) {
        if (entry.is_regular_file() && entry.path().extension() == extension) {
            result.push_back(entry.path());
        }
    }
    return result;
}

static std::vector<char> read_bytes(const fs::path &path)
{
    std::ifstream input(path, std::ios::binary);
    return std::vector<char>(std::istreambuf_iterator<char>(input),
                             std::istreambuf_iterator<char>());
}

int main()
{
    char temp_template[] = "/tmp/gnss-iq-recorder-test.XXXXXX";
    char *temp_dir = mkdtemp(temp_template);
    assert(temp_dir != nullptr);
    assert(setenv("GNSS_IQ_RECORD_DIR", temp_dir, 1) == 0);

    sim_config_t cfg{};
    cfg.record_iq = true;
    cfg.byte_output = true;
    cfg.fs = 4.0;
    cfg.signal_mode = SIG_MODE_GPS;
    cfg.llh[0] = 22.75;
    cfg.llh[1] = 120.33;
    cfg.seed = 7;

    const int16_t source[] = {
        -32768, -129, -128, -1, 0, 127, 128, 32767
    };
    assert(iq_recorder_start(&cfg, 1575420000.0) == 0);
    assert(iq_recorder_is_active() == 1);
    assert(iq_recorder_write(source, 4) == 4);
    iq_recorder_stop();
    assert(iq_recorder_is_active() == 0);

    auto bins = files_with_extension(temp_dir, ".bin");
    auto jsons = files_with_extension(temp_dir, ".json");
    assert(bins.size() == 1);
    assert(jsons.size() == 1);

    const std::vector<int8_t> expected_sc8 = {-128, -1, -1, 0, 0, 0, 1, 127};
    const auto sc8_bytes = read_bytes(bins.front());
    assert(sc8_bytes.size() == expected_sc8.size());
    for (size_t i = 0; i < expected_sc8.size(); ++i) {
        assert(static_cast<int8_t>(sc8_bytes[i]) == expected_sc8[i]);
    }

    const auto metadata = read_bytes(jsons.front());
    const std::string metadata_text(metadata.begin(), metadata.end());
    assert(metadata_text.find("\"status\": \"complete\"") != std::string::npos);
    assert(metadata_text.find("\"format\": \"sc8\"") != std::string::npos);
    assert(metadata_text.find("\"complex_samples\": 4") != std::string::npos);

    cfg.byte_output = false;
    assert(iq_recorder_start(&cfg, 1575420000.0) == 0);
    assert(iq_recorder_write(source, 4) == 4);
    iq_recorder_stop();

    bins = files_with_extension(temp_dir, ".bin");
    assert(bins.size() == 2);
    bool found_sc16 = false;
    for (const auto &bin : bins) {
        if (bin.filename().string().find("_sc16_") == std::string::npos) continue;
        const auto bytes = read_bytes(bin);
        assert(bytes.size() == sizeof(source));
        found_sc16 = true;
    }
    assert(found_sc16);

    fs::remove_all(temp_dir);
    std::cout << "iq_recorder_test: PASS\n";
    return 0;
}
