#ifndef POWER_SECTOR_OPTIMIZER_H
#define POWER_SECTOR_OPTIMIZER_H

#include <QString>

#include <vector>

struct PowerSectorSample {
  QString uav_id;
  double bearing_deg = 0.0;
  double distance_m = 0.0;
  double radial_velocity_mps = 0.0;
};

struct PowerSectorDecision {
  double target_bearing_deg = 0.0;
  std::vector<QString> uav_ids;
  int eligible_count = 0;
  double mean_distance_m = 0.0;
  double mean_radial_velocity_mps = 0.0;
  double predicted_mean_distance_m = 0.0;
  int tied_candidate_count = 0;
};

class PowerSectorOptimizer {
public:
  PowerSectorOptimizer(double sector_width_deg = 60.0,
                       double turn_rate_deg_s = 90.0,
                       double lookahead_s = 3.0);

  PowerSectorDecision choose(const std::vector<PowerSectorSample> &samples,
                             double circle_radius_m);
  double advance(double elapsed_s);
  void reset();

  double current_bearing_deg() const { return current_bearing_deg_; }
  double sector_width_deg() const { return sector_width_deg_; }

private:
  double sector_width_deg_ = 60.0;
  double turn_rate_deg_s_ = 90.0;
  double lookahead_s_ = 3.0;
  double current_bearing_deg_ = 0.0;
  double target_bearing_deg_ = 0.0;
};

#endif
