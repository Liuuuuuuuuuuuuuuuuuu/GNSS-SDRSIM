#include "gui/map/osm/map_viewport_utils.h"

#include <algorithm>
#include <cmath>

#include "gui/geo/osm_projection.h"

bool map_viewport_normalize_center(int zoom, double *center_x,
                                   double *center_y) {
  if (!center_x || !center_y || zoom < 0) return false;

  const double world_size = osm_world_size_for_zoom(zoom);
  if (!std::isfinite(world_size) || world_size <= 0.0 ||
      !std::isfinite(*center_x) || !std::isfinite(*center_y)) {
    return false;
  }

  *center_x = std::fmod(*center_x, world_size);
  *center_y = std::fmod(*center_y, world_size);
  if (*center_x < 0.0) *center_x += world_size;
  if (*center_y < 0.0) *center_y += world_size;
  return true;
}

bool map_viewport_fit_points(const std::vector<LonLat> &points,
                             int panel_width, int panel_height,
                             int min_zoom, int max_zoom,
                             double width_fill_ratio,
                             double height_fill_ratio,
                             MapViewportFit *fit) {
  if (!fit || points.empty() || panel_width < 1 || panel_height < 1 ||
      min_zoom < 0 || max_zoom < min_zoom || width_fill_ratio <= 0.0 ||
      height_fill_ratio <= 0.0) {
    return false;
  }

  const double available_width =
      std::max(1.0, panel_width * width_fill_ratio);
  const double available_height =
      std::max(1.0, panel_height * height_fill_ratio);

  auto bounds_at_zoom = [&](int zoom, MapViewportFit *candidate,
                            double *span_width, double *span_height) {
    const double world_size = osm_world_size_for_zoom(zoom);
    if (!std::isfinite(world_size) || world_size <= 0.0) return false;

    const double reference_x =
        osm_lon_to_world_x(wrap_lon_deg(points.front().lon), zoom);
    double min_x = reference_x;
    double max_x = reference_x;
    double min_y = osm_lat_to_world_y(
        std::clamp(points.front().lat, -85.0, 85.0), zoom);
    double max_y = min_y;

    for (const LonLat &point : points) {
      const double world_x =
          osm_lon_to_world_x(wrap_lon_deg(point.lon), zoom);
      double delta_x = world_x - reference_x;
      if (delta_x > world_size * 0.5) {
        delta_x -= world_size;
      } else if (delta_x < -world_size * 0.5) {
        delta_x += world_size;
      }

      const double unwrapped_x = reference_x + delta_x;
      const double world_y = osm_lat_to_world_y(
          std::clamp(point.lat, -85.0, 85.0), zoom);
      min_x = std::min(min_x, unwrapped_x);
      max_x = std::max(max_x, unwrapped_x);
      min_y = std::min(min_y, world_y);
      max_y = std::max(max_y, world_y);
    }

    candidate->zoom = zoom;
    candidate->center_x = (min_x + max_x) * 0.5;
    candidate->center_y = (min_y + max_y) * 0.5;
    *span_width = std::max(1.0, max_x - min_x);
    *span_height = std::max(1.0, max_y - min_y);
    return map_viewport_normalize_center(
        zoom, &candidate->center_x, &candidate->center_y);
  };

  MapViewportFit selected;
  double span_width = 0.0;
  double span_height = 0.0;
  if (!bounds_at_zoom(min_zoom, &selected, &span_width, &span_height)) {
    return false;
  }

  for (int zoom = max_zoom; zoom >= min_zoom; --zoom) {
    MapViewportFit candidate;
    if (!bounds_at_zoom(zoom, &candidate, &span_width, &span_height)) {
      continue;
    }
    if (span_width <= available_width && span_height <= available_height) {
      selected = candidate;
      break;
    }
  }

  *fit = selected;
  return true;
}
