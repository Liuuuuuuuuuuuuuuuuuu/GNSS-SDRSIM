#ifndef PATH_MODEL_UTILS_H
#define PATH_MODEL_UTILS_H

#include <vector>

#include "gui/geo/geo_io.h"

// Selects a safe per-segment distance budget from host CPU/RAM resources and
// the requested path speed. This is pure policy and does not depend on Qt UI.
double path_dynamic_segment_cap_m(double vmax_mps);

// Returns the approximate geodesic length of a lon/lat polyline.
double path_polyline_length_m(const std::vector<LonLat> &polyline);

// Splits a polyline into contiguous chunks no longer than cap_m. Boundary
// points are shared so that generated trajectory segments remain continuous.
bool path_split_polyline_by_cap(
    const std::vector<LonLat> &polyline,
    double cap_m,
    std::vector<std::vector<LonLat>> *chunks);

#endif
