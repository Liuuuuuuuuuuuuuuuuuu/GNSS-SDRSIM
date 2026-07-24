#include "gui/path/path_model_utils.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <thread>

extern "C" {
#include "path.h"
}

namespace {

double clamp_value(double value, double lo, double hi) {
  return std::max(lo, std::min(value, hi));
}

double detect_mem_total_gb() {
  FILE *fp = std::fopen("/proc/meminfo", "r");
  if (!fp) return 8.0;

  char key[64] = {0};
  long kb = 0;
  char unit[16] = {0};
  double gb = 8.0;
  while (std::fscanf(fp, "%63s %ld %15s", key, &kb, unit) == 3) {
    if (std::strcmp(key, "MemTotal:") == 0) {
      gb = static_cast<double>(kb) / (1024.0 * 1024.0);
      break;
    }
  }
  std::fclose(fp);
  return gb;
}

struct DynamicSegmentCapProfile {
  double sample_budget;
  double hard_cap_m;
};

const DynamicSegmentCapProfile &dynamic_cap_profile() {
  static DynamicSegmentCapProfile profile{220000.0, 40000.0};
  static std::once_flag once;
  std::call_once(once, [] {
    const unsigned cores_raw = std::thread::hardware_concurrency();
    const unsigned cores = cores_raw == 0 ? 4 : cores_raw;
    const double mem_gb = detect_mem_total_gb();

    int tier = 0;
    if (cores >= 16 && mem_gb >= 32.0) {
      tier = 3;
    } else if (cores >= 12 && mem_gb >= 16.0) {
      tier = 2;
    } else if (cores >= 8 && mem_gb >= 8.0) {
      tier = 1;
    }

    static const double sample_budget[4] = {
        220000.0, 380000.0, 650000.0, 1000000.0};
    static const double hard_cap_m[4] = {
        40000.0, 70000.0, 120000.0, 180000.0};
    profile = {sample_budget[tier], hard_cap_m[tier]};
  });
  return profile;
}

LonLat interpolate_lonlat(const LonLat &a, const LonLat &b, double t) {
  const double ratio = clamp_value(t, 0.0, 1.0);
  const double dlon = wrap_lon_delta_deg(b.lon - a.lon);
  return {wrap_lon_deg(a.lon + dlon * ratio),
          a.lat + (b.lat - a.lat) * ratio};
}

}  // namespace

double path_dynamic_segment_cap_m(double vmax_mps) {
  const DynamicSegmentCapProfile &profile = dynamic_cap_profile();
  const double effective_speed = clamp_value(vmax_mps, 5.0, 80.0);
  const double by_samples =
      (profile.sample_budget / PATH_UPDATE_HZ) * effective_speed;
  return clamp_value(std::min(by_samples, profile.hard_cap_m),
                     15000.0, 220000.0);
}

double path_polyline_length_m(const std::vector<LonLat> &polyline) {
  double total_m = 0.0;
  for (size_t i = 1; i < polyline.size(); ++i) {
    total_m += distance_m_approx(polyline[i - 1].lat, polyline[i - 1].lon,
                                 polyline[i].lat, polyline[i].lon);
  }
  return total_m;
}

bool path_split_polyline_by_cap(
    const std::vector<LonLat> &polyline,
    double cap_m,
    std::vector<std::vector<LonLat>> *chunks) {
  if (!chunks) return false;
  chunks->clear();
  if (polyline.size() < 2 || cap_m <= 1.0) return false;

  std::vector<LonLat> current{polyline.front()};
  current.reserve(polyline.size());
  double current_len_m = 0.0;

  for (size_t i = 1; i < polyline.size(); ++i) {
    LonLat segment_start = polyline[i - 1];
    const LonLat segment_end = polyline[i];

    while (true) {
      const double edge_len_m =
          distance_m_approx(segment_start.lat, segment_start.lon,
                            segment_end.lat, segment_end.lon);
      if (edge_len_m <= 0.01) {
        if (distance_m_approx(current.back().lat, current.back().lon,
                              segment_end.lat, segment_end.lon) > 0.01) {
          current.push_back(segment_end);
        }
        break;
      }

      double remaining_m = cap_m - current_len_m;
      if (remaining_m < 0.5) {
        if (current.size() < 2) return false;
        chunks->push_back(current);
        current.assign(1, segment_start);
        current_len_m = 0.0;
        remaining_m = cap_m;
      }

      if (edge_len_m <= remaining_m + 1e-6) {
        current.push_back(segment_end);
        current_len_m += edge_len_m;
        break;
      }

      const LonLat cut =
          interpolate_lonlat(segment_start, segment_end,
                             remaining_m / edge_len_m);
      current.push_back(cut);
      chunks->push_back(current);
      current.assign(1, cut);
      current_len_m = 0.0;
      segment_start = cut;
    }
  }

  if (current.size() >= 2) chunks->push_back(current);
  return !chunks->empty();
}
