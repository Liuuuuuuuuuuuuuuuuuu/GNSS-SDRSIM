#ifndef MAP_VIEWPORT_UTILS_H
#define MAP_VIEWPORT_UTILS_H

#include <vector>

#include "gui/geo/geo_io.h"

struct MapViewportFit {
  int zoom = 0;
  double center_x = 0.0;
  double center_y = 0.0;
};

// Wraps a Web Mercator center into the valid world coordinate range.
bool map_viewport_normalize_center(int zoom, double *center_x,
                                   double *center_y);

// Selects the highest zoom at which all points fit inside the requested
// viewport. Longitudes are unwrapped around the first point so routes crossing
// the antimeridian do not appear to span the entire world.
bool map_viewport_fit_points(const std::vector<LonLat> &points,
                             int panel_width, int panel_height,
                             int min_zoom, int max_zoom,
                             double width_fill_ratio,
                             double height_fill_ratio,
                             MapViewportFit *fit);

#endif
