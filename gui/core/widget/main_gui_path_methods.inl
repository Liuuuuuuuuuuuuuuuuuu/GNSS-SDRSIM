#ifndef MAPWIDGET_PATH_METHODS_INL_CONTEXT
// This .inl requires MapWidget declarations from main_gui.cpp include context.
// Parsed standalone by editor diagnostics, it can emit false errors.
#else

bool MapWidget::panel_point_to_llh(const QPoint &pos, double *lat_deg,
                                   double *lon_deg) const {
  if (!osm_panel_rect_.contains(pos))
    return false;

  double left = osm_center_px_x_ - (double)osm_panel_rect_.width() * 0.5;
  double top = osm_center_px_y_ - (double)osm_panel_rect_.height() * 0.5;
  double local_x = (double)(pos.x() - osm_panel_rect_.x());
  double local_y = (double)(pos.y() - osm_panel_rect_.y());
  double world_x = left + local_x;
  double world_y = top + local_y;

  if (lat_deg)
    *lat_deg = osm_world_y_to_lat(world_y, osm_zoom_);
  if (lon_deg)
    *lon_deg = osm_world_x_to_lon(world_x, osm_zoom_);
  return true;
}

void MapWidget::normalize_osm_center() {
  osm_zoom_ = std::max(0, osm_zoom_);
  (void)map_viewport_normalize_center(
      osm_zoom_, &osm_center_px_x_, &osm_center_px_y_);
}

bool MapWidget::fit_paths_into_view() {
  if (osm_panel_rect_.width() < 120 || osm_panel_rect_.height() < 120) {
    return false;
  }

  std::vector<LonLat> pts;
  {
    std::lock_guard<std::mutex> lk(g_path_seg_mtx);
    if (g_path_segments.empty()) {
      return false;
    }
    for (const auto &seg : g_path_segments) {
      if (!seg.polyline.empty()) {
        pts.insert(pts.end(), seg.polyline.begin(), seg.polyline.end());
      } else {
        pts.push_back({wrap_lon_deg(seg.start_lon_deg), seg.start_lat_deg});
        pts.push_back({wrap_lon_deg(seg.end_lon_deg), seg.end_lat_deg});
      }
    }
  }

  if (pts.empty()) {
    return false;
  }

  MapViewportFit fit;
  if (!map_viewport_fit_points(
          pts, osm_panel_rect_.width(), osm_panel_rect_.height(),
          4, 19, 0.90, 0.86, &fit)) {
    return false;
  }
  osm_zoom_ = fit.zoom;
  osm_center_px_x_ = fit.center_x;
  osm_center_px_y_ = fit.center_y;
  return true;
}

void MapWidget::start_route_prefetch(double lat0, double lon0, double lat1,
                                     double lon1, bool prioritize_latest) {
  if (route_service_)
    (void)route_service_->request(lat0, lon0, lat1, lon1,
                                  prioritize_latest);
}

void MapWidget::onRouteReply(QNetworkReply *reply) {
  if (!reply)
    return;

  const MapRouteReplyResult result =
      route_service_ ? route_service_->consume_reply(reply)
                     : MapRouteReplyResult{};
  if (!result.key.isEmpty() && result.key == preview_route_key_) {
    if (result.ready && result.polyline.size() >= 2) {
      preview_mode_ = PATH_MODE_PLAN;
      preview_polyline_ = result.polyline;
      has_preview_segment_ = true;
      preview_plan_route_ready_ = true;
      plan_status_ = tr_text("path.road_ready").toStdString();
    } else {
      preview_plan_route_ready_ = false;
      plan_status_ = tr_text("path.road_failed").toStdString();
    }
    update(osm_panel_rect_);
  }

  reply->deleteLater();
}

bool MapWidget::get_current_plan_anchor(double *lat_deg, double *lon_deg) {
  std::lock_guard<std::mutex> lk(g_path_seg_mtx);
  if (!g_path_segments.empty()) {
    const GuiPathSegment &last = g_path_segments.back();
    if (lat_deg)
      *lat_deg = last.end_lat_deg;
    if (lon_deg)
      *lon_deg = last.end_lon_deg;
    return true;
  }

  double receiver_lat = 0.0;
  double receiver_lon = 0.0;
  if (receiver_state_get(&receiver_lat, &receiver_lon)) {
    if (lat_deg)
      *lat_deg = receiver_lat;
    if (lon_deg)
      *lon_deg = receiver_lon;
    return true;
  }

  if (has_selected_llh_) {
    if (lat_deg)
      *lat_deg = selected_lat_deg_;
    if (lon_deg)
      *lon_deg = selected_lon_deg_;
    return true;
  }
  return false;
}

void MapWidget::set_preview_target(const QPoint &pos, int mode) {
  {
    std::lock_guard<std::mutex> lk(g_ctrl_mtx);
    if (!g_ctrl.running_ui) {
      plan_status_ = "Path planning available after START";
      return;
    }
  }

  double lat = 0.0;
  double lon = 0.0;
  if (!panel_point_to_llh(pos, &lat, &lon))
    return;

  double slat = 0.0;
  double slon = 0.0;
  if (!get_current_plan_anchor(&slat, &slon)) {
    plan_status_ = tr_text("path.need_anchor").toStdString();
    return;
  }

  preview_start_lat_deg_ = slat;
  preview_start_lon_deg_ = slon;
  preview_end_lat_deg_ = lat;
  preview_end_lon_deg_ = lon;
  preview_mode_ = mode;
  preview_plan_route_ready_ = false;
  preview_polyline_.clear();
  preview_route_key_.clear();

  const double raw_dist_m = distance_m_approx(slat, slon, lat, lon);
  if (raw_dist_m <= 0.5) {
    has_preview_segment_ = false;
    plan_status_ = tr_text("path.too_close").toStdString();
    return;
  }

  double vmax_mps = 20.0;
  {
    std::lock_guard<std::mutex> lk(g_ctrl_mtx);
    vmax_mps = g_ctrl.path_vmax_kmh / 3.6;
  }
  const double max_segment_m = path_dynamic_segment_cap_m(vmax_mps);
  (void)max_segment_m;

  if (mode == PATH_MODE_LINE) {
    preview_polyline_.push_back({wrap_lon_deg(slon), slat});
    preview_polyline_.push_back({wrap_lon_deg(lon), lat});
    has_preview_segment_ = true;
    preview_plan_route_ready_ = true;
    plan_status_ = tr_text("path.line_ready").toStdString();
    start_route_prefetch(slat, slon, lat, lon, false);
    return;
  }

  QString key = map_route_cache_key(slat, slon, lat, lon);
  preview_route_key_ = key;
  if (route_service_ &&
      route_service_->find_cached(key, &preview_polyline_)) {
    has_preview_segment_ = true;
    preview_plan_route_ready_ = true;
    const double route_len_m = path_polyline_length_m(preview_polyline_);
    (void)route_len_m;
    plan_status_ = tr_text("path.road_ready_cached").toStdString();
    return;
  }

  // PLAN mode should only render real smart-route geometry once available.
  has_preview_segment_ = true;

  const bool already_pending =
      route_service_ && route_service_->is_pending(key);

  if (!already_pending) {
    // Show an immediate straight fallback while async smart-route is loading.
    // This keeps interaction latency near line-mode without blocking UI.
    preview_polyline_.push_back({wrap_lon_deg(slon), slat});
    preview_polyline_.push_back({wrap_lon_deg(lon), lat});

    bool allow_dispatch = true;
    const auto now_tp = std::chrono::steady_clock::now();
    if (std::isfinite(last_route_prefetch_end_lat_deg_) &&
        std::isfinite(last_route_prefetch_end_lon_deg_)) {
      const int dt_ms = (int)std::chrono::duration_cast<std::chrono::milliseconds>(
                            now_tp - last_route_prefetch_tp_)
                            .count();
      const double moved_m = distance_m_approx(
          last_route_prefetch_end_lat_deg_, last_route_prefetch_end_lon_deg_,
          lat, lon);
      if (dt_ms >= 0 && dt_ms < route_prefetch_min_interval_ms_ &&
          moved_m < route_prefetch_min_move_m_) {
        allow_dispatch = false;
      }
    }

    if (allow_dispatch) {
      start_route_prefetch(slat, slon, lat, lon, true);
      last_route_prefetch_tp_ = now_tp;
      last_route_prefetch_end_lat_deg_ = lat;
      last_route_prefetch_end_lon_deg_ = lon;
    }
  }
  plan_status_ = tr_text("path.road_loading").toStdString();
}

