#include "power_sector_optimizer.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <tuple>

namespace {

double normalize_bearing(double bearing_deg) {
  double result = std::fmod(bearing_deg, 360.0);
  return result < 0.0 ? result + 360.0 : result;
}

double signed_delta(double from_deg, double to_deg) {
  double result = normalize_bearing(to_deg - from_deg + 180.0) - 180.0;
  return result;
}

bool in_sector(double bearing_deg, double center_deg, double width_deg) {
  return std::abs(signed_delta(center_deg, bearing_deg)) <= width_deg * 0.5 + 1e-7;
}

QString group_key(std::vector<QString> ids) {
  std::sort(ids.begin(), ids.end());
  QString key;
  for (const auto &id : ids) {
    if (!key.isEmpty()) key.append(QChar(0x1f));
    key.append(id);
  }
  return key;
}

} // namespace

PowerSectorOptimizer::PowerSectorOptimizer(double sector_width_deg,
                                           double turn_rate_deg_s,
                                           double lookahead_s)
    : sector_width_deg_(sector_width_deg),
      turn_rate_deg_s_(turn_rate_deg_s),
      lookahead_s_(lookahead_s) {}

void PowerSectorOptimizer::reset() {
  target_bearing_deg_ = current_bearing_deg_;
}

PowerSectorDecision PowerSectorOptimizer::choose(
    const std::vector<PowerSectorSample> &samples, double circle_radius_m) {
  std::vector<PowerSectorSample> eligible;
  for (const auto &sample : samples) {
    if (std::isfinite(sample.bearing_deg) && std::isfinite(sample.distance_m) &&
        sample.distance_m >= 0.0 && sample.distance_m <= circle_radius_m) {
      eligible.push_back(sample);
    }
  }

  PowerSectorDecision empty;
  empty.target_bearing_deg = current_bearing_deg_;
  empty.eligible_count = static_cast<int>(eligible.size());
  if (eligible.empty()) {
    target_bearing_deg_ = current_bearing_deg_;
    return empty;
  }

  const double half_width = sector_width_deg_ * 0.5;
  std::vector<double> headings{current_bearing_deg_};
  for (const auto &sample : eligible) {
    if (sample.distance_m <= 1e-9) continue;
    headings.push_back(normalize_bearing(sample.bearing_deg));
    headings.push_back(normalize_bearing(sample.bearing_deg - half_width));
    headings.push_back(normalize_bearing(sample.bearing_deg + half_width));
  }

  struct Group {
    double heading = 0.0;
    std::vector<QString> ids;
  };
  std::map<QString, Group> groups;
  for (double heading : headings) {
    std::vector<QString> ids;
    for (const auto &sample : eligible) {
      if (sample.distance_m <= 1e-9 ||
          in_sector(sample.bearing_deg, heading, sector_width_deg_)) {
        ids.push_back(sample.uav_id);
      }
    }
    if (ids.empty()) continue;
    std::sort(ids.begin(), ids.end());
    const QString key = group_key(ids);
    const auto found = groups.find(key);
    if (found == groups.end() ||
        std::abs(signed_delta(current_bearing_deg_, heading)) <
            std::abs(signed_delta(current_bearing_deg_, found->second.heading))) {
      groups[key] = {heading, ids};
    }
  }

  struct Scored {
    std::tuple<int, double, double, double, double> score;
    PowerSectorDecision decision;
  };
  std::vector<Scored> scored;
  for (const auto &item : groups) {
    const Group &group = item.second;
    std::vector<const PowerSectorSample *> members;
    for (const auto &sample : eligible) {
      if (std::find(group.ids.begin(), group.ids.end(), sample.uav_id) != group.ids.end())
        members.push_back(&sample);
    }
    if (members.empty()) continue;

    double heading = group.heading;
    std::vector<double> offsets;
    for (const auto *sample : members) {
      if (sample->distance_m > 1e-9)
        offsets.push_back(signed_delta(group.heading, sample->bearing_deg));
    }
    if (!offsets.empty()) {
      const auto bounds = std::minmax_element(offsets.begin(), offsets.end());
      heading = normalize_bearing(group.heading + (*bounds.first + *bounds.second) * 0.5);
    }

    double distance_sum = 0.0;
    double velocity_sum = 0.0;
    for (const auto *sample : members) {
      distance_sum += sample->distance_m;
      velocity_sum += sample->radial_velocity_mps;
    }
    const double count = static_cast<double>(members.size());
    const double mean_distance = distance_sum / count;
    const double mean_velocity = velocity_sum / count;
    const double predicted = std::max(0.0, mean_distance + mean_velocity * lookahead_s_);
    const double rotation = std::abs(signed_delta(current_bearing_deg_, heading));

    PowerSectorDecision decision;
    decision.target_bearing_deg = heading;
    decision.uav_ids = group.ids;
    decision.eligible_count = static_cast<int>(eligible.size());
    decision.mean_distance_m = mean_distance;
    decision.mean_radial_velocity_mps = mean_velocity;
    decision.predicted_mean_distance_m = predicted;
    scored.push_back({std::make_tuple(-static_cast<int>(members.size()), predicted,
                                      mean_distance, rotation, heading),
                      decision});
  }

  if (scored.empty()) return empty;
  std::sort(scored.begin(), scored.end(), [](const Scored &a, const Scored &b) {
    return a.score < b.score;
  });
  PowerSectorDecision winner = scored.front().decision;
  const size_t best_count = winner.uav_ids.size();
  winner.tied_candidate_count = static_cast<int>(std::count_if(
      scored.begin(), scored.end(), [best_count](const Scored &candidate) {
        return candidate.decision.uav_ids.size() == best_count;
      }));
  target_bearing_deg_ = winner.target_bearing_deg;
  return winner;
}

double PowerSectorOptimizer::advance(double elapsed_s) {
  if (elapsed_s <= 0.0) return current_bearing_deg_;
  const double delta = signed_delta(current_bearing_deg_, target_bearing_deg_);
  const double max_step = turn_rate_deg_s_ * elapsed_s;
  const double step = std::max(-max_step, std::min(max_step, delta));
  current_bearing_deg_ = normalize_bearing(current_bearing_deg_ + step);
  return current_bearing_deg_;
}
