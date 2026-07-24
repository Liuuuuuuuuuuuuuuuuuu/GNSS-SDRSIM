#include "gui/path/path_model_utils.h"
#include "gui/map/osm/map_viewport_utils.h"
#include "gui/geo/osm_projection.h"
#include "gui/map/route/map_route_utils.h"

#include <cmath>
#include <cstdio>
#include <vector>

namespace {

bool nearly_same(const LonLat &a, const LonLat &b) {
  return distance_m_approx(a.lat, a.lon, b.lat, b.lon) < 0.1;
}

int fail(const char *message) {
  std::fprintf(stderr, "[path-model-test][fail] %s\n", message);
  return 1;
}

}  // namespace

int main() {
  const std::vector<LonLat> route = {
      {121.0000, 25.0000},
      {121.0100, 25.0000},
      {121.0200, 25.0050},
      {121.0300, 25.0100},
  };

  const double total_m = path_polyline_length_m(route);
  if (total_m < 2500.0 || total_m > 4000.0) {
    return fail("unexpected source polyline length");
  }

  std::vector<std::vector<LonLat>> chunks;
  constexpr double cap_m = 700.0;
  if (!path_split_polyline_by_cap(route, cap_m, &chunks)) {
    return fail("polyline split failed");
  }
  if (chunks.size() < 4) return fail("polyline was not split");
  if (!nearly_same(chunks.front().front(), route.front()) ||
      !nearly_same(chunks.back().back(), route.back())) {
    return fail("split changed route endpoints");
  }

  double chunk_sum_m = 0.0;
  for (size_t i = 0; i < chunks.size(); ++i) {
    const double length_m = path_polyline_length_m(chunks[i]);
    if (length_m > cap_m + 0.5) return fail("chunk exceeds distance cap");
    chunk_sum_m += length_m;
    if (i > 0 && !nearly_same(chunks[i - 1].back(), chunks[i].front())) {
      return fail("chunk boundary is discontinuous");
    }
  }
  if (std::fabs(chunk_sum_m - total_m) > 1.0) {
    return fail("split did not preserve total length");
  }

  const double low_speed_cap = path_dynamic_segment_cap_m(1.0);
  const double high_speed_cap = path_dynamic_segment_cap_m(500.0);
  if (low_speed_cap < 15000.0 || high_speed_cap > 220000.0 ||
      high_speed_cap < low_speed_cap) {
    return fail("dynamic cap policy is outside documented bounds");
  }

  MapViewportFit local_fit;
  if (!map_viewport_fit_points(route, 1000, 700, 4, 19, 0.9, 0.86,
                               &local_fit) ||
      local_fit.zoom < 10 || local_fit.zoom > 19) {
    return fail("local route viewport fit failed");
  }

  const std::vector<LonLat> antimeridian_route = {
      {179.8, 10.0}, {-179.8, 10.1}};
  MapViewportFit antimeridian_fit;
  if (!map_viewport_fit_points(antimeridian_route, 1000, 700, 1, 19,
                               0.9, 0.86, &antimeridian_fit) ||
      antimeridian_fit.zoom < 8) {
    return fail("antimeridian route was treated as a world-spanning route");
  }

  double center_x = -10.0;
  double center_y = osm_world_size_for_zoom(4) + 20.0;
  if (!map_viewport_normalize_center(4, &center_x, &center_y) ||
      center_x < 0.0 || center_y < 0.0 ||
      center_x >= osm_world_size_for_zoom(4) ||
      center_y >= osm_world_size_for_zoom(4)) {
    return fail("viewport center normalization failed");
  }

  const QByteArray osrm_body =
      R"({"routes":[{"geometry":{"coordinates":[[121.0,25.0],[121.01,25.01],[121.02,25.02]]}}]})";
  std::vector<LonLat> parsed_route;
  if (!map_route_parse_osrm_geojson(osrm_body, &parsed_route) ||
      parsed_route.size() != 3 ||
      !nearly_same(parsed_route.front(), {121.0, 25.0}) ||
      !nearly_same(parsed_route.back(), {121.02, 25.02})) {
    return fail("OSRM route parsing failed");
  }
  if (map_route_parse_osrm_geojson(QByteArray("{bad json"), &parsed_route)) {
    return fail("invalid OSRM response was accepted");
  }
  if (map_route_cache_key(25.0, 181.0, 25.1, -179.0) !=
      map_route_cache_key(25.0, -179.0, 25.1, -179.0)) {
    return fail("route cache key did not normalize longitude");
  }
  const double dateline_distance =
      distance_m_approx(10.0, 179.9, 10.0, -179.9);
  if (dateline_distance < 15000.0 || dateline_distance > 30000.0) {
    return fail("distance did not use shortest antimeridian delta");
  }
  const double east_bearing = bearing_deg(0.0, 0.0, 0.0, 1.0);
  if (std::fabs(east_bearing - 90.0) > 0.01) {
    return fail("geodesic bearing calculation failed");
  }

  std::puts("[path-model-test] PASS");
  return 0;
}