void MapWidget::confirm_preview_segment() {
  const auto confirm_begin_tp = std::chrono::steady_clock::now();
  auto confirm_elapsed_ms = [&]() -> long long {
    return (long long)std::llround(
        std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - confirm_begin_tp)
            .count());
  };

  if (preview_confirm_in_progress_) {
    plan_status_ = tr_text("path.confirming").toStdString();
    update(osm_panel_rect_);
    update(right_bottom_region());
    return;
  }

  struct ConfirmGuard {
    bool *flag = nullptr;
    ~ConfirmGuard() {
      if (flag) {
        *flag = false;
      }
      QApplication::restoreOverrideCursor();
    }
  };
  preview_confirm_in_progress_ = true;
  QApplication::setOverrideCursor(Qt::BusyCursor);
  ConfirmGuard confirm_guard{&preview_confirm_in_progress_};

  plan_status_ = tr_text("path.confirming").toStdString();
  update(osm_panel_rect_);
  update(right_bottom_region());
  if (QCoreApplication *app = QCoreApplication::instance()) {
    if (QThread::currentThread() == app->thread()) {
      app->processEvents(QEventLoop::ExcludeUserInputEvents, 2);
    }
  }

  {
    std::lock_guard<std::mutex> lk(g_ctrl_mtx);
    if (!g_ctrl.running_ui) {
      plan_status_ = "Path planning available after START";
      return;
    }
  }

  if (!has_preview_segment_) {
    plan_status_ = tr_text("path.no_preview").toStdString();
    return;
  }

  int queued_chunks_now = 0;
  {
    std::lock_guard<std::mutex> lk(g_path_seg_mtx);
    for (const auto &seg : g_path_segments) {
      queued_chunks_now += std::max(1, seg.chunk_total - seg.chunk_done);
    }
    if (queued_chunks_now >= kMaxQueuedSegments) {
      plan_status_ = tr_text("path.queue_full").toStdString();
      return;
    }
  }

  char file_path[256] = {0};
  std::vector<LonLat> seg_polyline;
  double segment_dist_m =
      distance_m_approx(preview_start_lat_deg_, preview_start_lon_deg_,
                        preview_end_lat_deg_, preview_end_lon_deg_);
  double vmax_mps = 20.0;
  double accel_mps2 = 2.0;
  {
    std::lock_guard<std::mutex> lk(g_ctrl_mtx);
    vmax_mps = g_ctrl.path_vmax_kmh / 3.6;
    accel_mps2 = g_ctrl.path_accel_mps2;
  }
  const double max_segment_m = path_dynamic_segment_cap_m(vmax_mps);
  const double chunk_target_m = std::max(2000.0, max_segment_m);

  if (preview_mode_ == PATH_MODE_PLAN && preview_polyline_.size() >= 2) {
    segment_dist_m = path_polyline_length_m(preview_polyline_);
  }

  // In PLAN mode, never fallback to synchronous route fetch here.
  // Wait until async prefetch finishes, otherwise UI may block.
  if (preview_mode_ == PATH_MODE_PLAN && !preview_plan_route_ready_) {
    plan_status_ = tr_text("path.road_loading").toStdString();
    return;
  }

  if (segment_dist_m > chunk_target_m) {
    std::vector<LonLat> source_polyline;
    if (preview_mode_ == PATH_MODE_PLAN && preview_polyline_.size() >= 2) {
      source_polyline = preview_polyline_;
    } else {
      source_polyline.push_back({wrap_lon_deg(preview_start_lon_deg_),
                                 preview_start_lat_deg_});
      source_polyline.push_back({wrap_lon_deg(preview_end_lon_deg_),
                                 preview_end_lat_deg_});
    }

    std::vector<std::vector<LonLat>> chunks;
    if (!path_split_polyline_by_cap(source_polyline, chunk_target_m, &chunks)) {
      plan_status_ = tr_text("path.build_failed").toStdString();
      return;
    }

    const int free_slots = std::max(0, kMaxQueuedSegments - queued_chunks_now);
    if ((int)chunks.size() > free_slots) {
      char msg[180] = {0};
      std::snprintf(msg, sizeof(msg),
                    "Route needs %d segments (queue free %d). Reduce distance or clear queue.",
                    (int)chunks.size(), free_slots);
      plan_status_ = msg;
      map_gui_push_alert(1, msg);
      return;
    }

    const LonLat user_first = source_polyline.front();
    const LonLat user_last = source_polyline.back();

    for (const auto &chunk : chunks) {
      if (chunk.size() < 2)
        continue;
      char split_file_path[256] = {0};
      std::vector<LonLat> built_polyline;
      const LonLat &first = chunk.front();
      const LonLat &last = chunk.back();
      const int out_mode = preview_mode_;
      const std::vector<LonLat> *out_plan_poly =
          (out_mode == PATH_MODE_PLAN) ? &chunk : nullptr;
      if (!build_segment_path_file(first.lat, first.lon, last.lat, last.lon,
                                   out_mode, vmax_mps, accel_mps2, out_plan_poly,
                                   split_file_path, &built_polyline)) {
        plan_status_ = tr_text("path.build_failed").toStdString();
        return;
      }
      if (!enqueue_path_file_name(split_file_path)) {
        plan_status_ = tr_text("path.queue_reject").toStdString();
        return;
      }

      if (QCoreApplication *app = QCoreApplication::instance()) {
        if (QThread::currentThread() == app->thread()) {
          app->processEvents(QEventLoop::AllEvents, 2);
        }
      }
    }

    GuiPathSegment ui_seg{};
    ui_seg.start_lat_deg = user_first.lat;
    ui_seg.start_lon_deg = user_first.lon;
    ui_seg.end_lat_deg = user_last.lat;
    ui_seg.end_lon_deg = user_last.lon;
    ui_seg.mode = preview_mode_;
    ui_seg.state = PATH_SEG_QUEUED;
    ui_seg.chunk_total = std::max(1, (int)chunks.size());
    ui_seg.chunk_done = 0;
    ui_seg.polyline = std::move(source_polyline);
    std::snprintf(ui_seg.path_file, sizeof(ui_seg.path_file), "%s", "<split>");

    {
      std::lock_guard<std::mutex> lk(g_path_seg_mtx);
      g_path_segments.push_back(std::move(ui_seg));
    }

    has_preview_segment_ = false;
    preview_polyline_.clear();
    preview_route_key_.clear();
    if (chunks.size() <= 1) {
      char msg[160] = {0};
      std::snprintf(msg, sizeof(msg), "Segment confirmed (%lld ms).",
                    confirm_elapsed_ms());
      plan_status_ = msg;
      map_gui_push_alert(0, msg);
    } else {
      char msg[160] = {0};
      std::snprintf(msg, sizeof(msg),
                    "Segment confirmed (auto-split %d parts, %lld ms).",
                    (int)chunks.size(), confirm_elapsed_ms());
      plan_status_ = msg;
      map_gui_push_alert(0, msg);
    }
    return;
  }

  if (!build_segment_path_file(preview_start_lat_deg_, preview_start_lon_deg_,
                               preview_end_lat_deg_, preview_end_lon_deg_,
                               preview_mode_, vmax_mps, accel_mps2,
                               &preview_polyline_, file_path, &seg_polyline)) {
    plan_status_ = tr_text("path.build_failed").toStdString();
    return;
  }

  if (!enqueue_path_file_name(file_path)) {
    plan_status_ = tr_text("path.queue_reject").toStdString();
    return;
  }

  GuiPathSegment seg{};
  seg.start_lat_deg = preview_start_lat_deg_;
  seg.start_lon_deg = preview_start_lon_deg_;
  seg.end_lat_deg = preview_end_lat_deg_;
  seg.end_lon_deg = preview_end_lon_deg_;
  seg.mode = preview_mode_;
  seg.state = PATH_SEG_QUEUED;
  seg.chunk_total = 1;
  seg.chunk_done = 0;
  seg.polyline = std::move(seg_polyline);
  snprintf(seg.path_file, sizeof(seg.path_file), "%s", file_path);

  {
    std::lock_guard<std::mutex> lk(g_path_seg_mtx);
    g_path_segments.push_back(seg);
  }

  has_preview_segment_ = false;
  preview_polyline_.clear();
  {
    char msg[160] = {0};
    std::snprintf(msg, sizeof(msg), "Segment confirmed (%lld ms).",
                  confirm_elapsed_ms());
    plan_status_ = msg;
    map_gui_push_alert(0, msg);
  }
}

void MapWidget::try_undo_last_segment() {
  int undo_chunks = 0;
  {
    std::lock_guard<std::mutex> lk(g_path_seg_mtx);
    if (g_path_segments.empty() ||
        g_path_segments.back().state != PATH_SEG_QUEUED) {
      plan_status_ = tr_text("path.undo_fail").toStdString();
      return;
    }
    undo_chunks = std::max(1, g_path_segments.back().chunk_total);
  }

  for (int i = 0; i < undo_chunks; ++i) {
    char removed[256] = {0};
    if (!delete_last_queued_path(removed, sizeof(removed))) {
      plan_status_ = tr_text("path.undo_fail").toStdString();
      return;
    }
    map_gui_notify_path_segment_undo();
  }

  has_preview_segment_ = false;
  preview_polyline_.clear();
  plan_status_ = tr_text("path.undo_ok").toStdString();
}

bool MapWidget::lonlat_to_osm_screen(double lat_deg, double lon_deg,
                                     const QRect &panel, QPoint *out) const {
  if (!out)
    return false;
  double world = osm_world_size_for_zoom(osm_zoom_);
  double left = osm_center_px_x_ - (double)panel.width() * 0.5;
  double top = osm_center_px_y_ - (double)panel.height() * 0.5;
  double wx0 = osm_lon_to_world_x(lon_deg, osm_zoom_);
  double wy = osm_lat_to_world_y(lat_deg, osm_zoom_);

  int best_sx = 0;
  int best_sy = 0;
  double best_d2 = 1e30;
  bool ok = false;
  for (int k = -1; k <= 1; ++k) {
    double wx = wx0 + (double)k * world;
    int sx = panel.x() + (int)std::llround(wx - left);
    int sy = panel.y() + (int)std::llround(wy - top);
    double dx = (double)sx - (double)(panel.x() + panel.width() / 2);
    double dy = (double)sy - (double)(panel.y() + panel.height() / 2);
    double d2 = dx * dx + dy * dy;
    if (d2 < best_d2) {
      best_d2 = d2;
      best_sx = sx;
      best_sy = sy;
      ok = true;
    }
  }
  if (ok)
    *out = QPoint(best_sx, best_sy);
  return ok;
}

void MapWidget::draw_osm_panel(QPainter &p, const QRect &panel) {
  // Radar/Live Capture can receive RID fixes before a Controller CENTER has
  // been delivered (for example after restarting only the GNSS GUI).  Seed the
  // OSM observer from the in-boundary target centroid so map markers are not
  // suppressed merely because selected_llh has not been initialized yet.
  const bool selected_center_valid =
      has_selected_llh_ && std::isfinite(selected_lat_deg_) &&
      std::isfinite(selected_lon_deg_) &&
      !(std::abs(selected_lat_deg_) < 1e-9 &&
        std::abs(selected_lon_deg_) < 1e-9);
  if (is_crossbow_mode() && !selected_center_valid && dji_detect_mgr_) {
    const auto seed_targets = dji_detect_mgr_->targets_snapshot();
    double sum_lat = 0.0;
    double sum_lon = 0.0;
    int seed_count = 0;
    for (const auto &target : seed_targets) {
      if (!target_within_controller_count(target.device_id) ||
          target.whitelisted || !target.has_geo ||
          !std::isfinite(target.drone_lat) ||
          !std::isfinite(target.drone_lon)) {
        continue;
      }
      sum_lat += target.drone_lat;
      sum_lon += target.drone_lon;
      ++seed_count;
    }
    if (seed_count > 0) {
      selected_lat_deg_ = sum_lat / seed_count;
      selected_lon_deg_ = wrap_lon_deg(sum_lon / seed_count);
      selected_h_m_ = 0.0;
      has_selected_llh_ = true;
      receiver_state_set(selected_lat_deg_, selected_lon_deg_);
      receiver_anim_valid_ = true;
      receiver_anim_lat_deg_ = selected_lat_deg_;
      receiver_anim_lon_deg_ = selected_lon_deg_;
      receiver_anim_target_lat_deg_ = selected_lat_deg_;
      receiver_anim_target_lon_deg_ = selected_lon_deg_;
      receiver_anim_last_tp_ = std::chrono::steady_clock::now();
      crossbow_auto_overview_done_ = false;
    }
  }

  // On the first valid Crossbow target set, restore an overview containing
  // both the observer and every geolocated hostile UAV.  Controller scenes
  // may span hundreds of metres, so retaining a previous zoom-20 viewport can
  // otherwise put every red target marker just outside the OSM panel.
  if (is_crossbow_mode() && !crossbow_auto_overview_done_ &&
      !is_map_center_locked() &&
      has_selected_llh_ && dji_detect_mgr_ &&
      panel.width() >= 120 && panel.height() >= 120) {
    std::vector<LonLat> overview_points;
    overview_points.push_back(
        {wrap_lon_deg(selected_lon_deg_), selected_lat_deg_});
    // Include the configured radial boundary so OSM uses the same physical
    // scale as both radar views instead of fitting only the current targets.
    const double boundary_m = std::max(10.0, controller_boundary_half_m_);
    const double lat_delta = boundary_m / 111320.0;
    const double cos_lat = std::max(
        0.15, std::cos(selected_lat_deg_ * M_PI / 180.0));
    const double lon_delta = boundary_m / (111320.0 * cos_lat);
    overview_points.push_back(
        {wrap_lon_deg(selected_lon_deg_), selected_lat_deg_ + lat_delta});
    overview_points.push_back(
        {wrap_lon_deg(selected_lon_deg_), selected_lat_deg_ - lat_delta});
    overview_points.push_back(
        {wrap_lon_deg(selected_lon_deg_ + lon_delta), selected_lat_deg_});
    overview_points.push_back(
        {wrap_lon_deg(selected_lon_deg_ - lon_delta), selected_lat_deg_});
    const auto overview_targets = dji_detect_mgr_->targets_snapshot();
    for (const auto &target : overview_targets) {
      if (target_within_controller_count(target.device_id) &&
          !target.whitelisted && target.has_geo &&
          std::isfinite(target.drone_lat) &&
          std::isfinite(target.drone_lon)) {
        overview_points.push_back(
            {wrap_lon_deg(target.drone_lon), target.drone_lat});
      }
    }
    if (overview_points.size() > 1) {
      MapViewportFit fit;
      if (map_viewport_fit_points(overview_points, panel.width(), panel.height(),
                                  4, 20, 0.78, 0.74, &fit)) {
        osm_zoom_ = fit.zoom;
        osm_zoom_base_ = fit.zoom;
        osm_center_px_x_ = fit.center_x;
        osm_center_px_y_ = fit.center_y;
        normalize_osm_center();
        request_visible_tiles();
        osm_bg_needs_redraw_ = true;
        crossbow_auto_overview_done_ = true;
      }
    }
  }

  osm_panel_rect_ = panel;
  if (panel.width() < 8 || panel.height() < 8) return;
  const auto map_perf_start_tp = std::chrono::steady_clock::now();
  double map_tile_fetch_ms = 0.0;
  double map_bg_compose_ms = 0.0;
  double map_overlay_draw_ms = 0.0;
  // Live UAV updates repaint this function at high frequency. Tile discovery
  // is only needed when the viewport/background changes, not for every moving
  // marker frame.
  if (osm_bg_needs_redraw_ || dragging_osm_ || tile_cache_.empty())
    request_visible_tiles();
  map_tile_fetch_ms =
      std::chrono::duration<double, std::milli>(
          std::chrono::steady_clock::now() - map_perf_start_tp)
          .count();
  bool running_ui = false;
  bool jam_selected = false;
  int interference_selection = -1;
  {
    std::lock_guard<std::mutex> lk(g_ctrl_mtx);
    running_ui = g_ctrl.running_ui;
    interference_selection = g_ctrl.interference_selection;
    jam_selected = (interference_selection == 1);
  }

  // Mode transition hook: switching from spoof/jam to cross should immediately
  // activate cross-specific interaction state. Only once actually running
  // (STOP/RUN state), so merely selecting Crossbow in the mode switch has no
  // side effects until START is pressed.
  if (interference_selection != last_interference_selection_) {
    const bool entering_cross = (interference_selection == 2 && running_ui);
    last_interference_selection_ = interference_selection;
    if (entering_cross) {
      reset_crossbow_direction_state();
      sync_crossbow_ctrl_flags(false, false);
      if (has_selected_llh_) {
        sync_receiver_marker_to_selected_llh();
        QPoint selected_px;
        if (lonlat_to_osm_screen(selected_lat_deg_, selected_lon_deg_, panel,
                                 &selected_px)) {
          const double to_zero_bearing =
              bearing_deg(selected_lat_deg_, selected_lon_deg_, 0.0, 0.0);
          const double axis_rad = (to_zero_bearing - 90.0) * M_PI / 180.0;
          const int ray_len = std::max(panel.width(), panel.height());
          crossbow_mouse_pos_ = QPoint(
              selected_px.x() + (int)std::llround(std::cos(axis_rad) * ray_len),
              selected_px.y() + (int)std::llround(std::sin(axis_rad) * ray_len));
        } else {
          crossbow_mouse_pos_ = panel.center();
        }
        crossbow_has_mouse_ = true;

        // START already restored the exact user-selected viewport at 1.00X.
        // Do not apply a second close-range zoom here: it both overrides the
        // selected scale and can expose an all-loading-tile frame.
      }
    }
  }

  bool can_undo = false;
  if (running_ui) {
    std::lock_guard<std::mutex> lk(g_path_seg_mtx);
    can_undo = !g_path_segments.empty() &&
               g_path_segments.back().state == PATH_SEG_QUEUED;
  }

  const bool dji_on = dji_nfz_mgr_ && dji_nfz_mgr_->is_enabled();
  const bool tx_active = g_tx_active.load();
  long long elapsed_sec = 0;
  if (running_ui) {
    std::lock_guard<std::mutex> lk(g_time_mtx);
    const auto &base_tp = tx_active ? g_tx_start_tp : g_start_tp;
    elapsed_sec = std::chrono::duration_cast<std::chrono::seconds>(
                      std::chrono::steady_clock::now() - base_tp)
                      .count();
    if (elapsed_sec < 0)
      elapsed_sec = 0;
  }

  std::vector<MapOsmPanelSegment> segs;
  {
    std::lock_guard<std::mutex> lk(g_path_seg_mtx);
    segs.reserve(g_path_segments.size());
    for (const auto &seg : g_path_segments) {
      MapOsmPanelSegment copy;
      copy.start_lat_deg = seg.start_lat_deg;
      copy.start_lon_deg = seg.start_lon_deg;
      copy.end_lat_deg = seg.end_lat_deg;
      copy.end_lon_deg = seg.end_lon_deg;
      copy.mode = map_osm_panel_path_mode_from_int(seg.mode);
      copy.state = map_osm_panel_segment_state_from_int(seg.state);
      copy.polyline = seg.polyline;
      segs.push_back(std::move(copy));
    }
  }

  MapOsmPanelInput osm_in;
  std::vector<DjiNfzZone> visible_nfz_zones;
  int fetched_nfz_count = 0;
  if (dji_nfz_mgr_ && dji_nfz_mgr_->is_enabled()) {
    const auto &all_nfz_zones = dji_nfz_mgr_->get_zones();
    fetched_nfz_count = (int)all_nfz_zones.size();
    visible_nfz_zones.reserve(all_nfz_zones.size());

    const double left = osm_center_px_x_ - (double)panel.width() * 0.5;
    const double right = left + (double)panel.width();
    const double top = osm_center_px_y_ - (double)panel.height() * 0.5;
    const double bottom = top + (double)panel.height();
    const double lat_top = osm_world_y_to_lat(top, osm_zoom_);
    const double lat_bot = osm_world_y_to_lat(bottom, osm_zoom_);
    const double lon_left = osm_world_x_to_lon(left, osm_zoom_);
    const double lon_right = osm_world_x_to_lon(right, osm_zoom_);
    const double lat_min = std::min(lat_top, lat_bot);
    const double lat_max = std::max(lat_top, lat_bot);
    const double lat_expand = (lat_max - lat_min) * 0.35 + 0.08;

    auto lon_in_expanded = [&](double lon) {
      double d = wrap_lon_deg(lon - lon_left);
      const double span = std::abs(wrap_lon_deg(lon_right - lon_left));
      const double expand = span * 0.35 + 0.12;
      if (d < 0.0)
        d = -d;
      return d <= (span + expand);
    };

    for (const auto &zone : all_nfz_zones) {
      const int layer_idx = nfz_zone_layer_index(zone);
      if (layer_idx < 0 || layer_idx >= (int)nfz_layer_visible_.size() ||
          !nfz_layer_visible_[layer_idx]) {
        continue;
      }

      if (zone.has_outer_bbox) {
        if (zone.outer_max_lat < (lat_min - lat_expand) ||
            zone.outer_min_lat > (lat_max + lat_expand)) {
          continue;
        }
        if (!lon_in_expanded(zone.outer_min_lon) &&
            !lon_in_expanded(zone.outer_max_lon) &&
            !lon_in_expanded(0.5 * (zone.outer_min_lon + zone.outer_max_lon))) {
          continue;
        }
      }
      visible_nfz_zones.push_back(zone);
    }
  }

  osm_in.panel = panel;
  osm_in.language = ui_language_;
  osm_in.osm_zoom = osm_zoom_;
  osm_in.osm_zoom_base = osm_zoom_base_;
  osm_in.osm_center_px_x = osm_center_px_x_;
  osm_in.osm_center_px_y = osm_center_px_y_;
  osm_in.tile_cache = &tile_cache_;
  osm_in.path_segments = &segs;
  osm_in.preview_polyline = &preview_polyline_;
  osm_in.nfz_zones = visible_nfz_zones.empty() ? nullptr : &visible_nfz_zones;
  osm_in.coord_to_screen = [this, &panel](double lat, double lon, QPoint *out) {
    return this->lonlat_to_osm_screen(lat, lon, panel, out);
  };
  osm_in.nfz_enabled = dji_on;
  osm_in.show_nfz_diag = nfz_diag_visible_;
  osm_in.dji_nfz_fetched_count = fetched_nfz_count;
  osm_in.dji_nfz_visible_count = (int)visible_nfz_zones.size();
  osm_in.has_selected_llh = has_selected_llh_;
  osm_in.selected_lat_deg = selected_lat_deg_;
  osm_in.selected_lon_deg = selected_lon_deg_;
  osm_in.has_preview_segment = has_preview_segment_;
  osm_in.preview_mode = map_osm_panel_path_mode_from_int(preview_mode_);
  osm_in.preview_plan_route_ready = preview_plan_route_ready_;
  osm_in.preview_start_lat_deg = preview_start_lat_deg_;
  osm_in.preview_start_lon_deg = preview_start_lon_deg_;
  osm_in.preview_end_lat_deg = preview_end_lat_deg_;
  osm_in.preview_end_lon_deg = preview_end_lon_deg_;
  double raw_receiver_lat = 0.0;
  double raw_receiver_lon = 0.0;
  const bool raw_receiver_valid =
      receiver_state_get(&raw_receiver_lat, &raw_receiver_lon) != 0;
  osm_in.receiver_valid = receiver_anim_valid_ || raw_receiver_valid;
  osm_in.receiver_lat_deg =
      receiver_anim_valid_ ? receiver_anim_lat_deg_ : raw_receiver_lat;
  osm_in.receiver_lon_deg =
      receiver_anim_valid_ ? receiver_anim_lon_deg_ : raw_receiver_lon;
  osm_in.running_ui = running_ui;
  osm_in.jam_selected = jam_selected;
  osm_in.can_undo = can_undo;
  osm_in.dark_map_mode = dark_map_mode_;
  osm_in.show_sector_button = (interference_selection == 2);
  osm_in.sector_visible = crossbow_osm_sector_visible_;
  osm_in.tutorial_enabled = tutorial_enabled_;
  osm_in.tutorial_hovered = tutorial_toggle_hovered_;
  osm_in.tutorial_overlay_visible = tutorial_overlay_visible_;
  osm_in.tutorial_step = tutorial_step_;
  osm_in.show_search_return = show_search_return_;
  osm_in.search_box_rect = search_box_ ? search_box_->geometry() : QRect();
  osm_in.show_launch_button = false;
  osm_in.nfz_layer_visible = nfz_layer_visible_;
  osm_in.tx_active = tx_active;
  osm_in.elapsed_sec = elapsed_sec;
  osm_in.scale_ruler_enabled = scale_ruler_enabled_;
  osm_in.scale_ruler_has_start = scale_ruler_has_start_;
  osm_in.scale_ruler_start_lat_deg = scale_ruler_start_lat_deg_;
  osm_in.scale_ruler_start_lon_deg = scale_ruler_start_lon_deg_;
  osm_in.scale_ruler_has_end = scale_ruler_has_end_;
  osm_in.scale_ruler_end_lat_deg = scale_ruler_end_lat_deg_;
  osm_in.scale_ruler_end_lon_deg = scale_ruler_end_lon_deg_;
  osm_in.scale_ruler_end_fixed = scale_ruler_end_fixed_;
  osm_in.plan_status = QString::fromStdString(plan_status_);

  constexpr int kDragCachePaddingPx = 256;
  const QSize desired_cache_size(
      panel.width() + kDragCachePaddingPx * 2,
      panel.height() + kDragCachePaddingPx * 2);
  const double cached_drag_dx = osm_center_px_x_ - osm_bg_cache_center_px_x_;
  const double cached_drag_dy = osm_center_px_y_ - osm_bg_cache_center_px_y_;
  const bool drag_inside_cached_margin =
      std::abs(cached_drag_dx) <= kDragCachePaddingPx - 8 &&
      std::abs(cached_drag_dy) <= kDragCachePaddingPx - 8;
  const bool can_translate_cached_bg = dragging_osm_ && osm_bg_cache_valid_ &&
      !osm_bg_cache_.isNull() && osm_bg_cache_size_ == desired_cache_size &&
      osm_bg_cache_zoom_ == osm_zoom_ &&
      osm_bg_cache_dark_map_mode_ == dark_map_mode_ &&
      drag_inside_cached_margin;
  const bool bg_needs_rebuild = !can_translate_cached_bg &&
      (osm_bg_needs_redraw_ || !osm_bg_cache_valid_ ||
       osm_bg_cache_size_ != desired_cache_size || osm_bg_cache_zoom_ != osm_zoom_ ||
       osm_bg_cache_center_px_x_ != osm_center_px_x_ ||
       osm_bg_cache_center_px_y_ != osm_center_px_y_ ||
       osm_bg_cache_dark_map_mode_ != dark_map_mode_);
  const auto bg_compose_start_tp = std::chrono::steady_clock::now();
  if (bg_needs_rebuild) {
    osm_bg_cache_size_ = desired_cache_size;
    osm_bg_cache_zoom_ = osm_zoom_;
    osm_bg_cache_center_px_x_ = osm_center_px_x_;
    osm_bg_cache_center_px_y_ = osm_center_px_y_;
    osm_bg_cache_dark_map_mode_ = dark_map_mode_;
    osm_bg_needs_redraw_ = false;
    osm_bg_cache_ = QImage(osm_bg_cache_size_, QImage::Format_RGB32);
    osm_bg_cache_.fill(QColor("#081425"));
    if (!osm_bg_cache_.isNull()) {
      QPainter cache_p(&osm_bg_cache_);
      MapOsmPanelInput cache_in = osm_in;
      cache_in.panel = QRect(QPoint(0, 0), desired_cache_size);
      map_draw_osm_panel_static(cache_p, cache_in);
    }
    osm_bg_cache_valid_ = true;
  }

  if (!osm_bg_cache_.isNull()) {
    if (can_translate_cached_bg) {
      const QRect source_rect(
          kDragCachePaddingPx + (int)std::llround(cached_drag_dx),
          kDragCachePaddingPx + (int)std::llround(cached_drag_dy),
          panel.width(), panel.height());
      p.drawImage(panel, osm_bg_cache_, source_rect);
    } else {
      const QRect source_rect(kDragCachePaddingPx, kDragCachePaddingPx,
                              panel.width(), panel.height());
      p.drawImage(panel, osm_bg_cache_, source_rect);
    }
  }
  map_bg_compose_ms =
      std::chrono::duration<double, std::milli>(
          std::chrono::steady_clock::now() - bg_compose_start_tp)
          .count();

  const auto overlay_draw_start_tp = std::chrono::steady_clock::now();

  MapOsmPanelState osm_out;
  // NFZ polygons are static for a viewport and are already baked into the
  // background cache above. Avoid re-tessellating them on every 60 FPS UAV
  // marker refresh.
  MapOsmPanelInput dynamic_osm_in = osm_in;
  dynamic_osm_in.nfz_zones = nullptr;
  map_draw_osm_panel_overlay(p, dynamic_osm_in, &osm_out);
  lang_btn_rect_ = osm_out.lang_btn_rect;
  back_btn_rect_ = osm_out.back_btn_rect;
  osm_recenter_btn_rect_ = osm_out.recenter_btn_rect;
  nfz_btn_rect_ = osm_out.nfz_btn_rect;
  dark_mode_btn_rect_ = osm_out.dark_mode_btn_rect;
  osm_sector_btn_rect_ = osm_out.sector_btn_rect;
  rid_controller_btn_rect_ = osm_out.rid_controller_btn_rect;
  tutorial_toggle_rect_ = osm_out.tutorial_toggle_rect;
  search_return_btn_rect_ = osm_out.search_return_btn_rect;
  osm_stop_btn_rect_ = osm_out.osm_stop_btn_rect;
  osm_launch_btn_rect_ = osm_out.osm_launch_btn_rect;
  osm_runtime_rect_ = osm_out.osm_runtime_rect;
  osm_scale_bar_rect_ = osm_out.osm_scale_bar_rect;
  osm_status_badge_rects_ = osm_out.status_badge_rects;
  osm_nfz_legend_row_rects_ = osm_out.nfz_legend_row_rects;

  // The former "UAV DETECTED" HUD was removed; target details now live in
  // the Live Capture table and radar markers only.
  if (false && is_crossbow_mode() && dji_detect_ui_detected_) {
    QString model_txt = dji_detect_ui_model_.trimmed();
    if (model_txt.isEmpty()) {
      model_txt = QStringLiteral("Unknown model");
    }
    model_txt = model_txt.toUpper();
    const int conf_pct = (int)std::llround(std::max(0.0, std::min(1.0, dji_detect_ui_confidence_)) * 100.0);
    int esp32_rid_count = 0;
    if (dji_detect_mgr_) {
      const auto snap = dji_detect_mgr_->targets_snapshot();
      for (const auto &t : snap) {
        if (!t.whitelisted &&
            (t.source == QStringLiteral("esp32-rid") ||
             t.source == QStringLiteral("usrp-rid"))) {
          ++esp32_rid_count;
        }
      }
    }
    const int n_targets = esp32_rid_count > 0
        ? esp32_rid_count : std::max(1, dji_detect_ui_target_count_);

    // Build extended HUD with trajectory and state lines.
    QString line1 = esp32_rid_count > 0
        ? QString("UAV DETECTED x%1 | SOURCE ESP32 RF | RX USRP RX2 (%2%)")
              .arg(n_targets)
              .arg(conf_pct)
        : QString("UAV DETECTED x%1 | SOURCE %2 (%3%)")
              .arg(n_targets)
              .arg(model_txt)
              .arg(conf_pct);
    QString line2;
    {
      // Find best target velocity for display.
      double best_spd = -1.0;
      double best_hdg = 0.0;
      if (dji_detect_mgr_) {
        const auto snap = dji_detect_mgr_->targets_snapshot();
        for (const auto &t : snap) {
          if (t.confirmed_dji && !t.whitelisted && t.has_velocity) {
            if (best_spd < 0.0 || t.speed_mps > best_spd) {
              best_spd = t.speed_mps;
              best_hdg = t.heading_deg;
            }
          }
        }
      }
      if (best_spd >= 0.0) {
        line2 = QString("HDG %1°  SPD %2 m/s")
                    .arg((int)std::llround(best_hdg))
                    .arg(best_spd, 0, 'f', 1);
      }
      if (crossbow_spoof_following_) {
        const QString tag = crossbow_auto_jam_latched_
                                ? "  ▶ JAMMING"
                                : "  ✓ FOLLOWING SPOOF";
        line2 = line2.isEmpty() ? tag.trimmed() : line2 + tag;
      } else if (crossbow_auto_jam_latched_) {
        const QString tag = "  ▶ JAMMING";
        line2 = line2.isEmpty() ? tag.trimmed() : line2 + tag;
      }
    }

    const bool two_lines = !line2.isEmpty();
    QFont old_font = p.font();
    QFont hud_font = old_font;
    hud_font.setBold(true);
    hud_font.setPointSize(std::max(11, std::min(16, panel.height() / 40)));
    p.setFont(hud_font);

    const int pad_x = 14;
    const int pad_y = 8;
    const int line_gap = 4;
    const int text_w1 = p.fontMetrics().horizontalAdvance(line1);
    const int text_w2 = two_lines ? p.fontMetrics().horizontalAdvance(line2) : 0;
    const int text_h  = p.fontMetrics().height();
    const int box_w = std::max(text_w1, text_w2) + pad_x * 2;
    const int box_h = two_lines ? (text_h * 2 + line_gap + pad_y * 2) : (text_h + pad_y * 2);
    const int box_x = panel.x() + (panel.width() - box_w) / 2;
    const int box_y = panel.y() + std::max(18, panel.height() / 7);
    const QRect box(box_x, box_y, box_w, box_h);

    // Border colour: red when jamming, yellow when following, blue otherwise.
    QColor border_col = crossbow_auto_jam_latched_
                            ? QColor(239, 68, 68, 220)
                            : (crossbow_spoof_following_ ? QColor(251, 191, 36, 220)
                                                         : QColor(125, 211, 252, 220));

    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(QPen(border_col, 1.2));
    p.setBrush(QColor(8, 24, 42, 228));
    p.drawRoundedRect(box, 10, 10);
    p.setPen(QColor("#e5eefc"));
    const QRect r1(box.x(), box.y() + pad_y, box.width(), text_h);
    p.drawText(r1, Qt::AlignCenter, line1);
    if (two_lines) {
      p.setPen(crossbow_spoof_following_
                   ? (crossbow_auto_jam_latched_ ? QColor(252, 165, 165) : QColor(253, 224, 71))
                   : QColor("#b3c8e8"));
      const QRect r2(box.x(), r1.bottom() + line_gap, box.width(), text_h);
      p.drawText(r2, Qt::AlignCenter, line2);
    }
    p.setRenderHint(QPainter::Antialiasing, false);

    p.setFont(old_font);
  }

  // The former RID DBG / Last RID diagnostic HUDs were removed from the map.
  if (false && is_crossbow_mode() && dji_detect_mgr_) {
    const auto snap = dji_detect_mgr_->targets_snapshot();
    const auto rid_diag = dji_detect_mgr_->last_rid_diag_snapshot();
    const auto rid_runtime = dji_detect_mgr_->last_rid_runtime_snapshot();
    int hostile_count = 0;
    int aoa_anon_count = 0;
    double nearest_aoa_m = -1.0;
    for (const auto &t : snap) {
      if (t.confirmed_dji && !t.whitelisted) {
        hostile_count++;
      }
      if (t.source == QStringLiteral("aoa-passive") && t.has_distance && t.distance_m > 0.0) {
        aoa_anon_count++;
        if (nearest_aoa_m < 0.0 || t.distance_m < nearest_aoa_m) {
          nearest_aoa_m = t.distance_m;
        }
      }
    }

    const int conf_pct = (int)std::llround(
        std::max(0.0, std::min(1.0, dji_detect_ui_confidence_)) * 100.0);
    const QString raw_src_txt = dji_detect_ui_source_.trimmed();
    const QString src_txt =
        (raw_src_txt == QStringLiteral("esp32-rid") ||
         raw_src_txt == QStringLiteral("usrp-rid"))
            ? QStringLiteral("ESP32 RF / USRP RX2")
            : (raw_src_txt.isEmpty() ? QStringLiteral("n/a") : raw_src_txt);
    const QString model_txt = dji_detect_ui_model_.trimmed().isEmpty()
                    ? QStringLiteral("n/a")
                    : dji_detect_ui_model_.trimmed();
    const QString aoa_dist_txt = (nearest_aoa_m > 0.0)
                                     ? QString::number(nearest_aoa_m, 'f', 1)
                                     : QStringLiteral("n/a");
    const QString dbg1 = QString("RID DBG  det=%1  conf=%2%%  src=%3  model=%4")
                             .arg(dji_detect_ui_detected_ ? QStringLiteral("Y")
                                                           : QStringLiteral("N"))
                             .arg(conf_pct)
                 .arg(src_txt)
                 .arg(model_txt);
    const QString dbg2 = QString("targets=%1 hostile=%2 aoaAnon=%3 nearAoA=%4m")
                             .arg((int)snap.size())
                             .arg(hostile_count)
                             .arg(aoa_anon_count)
                             .arg(aoa_dist_txt);
    const QString dbg3 = QString("spoofFollow=%1 autoJam=%2")
                             .arg(crossbow_spoof_following_ ? QStringLiteral("Y")
                                                             : QStringLiteral("N"))
                             .arg(crossbow_auto_jam_latched_ ? QStringLiteral("Y")
                                                              : QStringLiteral("N"));

    const QString last_rid_line =
      rid_diag.has_sample
        ? QString("Last RID: %1 | %2")
            .arg(rid_diag.protocol.isEmpty() ? QStringLiteral("Unknown")
                             : rid_diag.protocol)
            .arg(rid_diag.has_distance
                 ? QString("%1m").arg(rid_diag.distance_m, 0, 'f', 1)
                 : QStringLiteral("dist n/a"))
        : QStringLiteral("Last RID: n/a");
    const QString geom_line = QString("Geom Valid: %1")
                    .arg(rid_diag.geom_valid ? QStringLiteral("YES")
                                 : QStringLiteral("NO"));
    const QString gate_line = QString("Gate Status: %1")
                    .arg(rid_diag.has_sample && !rid_diag.gate_status.isEmpty()
                         ? rid_diag.gate_status
                         : QStringLiteral("n/a"));
    auto bridge_runtime_line = [&](const QString &label, const DjiRidBridgeSnapshot &bridge) {
      if (!bridge.has_sample) {
        return QString("%1: n/a").arg(label);
      }
      QString detail = QString("rx %1 oui %2 loc %3 rec %4")
                           .arg((qulonglong)bridge.rx)
                           .arg((qulonglong)bridge.oui)
                           .arg((qulonglong)bridge.loc)
                           .arg(bridge.recovery_count);
      if (bridge.health_status == QStringLiteral("warn-idle") ||
          bridge.health_status == QStringLiteral("idle")) {
        detail += QString(" idle %1s").arg(bridge.idle_windows);
      } else if (bridge.health_status == QStringLiteral("warn-no-signature")) {
        detail += QString(" noSig %1s").arg(bridge.no_signature_windows);
      }
      const QString health = bridge.health_status.isEmpty()
                                 ? QStringLiteral("ok")
                                 : bridge.health_status;
      return QString("%1: %2 | %3").arg(label, health, detail);
    };
    const QString wifi_runtime_line = bridge_runtime_line(QStringLiteral("Wi-Fi"), rid_runtime.wifi);
    const QString ble_runtime_line = bridge_runtime_line(QStringLiteral("BLE"), rid_runtime.ble);

    QFont old_font = p.font();
    QFont dbg_font = old_font;
    dbg_font.setPointSize(std::max(8, std::min(11, panel.height() / 70)));
    dbg_font.setBold(true);
    p.setFont(dbg_font);

    const int pad_x = 10;
    const int pad_y = 6;
    const int line_gap = 2;
    const int w = std::max({
        p.fontMetrics().horizontalAdvance(dbg1),
        p.fontMetrics().horizontalAdvance(dbg2),
        p.fontMetrics().horizontalAdvance(dbg3)}) + pad_x * 2;
    const int h_line = p.fontMetrics().height();
    const int h = h_line * 3 + line_gap * 2 + pad_y * 2;
    const QRect box(panel.x() + 14, panel.y() + 56, w, h);

    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(QPen(QColor(56, 189, 248, 180), 1.0));
    p.setBrush(QColor(6, 18, 32, 220));
    p.drawRoundedRect(box, 8, 8);
    p.setPen(QColor(191, 219, 254, 235));
    p.drawText(QRect(box.x() + pad_x, box.y() + pad_y, box.width() - pad_x * 2, h_line),
               Qt::AlignLeft | Qt::AlignVCenter, dbg1);
    p.setPen(QColor(147, 197, 253, 225));
    p.drawText(QRect(box.x() + pad_x, box.y() + pad_y + h_line + line_gap,
                     box.width() - pad_x * 2, h_line),
               Qt::AlignLeft | Qt::AlignVCenter, dbg2);
    p.setPen(crossbow_auto_jam_latched_ ? QColor(252, 165, 165)
                                        : QColor(196, 181, 253));
    p.drawText(QRect(box.x() + pad_x,
                     box.y() + pad_y + (h_line + line_gap) * 2,
                     box.width() - pad_x * 2, h_line),
               Qt::AlignLeft | Qt::AlignVCenter, dbg3);
    p.setRenderHint(QPainter::Antialiasing, false);

    const int diag_w = std::max({
        p.fontMetrics().horizontalAdvance(last_rid_line),
        p.fontMetrics().horizontalAdvance(geom_line),
      p.fontMetrics().horizontalAdvance(gate_line),
      p.fontMetrics().horizontalAdvance(wifi_runtime_line),
      p.fontMetrics().horizontalAdvance(ble_runtime_line)}) + pad_x * 2;
    const int diag_h = h_line * 5 + line_gap * 4 + pad_y * 2;
    const QRect diag_box(panel.right() - diag_w - 14, panel.y() + 56, diag_w, diag_h);

    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(QPen(QColor(45, 212, 191, 170), 1.0));
    p.setBrush(QColor(5, 22, 20, 218));
    p.drawRoundedRect(diag_box, 8, 8);
    p.setPen(QColor(204, 251, 241, 235));
    p.drawText(QRect(diag_box.x() + pad_x, diag_box.y() + pad_y,
                     diag_box.width() - pad_x * 2, h_line),
               Qt::AlignLeft | Qt::AlignVCenter, last_rid_line);
    p.setPen(rid_diag.geom_valid ? QColor(110, 231, 183) : QColor(253, 186, 116));
    p.drawText(QRect(diag_box.x() + pad_x,
                     diag_box.y() + pad_y + h_line + line_gap,
                     diag_box.width() - pad_x * 2, h_line),
               Qt::AlignLeft | Qt::AlignVCenter, geom_line);
    QColor gate_col = QColor(191, 219, 254, 225);
    if (rid_diag.gate_status == QStringLiteral("PASSED")) {
      gate_col = QColor(110, 231, 183);
    } else if (rid_diag.gate_status == QStringLiteral("BLOCKED_WHITELIST")) {
      gate_col = QColor(196, 181, 253);
    } else if (rid_diag.gate_status == QStringLiteral("BLOCKED_CONFIDENCE")) {
      gate_col = QColor(252, 165, 165);
    }
    p.setPen(gate_col);
    p.drawText(QRect(diag_box.x() + pad_x,
                     diag_box.y() + pad_y + (h_line + line_gap) * 2,
                     diag_box.width() - pad_x * 2, h_line),
               Qt::AlignLeft | Qt::AlignVCenter, gate_line);
    p.setPen(rid_runtime.wifi.health_status == QStringLiteral("warn-idle") ||
             rid_runtime.wifi.health_status == QStringLiteral("idle") ||
             rid_runtime.wifi.health_status == QStringLiteral("warn-no-signature")
           ? QColor(252, 165, 165)
           : QColor(147, 197, 253, 225));
    p.drawText(QRect(diag_box.x() + pad_x,
             diag_box.y() + pad_y + (h_line + line_gap) * 3,
             diag_box.width() - pad_x * 2, h_line),
           Qt::AlignLeft | Qt::AlignVCenter, wifi_runtime_line);
    p.setPen(rid_runtime.ble.health_status == QStringLiteral("warn-idle") ||
             rid_runtime.ble.health_status == QStringLiteral("idle") ||
             rid_runtime.ble.health_status == QStringLiteral("warn-no-signature")
           ? QColor(252, 165, 165)
           : QColor(125, 211, 252, 225));
    p.drawText(QRect(diag_box.x() + pad_x,
             diag_box.y() + pad_y + (h_line + line_gap) * 4,
             diag_box.width() - pad_x * 2, h_line),
           Qt::AlignLeft | Qt::AlignVCenter, ble_runtime_line);
    p.setRenderHint(QPainter::Antialiasing, false);

    p.setFont(old_font);
  }

  // ── Crossbow geometric overlay + reverse NFZ retrieval + dual-zoom UI ─────
  if (is_crossbow_mode()) {
    if (has_selected_llh_) {
      if (dji_nfz_mgr_ && dji_nfz_mgr_->is_enabled() && !crossbow_far_fetch_done_) {
        const double lat_span = 0.45; // ~50 km latitude span
        const double cos_lat = std::max(0.2, std::cos(selected_lat_deg_ * M_PI / 180.0));
        const double lon_span = lat_span / cos_lat;
        dji_nfz_mgr_->trigger_fetch(selected_lon_deg_ - lon_span,
                                    selected_lon_deg_ + lon_span,
                                    selected_lat_deg_ + lat_span,
                                    selected_lat_deg_ - lat_span,
                                    osm_zoom_);
        crossbow_far_fetch_done_ = true;
      }

      bool has_forward_bearing = false;
      double forward_bearing_deg = 0.0;
      if (crossbow_direction_locked_) {
        forward_bearing_deg = crossbow_locked_bearing_deg_;
        has_forward_bearing = true;
      } else if (crossbow_has_mouse_ && !running_ui) {
        // During runtime (running_ui), freeze the bearing so the sector
        // direction stays stable — consistent with spoof mode behaviour.
        double mouse_lat = 0.0;
        double mouse_lon = 0.0;
        if (panel_point_to_llh(crossbow_mouse_pos_, &mouse_lat, &mouse_lon)) {
          forward_bearing_deg =
              bearing_deg(selected_lat_deg_, selected_lon_deg_, mouse_lat, mouse_lon);
          has_forward_bearing = true;
        }
      }
      if (!has_forward_bearing) {
        forward_bearing_deg = 0.0;
        has_forward_bearing = true;
      }

      double nfz_lat = 0.0;
      double nfz_lon = 0.0;
      double nfz_dist_m = 0.0;
      double nearest_reverse_dist_m = -1.0;
      bool has_valid_reverse_nfz = false;
      if (dji_nfz_mgr_ && dji_nfz_mgr_->is_enabled() && has_forward_bearing) {
        const auto &all_zones = dji_nfz_mgr_->get_zones();
        has_valid_reverse_nfz = nfz_find_reverse_zone_center_in_range(
            all_zones,
            selected_lat_deg_, selected_lon_deg_,
            forward_bearing_deg,
          16000.0, 1.0e9,
            &nfz_lat, &nfz_lon,
            &nfz_dist_m,
            &nearest_reverse_dist_m);

        if (has_valid_reverse_nfz) {
          crossbow_cached_nfz_valid_ = true;
          crossbow_cached_nfz_bearing_deg_ = forward_bearing_deg;
          crossbow_cached_nfz_lat_deg_ = nfz_lat;
          crossbow_cached_nfz_lon_deg_ = nfz_lon;
          crossbow_cached_nfz_dist_m_ = nfz_dist_m;
        } else if (crossbow_cached_nfz_valid_ && crossbow_direction_locked_) {
          // Cache fallback only when direction is locked (right-click):
          // prevents convergent lines from flickering on zoom-induced data gaps.
          nfz_lat = crossbow_cached_nfz_lat_deg_;
          nfz_lon = crossbow_cached_nfz_lon_deg_;
          nfz_dist_m = distance_m_approx(selected_lat_deg_, selected_lon_deg_,
                                         nfz_lat, nfz_lon);
          has_valid_reverse_nfz = (nfz_dist_m >= 16000.0);
          nearest_reverse_dist_m = nfz_dist_m;
        } else {
          // Direction not locked and no NFZ found → discard stale cache.
          crossbow_cached_nfz_valid_ = false;
        }
      }

      {
        std::lock_guard<std::mutex> lk(g_ctrl_mtx);
        g_ctrl.crossbow_distance_ok = has_valid_reverse_nfz;
        g_ctrl.crossbow_direction_confirmed =
        crossbow_direction_locked_ && has_valid_reverse_nfz;
      }

      // Keep OOR warning visible for at least 0.5s to avoid blink-disappear
      // when fetch/geometry momentarily drops nearest distance.
      {
        const auto now_tp = std::chrono::steady_clock::now();
        if (!has_valid_reverse_nfz && nearest_reverse_dist_m > 0.0) {
          crossbow_oor_hold_dist_m_ = nearest_reverse_dist_m;
          crossbow_oor_hold_until_tp_ = now_tp + std::chrono::milliseconds(500);
        } else if (!has_valid_reverse_nfz && nearest_reverse_dist_m <= 0.0 &&
                   crossbow_oor_hold_dist_m_ > 0.0 &&
                   now_tp < crossbow_oor_hold_until_tp_) {
          nearest_reverse_dist_m = crossbow_oor_hold_dist_m_;
        }
        if (has_valid_reverse_nfz || now_tp >= crossbow_oor_hold_until_tp_) {
          crossbow_oor_hold_dist_m_ = 0.0;
        }
      }

      QPoint center_px;
      if (lonlat_to_osm_screen(selected_lat_deg_, selected_lon_deg_, panel, &center_px)) {
        // ── Crossbow drone dots: AoA bearing/distance → OSM lat/lon → screen ─
        // Projects each confirmed, non-whitelisted target that has bearing+distance
        // onto the map as a red dot with a speed-history tail and distance label.
        auto draw_crossbow_target_dots = [&](const QRect &view_rect,
                                             int zoom_level,
                                             double panel_cx_px,
                                             double panel_cy_px) {
          if (!dji_detect_mgr_ || !osm_in.receiver_valid) return;
          const double recv_lat = osm_in.receiver_lat_deg;
          const double recv_lon = osm_in.receiver_lon_deg;
          const double cos_lat_d = std::max(0.15,
              std::cos(recv_lat * M_PI / 180.0));
          const double world_sz_d = osm_world_size_for_zoom(zoom_level);
          const double left_d = panel_cx_px -
              static_cast<double>(view_rect.width()) * 0.5;
          const double top_d  = panel_cy_px -
              static_cast<double>(view_rect.height()) * 0.5;

          const auto dots = dji_detect_mgr_->targets_snapshot();
          p.save();
          p.setRenderHint(QPainter::Antialiasing, true);
          p.setClipRect(view_rect);

          for (const auto &t : dots) {
            if (!target_within_controller_count(t.device_id)) continue;
            const bool live_rid_target =
                t.source == QStringLiteral("esp32-rid") ||
                t.source == QStringLiteral("usrp-rid") ||
                t.source == QStringLiteral("wifi-rid") ||
                t.source == QStringLiteral("wifi-nan-rid") ||
                t.source == QStringLiteral("bt-le-rid") ||
                t.source == QStringLiteral("ble-rid");
            if (t.whitelisted || (!t.confirmed_dji && !live_rid_target)) continue;
            double tgt_lat_d = 0.0;
            double tgt_lon_d = 0.0;
            const qint64 render_time_ms =
                QDateTime::currentMSecsSinceEpoch() - 130;
            if (t.has_geo) {
              tgt_lat_d = t.drone_lat;
              tgt_lon_d = t.drone_lon;
              // Render one RID interval behind real time and interpolate
              // between adjacent fixes.  The ESP32 reports at ~102.4 ms;
              // interpolation converts those discrete jumps into smooth 60
              // FPS map motion without inventing a long extrapolation.
              if (t.geo_trajectory.size() >= 2) {
                for (size_t gi = 1; gi < t.geo_trajectory.size(); ++gi) {
                  const auto &a = t.geo_trajectory[gi - 1];
                  const auto &b = t.geo_trajectory[gi];
                  if (render_time_ms < a.timestamp_ms ||
                      render_time_ms > b.timestamp_ms ||
                      b.timestamp_ms <= a.timestamp_ms)
                    continue;
                  const double f = std::clamp(
                      (double)(render_time_ms - a.timestamp_ms) /
                          (double)(b.timestamp_ms - a.timestamp_ms),
                      0.0, 1.0);
                  tgt_lat_d = a.lat + (b.lat - a.lat) * f;
                  double lon_step = b.lon - a.lon;
                  while (lon_step > 180.0) lon_step -= 360.0;
                  while (lon_step < -180.0) lon_step += 360.0;
                  tgt_lon_d = wrap_lon_deg(a.lon + lon_step * f);
                  break;
                }
              }
            } else {
              if (!t.has_bearing || !t.has_distance || t.distance_m <= 0.0) continue;
              const double brg_rad_d = t.bearing_deg * M_PI / 180.0;
              const double dlat_d = (t.distance_m * std::cos(brg_rad_d)) / 111320.0;
              const double dlon_d = (t.distance_m * std::sin(brg_rad_d)) /
                                     (111320.0 * cos_lat_d);
              tgt_lat_d = recv_lat + dlat_d;
              tgt_lon_d = recv_lon + dlon_d;
            }

            const double wx0_d = osm_lon_to_world_x(tgt_lon_d, zoom_level);
            const double wy_d  = osm_lat_to_world_y(tgt_lat_d, zoom_level);

            double wx_d = wx0_d;
            for (int k = -1; k <= 1; ++k) {
              const double wx_k = wx0_d + static_cast<double>(k) * world_sz_d;
              if (std::abs(wx_k - panel_cx_px) < std::abs(wx_d - panel_cx_px))
                wx_d = wx_k;
            }
            const int sx_d = view_rect.x() +
                             static_cast<int>(std::llround(wx_d - left_d));
            const int sy_d = view_rect.y() +
                             static_cast<int>(std::llround(wy_d - top_d));

            if (sx_d < view_rect.x() - 20 || sx_d > view_rect.right() + 20) continue;
            if (sy_d < view_rect.y() - 20 || sy_d > view_rect.bottom() + 20) continue;

            const QPointF dot_pt(static_cast<double>(sx_d),
                                 static_cast<double>(sy_d));

            // Draw the actual GPS history on OSM.  This uses the same decoded
            // fixes as Live Capture/radar, so panning and zooming preserve the
            // geographically correct UAV path instead of a synthetic tail.
            if (t.geo_trajectory.size() >= 2) {
              QPainterPath geo_path;
              bool have_geo_point = false;
              for (const auto &history : t.geo_trajectory) {
                if (history.timestamp_ms > render_time_ms) break;
                if (!std::isfinite(history.lat) || !std::isfinite(history.lon) ||
                    history.lat < -90.0 || history.lat > 90.0 ||
                    history.lon < -180.0 || history.lon > 180.0) {
                  have_geo_point = false;
                  continue;
                }
                double hist_wx = osm_lon_to_world_x(history.lon, zoom_level);
                const double hist_wy = osm_lat_to_world_y(history.lat, zoom_level);
                for (int k = -1; k <= 1; ++k) {
                  const double candidate = hist_wx + static_cast<double>(k) * world_sz_d;
                  if (std::abs(candidate - panel_cx_px) <
                      std::abs(hist_wx - panel_cx_px))
                    hist_wx = candidate;
                }
                const QPointF history_pt(
                    view_rect.x() + hist_wx - left_d,
                    view_rect.y() + hist_wy - top_d);
                if (!have_geo_point) {
                  geo_path.moveTo(history_pt);
                  have_geo_point = true;
                } else {
                  geo_path.lineTo(history_pt);
                }
              }
              const QPointF smooth_end(
                  view_rect.x() + wx_d - left_d,
                  view_rect.y() + wy_d - top_d);
              if (have_geo_point)
                geo_path.lineTo(smooth_end);
              p.setPen(QPen(QColor(255, 72, 92, 185), 2.0,
                            Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
              p.setBrush(Qt::NoBrush);
              p.drawPath(geo_path);
            }

            // Red hostile dot
            p.setPen(QPen(QColor(160, 0, 0, 230), 1.5));
            p.setBrush(QColor(240, 50, 50, 210));
            p.drawEllipse(dot_pt, 5.5, 5.5);
            // Live Capture UAV ID label.  Keep only the numeric suffix so
            // RID-UAV-10 is rendered compactly as "10" beside its map dot.
            {
              QString id_number;
              for (int id_pos = t.device_id.size() - 1; id_pos >= 0; --id_pos) {
                const QChar ch = t.device_id.at(id_pos);
                if (!ch.isDigit()) break;
                id_number.prepend(ch);
              }
              QFont lbl_f;
              lbl_f.setPixelSize(11);
              lbl_f.setBold(true);
              p.setFont(lbl_f);
              p.setPen(QColor(255, 225, 225, 240));
              if (!id_number.isEmpty()) {
                p.drawText(QPointF(dot_pt.x() + 8.0, dot_pt.y() + 4.0),
                           id_number);
              }
            }
          }
          p.restore();
        };

        if (crossbow_osm_sector_visible_) {
          const double cos_lat_sector = std::max(
              0.15, std::cos(selected_lat_deg_ * M_PI / 180.0));
          const double mpp_sector = (40075016.0 * cos_lat_sector) /
              (256.0 * std::pow(2.0, static_cast<double>(osm_zoom_)));
          const double solid_radius_px =
              std::min(150.0, controller_boundary_half_m_) /
              std::max(1e-9, mpp_sector);
          const double outer_radius_px = controller_boundary_half_m_ /
              std::max(1e-9, mpp_sector);
          const int active_sector = std::clamp(crossbow_active_sector_, 0, 2);
          const bool detected =
              crossbow_sector_counts_[(size_t)active_sector] > 0;
          if (detected) {
            QPainterPath osm_sector;
            osm_sector.moveTo(center_px);
            for (int si = 0; si <= 64; ++si) {
              const double bearing = active_sector * 120.0 +
                  120.0 * si / 64.0;
              const double angle = (bearing - 90.0) * M_PI / 180.0;
              osm_sector.lineTo(
                  center_px.x() + std::cos(angle) * solid_radius_px,
                  center_px.y() + std::sin(angle) * solid_radius_px);
            }
            osm_sector.closeSubpath();
            p.setPen(QPen(QColor(255, 196, 64, 235), 2.0));
            p.setBrush(QColor(255, 196, 64, 80));
            p.drawPath(osm_sector);
          }
          for (int boundary = 0; boundary < 3; ++boundary) {
            const double angle =
                (boundary * 120.0 - 90.0) * M_PI / 180.0;
            const QPointF inner(
                center_px.x() + std::cos(angle) * solid_radius_px,
                center_px.y() + std::sin(angle) * solid_radius_px);
            const QPointF outer(
                center_px.x() + std::cos(angle) * outer_radius_px,
                center_px.y() + std::sin(angle) * outer_radius_px);
            const bool active_edge = detected &&
                (boundary == active_sector ||
                 boundary == ((active_sector + 1) % 3));
            // Permanently show all three 120-degree dividers. The primary
            // 150 m section is solid; only the preparation section beyond it
            // is dashed.
            p.setPen(QPen(active_edge ? QColor(255, 196, 64, 240)
                                     : QColor(226, 232, 240, 205),
                          active_edge ? 2.2 : 1.5, Qt::SolidLine,
                          Qt::RoundCap));
            p.drawLine(QPointF(center_px), inner);
            p.setPen(QPen(active_edge ? QColor(255, 196, 64, 240)
                                     : QColor(226, 232, 240, 175),
                          active_edge ? 2.2 : 1.2, Qt::DashLine,
                          Qt::RoundCap));
            p.drawLine(inner, outer);
          }
          const QStringList labels = {
              QStringLiteral("0–120°"), QStringLiteral("120–240°"),
              QStringLiteral("240–360°")};
          for (int sector = 0; sector < 3; ++sector) {
            const double angle =
                (60.0 + sector * 120.0 - 90.0) * M_PI / 180.0;
            const double label_r = outer_radius_px * 0.82;
            const QPointF pos(center_px.x() + std::cos(angle) * label_r,
                               center_px.y() + std::sin(angle) * label_r);
            p.setPen(sector == active_sector && detected
                         ? QColor(255, 224, 120)
                         : QColor(226, 232, 240, 220));
            p.drawText(QRectF(pos.x() - 40, pos.y() - 10, 80, 20),
                       Qt::AlignCenter, labels[sector]);
          }
        }

        crossbow_draw_range_rings(
            p, panel, osm_zoom_, selected_lat_deg_, center_px,
            controller_minimum_distance_m_,
            controller_boundary_half_m_);
        // Match the radar's center 0-10 m proximity area on the map.
        // targets_snapshot() already contains only packets retained by the
        // freshness watchdog, so the highlight clears with stale UAV data.
        bool osm_center_10m_detected = false;
        if (dji_detect_mgr_) {
          const auto proximity_targets = dji_detect_mgr_->targets_snapshot();
          for (const auto &target : proximity_targets) {
            if (!target_within_controller_count(target.device_id) ||
                target.whitelisted || !target.has_geo)
              continue;
            if (distance_m_approx(selected_lat_deg_, selected_lon_deg_,
                                  target.drone_lat, target.drone_lon) <= 10.0) {
              osm_center_10m_detected = true;
              break;
            }
          }
        }
        if (osm_center_10m_detected) {
          const double proximity_cos_lat = std::max(
              0.15, std::cos(selected_lat_deg_ * M_PI / 180.0));
          const double proximity_mpp =
              (40075016.0 * proximity_cos_lat) /
              (256.0 * std::pow(2.0, static_cast<double>(osm_zoom_)));
          const double radius_10m_px =
              10.0 / std::max(1e-9, proximity_mpp);
          p.setPen(QPen(QColor(134, 239, 172, 255), 2.8,
                        Qt::DashLine, Qt::RoundCap));
          p.setBrush(QColor(134, 239, 172, 165));
          p.drawEllipse(QPointF(center_px), radius_10m_px, radius_10m_px);
        }
        draw_crossbow_target_dots(panel, osm_zoom_,
                                  osm_center_px_x_, osm_center_px_y_);
      }
    } else {
      // No center chosen yet — show activation hint.
      sync_crossbow_ctrl_flags(false, false);
    }
  }

  if (perf_map_profile_enabled_) {
    const auto perf_now = std::chrono::steady_clock::now();
    map_overlay_draw_ms =
      std::chrono::duration<double, std::milli>(perf_now - overlay_draw_start_tp).count();
    const double map_ms =
        std::chrono::duration<double, std::milli>(perf_now - map_perf_start_tp).count();

    if (perf_map_window_count_ < (int)perf_map_window_ms_.size()) {
      perf_map_window_ms_[perf_map_window_count_++] = map_ms;
      perf_map_window_sum_ms_ += map_ms;
    } else {
      const double old = perf_map_window_ms_[perf_map_window_head_];
      perf_map_window_ms_[perf_map_window_head_] = map_ms;
      perf_map_window_head_ = (perf_map_window_head_ + 1) % (int)perf_map_window_ms_.size();
      perf_map_window_sum_ms_ += map_ms - old;
    }
    perf_map_window_max_ms_ = std::max(perf_map_window_max_ms_, map_ms);
    perf_map_tile_sum_ms_ += map_tile_fetch_ms;
    perf_map_bg_sum_ms_ += map_bg_compose_ms;
    perf_map_overlay_sum_ms_ += map_overlay_draw_ms;
    perf_map_tile_max_ms_ = std::max(perf_map_tile_max_ms_, map_tile_fetch_ms);
    perf_map_bg_max_ms_ = std::max(perf_map_bg_max_ms_, map_bg_compose_ms);
    perf_map_overlay_max_ms_ = std::max(perf_map_overlay_max_ms_, map_overlay_draw_ms);
    perf_map_window_frames_ += 1;

    if (perf_map_report_tp_ == std::chrono::steady_clock::time_point{}) {
      perf_map_report_tp_ = perf_now;
    }
    const auto dt_ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(perf_now - perf_map_report_tp_)
            .count();
    if (dt_ms >= 1000 && perf_map_window_count_ > 0) {
      const double avg_ms = perf_map_window_sum_ms_ / (double)perf_map_window_count_;

      std::array<double, 256> sorted = perf_map_window_ms_;
      std::sort(sorted.begin(), sorted.begin() + perf_map_window_count_);
      const int p95_idx = std::max(
          0, std::min(perf_map_window_count_ - 1, (int)std::ceil(perf_map_window_count_ * 0.95) - 1));
      const double p95_ms = sorted[p95_idx];
      const double fps = (double)perf_map_window_frames_ * 1000.0 / (double)dt_ms;
            const double tile_avg_ms = perf_map_tile_sum_ms_ / (double)perf_map_window_count_;
            const double bg_avg_ms = perf_map_bg_sum_ms_ / (double)perf_map_window_count_;
            const double overlay_avg_ms = perf_map_overlay_sum_ms_ / (double)perf_map_window_count_;

      fprintf(stderr,
              "[perf][map] fps=%.1f total(avg/p95/max)=%.2f/%.2f/%.2fms tile(avg/max)=%.2f/%.2fms bg(avg/max)=%.2f/%.2fms overlay(avg/max)=%.2f/%.2fms tiles_pending=%zu tile_cache=%zu\n",
              fps, avg_ms, p95_ms, perf_map_window_max_ms_,
              tile_avg_ms, perf_map_tile_max_ms_,
              bg_avg_ms, perf_map_bg_max_ms_,
              overlay_avg_ms, perf_map_overlay_max_ms_,
              tile_pending_.size(), tile_cache_.size());

      perf_map_report_tp_ = perf_now;
      perf_map_window_count_ = 0;
      perf_map_window_head_ = 0;
      perf_map_window_sum_ms_ = 0.0;
      perf_map_window_max_ms_ = 0.0;
      perf_map_tile_sum_ms_ = 0.0;
      perf_map_bg_sum_ms_ = 0.0;
      perf_map_overlay_sum_ms_ = 0.0;
      perf_map_tile_max_ms_ = 0.0;
      perf_map_bg_max_ms_ = 0.0;
      perf_map_overlay_max_ms_ = 0.0;
      perf_map_window_frames_ = 0;
    }
  }
}

#endif // MAPWIDGET_PATH_METHODS_INL_CONTEXT
