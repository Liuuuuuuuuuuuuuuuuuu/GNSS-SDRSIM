#ifndef MAIN_GUI_WIDGET_METHODS_INL_CONTEXT
// This .inl requires MapWidget declarations from main_gui.cpp include context.
// Parsed standalone by IDE diagnostics it emits false errors; leave this branch empty.
#else
void MapWidget::update_receiver_animation(std::chrono::steady_clock::time_point now,
                                          bool running_ui, bool *moved) {
  if (moved)
    *moved = false;

  double raw_lat = 0.0;
  double raw_lon = 0.0;
  const bool raw_valid = receiver_state_get(&raw_lat, &raw_lon) != 0;
  if (!raw_valid) {
    receiver_anim_valid_ = false;
    receiver_anim_last_tp_ = now;
    return;
  }

  auto wrap_lon = [](double lon) {
    while (lon < -180.0)
      lon += 360.0;
    while (lon >= 180.0)
      lon -= 360.0;
    return lon;
  };
  auto lon_delta = [&](double to_lon, double from_lon) {
    return wrap_lon(to_lon - from_lon);
  };

  if (!receiver_anim_valid_) {
    receiver_anim_valid_ = true;
    receiver_anim_lat_deg_ = raw_lat;
    receiver_anim_lon_deg_ = wrap_lon(raw_lon);
    receiver_anim_target_lat_deg_ = receiver_anim_lat_deg_;
    receiver_anim_target_lon_deg_ = receiver_anim_lon_deg_;
    receiver_anim_last_tp_ = now;
    if (moved)
      *moved = true;
    return;
  }

  const double target_lat_diff = std::fabs(raw_lat - receiver_anim_target_lat_deg_);
  const double target_lon_diff = std::fabs(lon_delta(raw_lon, receiver_anim_target_lon_deg_));
  if (target_lat_diff > 1e-9 || target_lon_diff > 1e-9) {
    receiver_anim_target_lat_deg_ = raw_lat;
    receiver_anim_target_lon_deg_ = wrap_lon(raw_lon);
  }

  double dt_sec =
      std::chrono::duration<double>(now - receiver_anim_last_tp_).count();
  if (dt_sec < 0.0)
    dt_sec = 0.0;
  if (dt_sec > 0.20)
    dt_sec = 0.20;
  receiver_anim_last_tp_ = now;

  const double prev_lat = receiver_anim_lat_deg_;
  const double prev_lon = receiver_anim_lon_deg_;

  if (!running_ui) {
    receiver_anim_lat_deg_ = receiver_anim_target_lat_deg_;
    receiver_anim_lon_deg_ = receiver_anim_target_lon_deg_;
  } else if (dt_sec > 0.0) {
    const double tau_sec = 0.15;  /* Reduced from 0.30s for faster UI responsiveness */
    double alpha = 1.0 - std::exp(-dt_sec / tau_sec);
    alpha = clamp_double(alpha, 0.0, 1.0);

    receiver_anim_lat_deg_ +=
        (receiver_anim_target_lat_deg_ - receiver_anim_lat_deg_) * alpha;
    receiver_anim_lon_deg_ = wrap_lon(
        receiver_anim_lon_deg_ +
        lon_delta(receiver_anim_target_lon_deg_, receiver_anim_lon_deg_) * alpha);

    const double remain_lat =
        std::fabs(receiver_anim_target_lat_deg_ - receiver_anim_lat_deg_);
    const double remain_lon = std::fabs(
        lon_delta(receiver_anim_target_lon_deg_, receiver_anim_lon_deg_));
    if (remain_lat < 1e-8 && remain_lon < 1e-8) {
      receiver_anim_lat_deg_ = receiver_anim_target_lat_deg_;
      receiver_anim_lon_deg_ = receiver_anim_target_lon_deg_;
    }
  }

  if (moved) {
    const double dlat = std::fabs(receiver_anim_lat_deg_ - prev_lat);
    const double dlon = std::fabs(lon_delta(receiver_anim_lon_deg_, prev_lon));
    *moved = (dlat > 1e-8 || dlon > 1e-8);
  }
}

void MapWidget::onTick() {
  static bool last_running_ui = false;
  static bool last_tx_active = false;
  if (!g_running.load()) {
    close();
    return;
  }

  if (!map_ready_signal_emitted_) {
    const bool panel_ready = osm_panel_rect_.width() > 64 && osm_panel_rect_.height() > 64;
    const size_t cached_tiles = tile_cache_.size();
    if (panel_ready && cached_tiles >= (size_t)map_ready_min_tiles_) {
      map_ready_signal_emitted_ = true;
      if (!map_ready_signal_path_.empty()) {
        std::ofstream ofs(map_ready_signal_path_, std::ios::out | std::ios::trunc);
        if (ofs.good()) {
          ofs << "tiles=" << cached_tiles << " pending=" << tile_pending_.size() << "\n";
          ofs.close();
        }
      }
    }
  }

  if (user_geo_focus_pending_ && !user_geo_focus_applied_ && user_geo_valid_ &&
      !user_map_interacted_ && map_ready_signal_emitted_) {
    osm_zoom_ = user_geo_focus_zoom_;
    osm_zoom_base_ = user_geo_focus_zoom_;
    osm_center_px_x_ = osm_lon_to_world_x(user_geo_lon_deg_, osm_zoom_);
    osm_center_px_y_ = osm_lat_to_world_y(user_geo_lat_deg_, osm_zoom_);
    normalize_osm_center();
    request_visible_tiles();
    notify_nfz_viewport_changed();
    osm_bg_needs_redraw_ = true;
    update(osm_panel_rect_);
    user_geo_focus_pending_ = false;
    user_geo_focus_applied_ = true;
  }

  bool tutorial_state_changed = tutorial_sync_control_panel_page(
      tutorial_overlay_visible_, tutorial_step_, &g_ctrl.show_detailed_ctrl);
  update_overlay_widget_visibility();

  bool llh_ready = false;
  int signal_mode = SIG_MODE_BDS;
  bool interference_mode = false;
  bool running_ui = false;
  int interference_selection = -1;
  {
    std::lock_guard<std::mutex> lk(g_ctrl_mtx);
    llh_ready = g_ctrl.llh_ready;
    signal_mode = (int)g_ctrl.signal_mode;
    interference_mode = g_ctrl.interference_mode;
    running_ui = g_ctrl.running_ui;
    interference_selection = g_ctrl.interference_selection;
  }

  // Controller lifetime is owned by an active GUI Crossbow session.
  if (running_ui && interference_selection == 2) {
    const qint64 now_ms = QDateTime::currentMSecsSinceEpoch();
    if (now_ms - controller_keepalive_last_ms_ >= 500) {
      send_esp32_controller_command(QByteArrayLiteral("CROSSBOW_ACTIVE"));
      if (has_selected_llh_) {
        send_esp32_controller_command(
            QStringLiteral("SET_CENTER,%1,%2")
                .arg(selected_lat_deg_, 0, 'f', 8)
                .arg(selected_lon_deg_, 0, 'f', 8)
                .toLatin1());
      }
      controller_keepalive_last_ms_ = now_ms;
    }
  }

  // Crossbow backend policy:
  // 100~25m => spoof guidance, and only when target follows spoof direction
  // and enters 10~15m does backend signal path switch to JAM.
  // UI selection stays in crossbow mode.
  if (running_ui && dji_detect_mgr_) {
    double receiver_lat = 0.0;
    double receiver_lon = 0.0;
    const bool receiver_valid =
        receiver_state_get(&receiver_lat, &receiver_lon) != 0;
    double nearest_hostile_m = -1.0;
    double nearest_speed_mps = -1.0;
    bool nearest_has_speed = false;
    const auto targets = dji_detect_mgr_->targets_snapshot();
    const qint64 demo_now_ms = QDateTime::currentMSecsSinceEpoch();
    if (interference_selection == 2 && crossbow_demo_shape_mode_ != 0 &&
        receiver_valid) {
      for (const auto &target : targets) {
        const QString id = target.device_id;
        if (id.isEmpty() || crossbow_demo_permanent_hidden_.contains(id))
          continue;
        if (crossbow_demo_temporary_hidden_.contains(id)) {
          if (demo_now_ms >= crossbow_demo_respawn_ms_.value(
                                 id, std::numeric_limits<qint64>::max())) {
            int start = id.size();
            while (start > 0 && id.at(start - 1).isDigit()) --start;
            bool number_ok = false;
            const int number = id.mid(start).toInt(&number_ok);
            if (number_ok)
              send_esp32_controller_command(
                  QStringLiteral("RESET_UAV,%1").arg(number).toLatin1());
            crossbow_demo_temporary_hidden_.remove(id);
            crossbow_demo_respawn_ms_.remove(id);
            crossbow_demo_deadline_ms_.remove(id);
          }
          continue;
        }
        if (!target.confirmed_dji || target.whitelisted || !target.has_geo)
          continue;
        const double demo_distance = distance_m_approx(
            receiver_lat, receiver_lon, target.drone_lat, target.drone_lon);
        if (demo_distance <= 150.0) {
          if (!crossbow_demo_deadline_ms_.contains(id)) {
            crossbow_demo_deadline_ms_[id] = demo_now_ms +
                QRandomGenerator::global()->bounded(20000, 35001);
          } else if (demo_now_ms >= crossbow_demo_deadline_ms_.value(id)) {
            crossbow_demo_deadline_ms_.remove(id);
            if (crossbow_demo_shape_mode_ == 1) {
              crossbow_demo_permanent_hidden_.insert(id);
            } else {
              crossbow_demo_temporary_hidden_.insert(id);
              crossbow_demo_respawn_ms_[id] = demo_now_ms +
                  QRandomGenerator::global()->bounded(10000, 20001);
            }
          }
        } else {
          crossbow_demo_deadline_ms_.remove(id);
        }
      }
    }
    for (const auto &t : targets) {
      if (!target_within_controller_count(t.device_id)) continue;
      if (!t.confirmed_dji || t.whitelisted) {
        continue;
      }
      double eval_distance_m = -1.0;
      if (t.has_geo && receiver_valid) {
        eval_distance_m = distance_m_approx(receiver_lat, receiver_lon,
                                            t.drone_lat, t.drone_lon);
      } else if (t.has_distance) {
        eval_distance_m = t.distance_m;
      }
      if (eval_distance_m < 0.0) {
        continue;
      }
      if (nearest_hostile_m < 0.0 || eval_distance_m < nearest_hostile_m) {
        nearest_hostile_m = eval_distance_m;
        nearest_speed_mps = t.speed_mps;
        nearest_has_speed = t.has_velocity;
      }
    }

    if (interference_selection == 2 && !crossbow_auto_jam_latched_) {
      if (nearest_hostile_m > 25.0 && nearest_hostile_m <= 100.0 &&
          !crossbow_spoof_zone_latched_) {
        crossbow_spoof_zone_latched_ = true;
      }
      if (nearest_hostile_m > 100.0 || nearest_hostile_m < 0.0) {
        crossbow_spoof_zone_latched_ = false;
      }

      const bool jam_ready = crossbow_spoof_following_;
      const bool in_jam_window = (nearest_hostile_m >= 10.0 && nearest_hostile_m <= 15.0);
      if (in_jam_window && jam_ready) {
        {
          std::lock_guard<std::mutex> lk(g_ctrl_mtx);
          if (g_ctrl.running_ui && g_ctrl.interference_selection == 2) {
            g_ctrl.crossbow_auto_jam_enabled = true;
            crossbow_auto_jam_latched_ = true;
            interference_mode = true;
          }
        }
        map_gui_push_alert(
            2,
            QString("Auto Detect & Countermeasure switched to JAM (target %.0fm)")
                .arg(nearest_hostile_m)
                .toUtf8()
                .constData());
        update();
      }
    }

    // Status hint while jamming: near-zero speed at close range may indicate landing.
    if ((interference_selection == 1 || crossbow_auto_jam_latched_) &&
        nearest_hostile_m >= 0.0 && nearest_hostile_m <= 25.0 &&
        nearest_has_speed && nearest_speed_mps >= 0.0 && nearest_speed_mps < 1.2 &&
        !crossbow_landing_hint_alerted_) {
      crossbow_landing_hint_alerted_ = true;
      map_gui_push_alert(1, "Target speed very low in JAM zone: possible forced landing");
    }
  }

  // Reset one-shot latch when runtime stops.
  if (!running_ui && crossbow_auto_jam_latched_) {
    std::lock_guard<std::mutex> lk(g_ctrl_mtx);
    g_ctrl.crossbow_auto_jam_enabled = false;
    crossbow_auto_jam_latched_ = false;
    crossbow_spoof_zone_latched_ = false;
    crossbow_landing_hint_alerted_ = false;
    crossbow_power_optimizer_.reset();
    crossbow_power_decision_ = PowerSectorDecision{};
    crossbow_power_last_tp_ = std::chrono::steady_clock::time_point{};
  }

  // Track crossbow START and reset spoof-following state.
  if (running_ui && interference_selection == 2 && crossbow_start_ms_ == 0) {
    // A new Crossbow session always starts with an empty capture/radar view.
    // Targets appear only after an external RID transmitter starts sending.
    if (dji_detect_mgr_) {
      dji_detect_mgr_->set_enabled(false);
      dji_detect_mgr_->clear_targets();
    }
    crossbow_power_optimizer_.reset();
    crossbow_power_decision_ = PowerSectorDecision{};
    crossbow_active_sector_ = 0;
    crossbow_sector_counts_ = {0, 0, 0};
    clear_crossbow_demo_session();
    crossbow_start_ms_ = QDateTime::currentMSecsSinceEpoch();
    // Crossbow runtime is centered on the user-selected OSM point at exactly
    // 1.00X relative zoom. In Crossbow, 1.00X is calibrated so the OSM scale
    // bar reads 100 m. The map is locked for the rest of this run.
    if (has_selected_llh_) {
      osm_zoom_ = crossbow_zoom_for_100m_scale(selected_lat_deg_);
      crossbow_selected_zoom_ = osm_zoom_;
      osm_zoom_base_ = osm_zoom_;
      osm_center_px_x_ = osm_lon_to_world_x(selected_lon_deg_, osm_zoom_);
      osm_center_px_y_ = osm_lat_to_world_y(selected_lat_deg_, osm_zoom_);
      normalize_osm_center();
      request_visible_tiles();
      osm_bg_needs_redraw_ = true;
      osm_bg_cache_valid_ = false;
      crossbow_auto_overview_done_ = true;
      update(osm_panel_rect_);
    }
    crossbow_spoof_following_ = false;
    crossbow_spoof_following_alerted_ = false;
    crossbow_beam_bearing_deg_ = crossbow_direction_locked_ ? crossbow_locked_bearing_deg_ : 0.0;
  }
  if (!running_ui) {
    crossbow_launch_location_pending_ = false;
    {
      std::lock_guard<std::mutex> lk(g_ctrl_mtx);
      g_ctrl.crossbow_auto_jam_enabled = false;
    }
    crossbow_start_ms_ = 0;
    crossbow_spoof_following_ = false;
    crossbow_spoof_following_alerted_ = false;
    crossbow_spoof_zone_latched_ = false;
    crossbow_landing_hint_alerted_ = false;
    crossbow_active_sector_ = 0;
    crossbow_sector_counts_ = {0, 0, 0};
    clear_crossbow_demo_session();
  }

  // Spoof-following detection:
  // After 5s of crossbow spoofing, check if any confirmed hostile target's
  // estimated heading points in the spoof-beam direction (±60°).
  const qint64 follow_grace_ms = 5000;
  if (running_ui && interference_selection == 2 && dji_detect_mgr_ &&
      crossbow_start_ms_ > 0 && crossbow_direction_locked_ &&
      !crossbow_spoof_following_) {
    const qint64 now_chk = QDateTime::currentMSecsSinceEpoch();
    if (now_chk - crossbow_start_ms_ >= follow_grace_ms) {
      const auto targets_chk = dji_detect_mgr_->targets_snapshot();
      for (const auto &t : targets_chk) {
        if (!t.confirmed_dji || t.whitelisted || !t.has_velocity) continue;
        double ang_diff = t.heading_deg - crossbow_beam_bearing_deg_;
        while (ang_diff >  180.0) ang_diff -= 360.0;
        while (ang_diff < -180.0) ang_diff += 360.0;
        if (std::fabs(ang_diff) <= 60.0) {
          crossbow_spoof_following_ = true;
          break;
        }
      }
      if (crossbow_spoof_following_ && !crossbow_spoof_following_alerted_) {
        crossbow_spoof_following_alerted_ = true;
        map_gui_push_alert(
            1,
            "Auto Detect & Countermeasure: target confirmed following spoof direction — JAM ready");
      }
    }
  }

  if (running_ui && tutorial_overlay_visible_) {
    tutorial_overlay_visible_ = false;
    tutorial_enabled_ = false;
    update_overlay_widget_visibility();
  }
  if (!llh_ready) {
    has_selected_llh_ = false;
    has_preview_segment_ = false;
    preview_confirm_in_progress_ = false;
    preview_polyline_.clear();
    plan_status_.clear();
  }

  if (running_ui != last_running_ui) {
    last_running_ui = running_ui;
    if (running_ui && interference_selection == 2) {
      launch_esp32_rid_controller(this);
    }
    if (!running_ui) {
      g_gui_reset_waterfall_req.fetch_add(1);
      if (dji_detect_mgr_)
        dji_detect_mgr_->clear_targets();
      // Keep the Crossbow gate closed after STOP. Late serial/UDP packets must
      // not recreate previous-session UAVs; TX_STATE,1 opens it next time.
      if (dji_detect_mgr_)
        dji_detect_mgr_->set_enabled(interference_selection != 2);
      controller_transmission_active_ = false;
      if (live_map_refresh_timer_)
        live_map_refresh_timer_->stop();
      crossbow_power_optimizer_.reset();
      crossbow_power_decision_ = PowerSectorDecision{};
      crossbow_active_sector_ = 0;
      crossbow_sector_counts_ = {0, 0, 0};
      {
        std::lock_guard<std::mutex> lk(g_ctrl_mtx);
        g_ctrl.llh_ready = false;
      }
      has_selected_llh_ = false;
      has_preview_segment_ = false;
      preview_polyline_.clear();
      {
        std::lock_guard<std::mutex> lk(g_path_seg_mtx);
        g_path_segments.clear();
      }
      close_esp32_rid_controller();
    }
    // Starting may change the viewport and therefore needs a new static map
    // composition. Stopping only clears dynamic overlays; preserve the last
    // valid OSM background to avoid a black loading frame.
    if (running_ui)
      osm_bg_needs_redraw_ = true;
    update(QRect(0, 0, width() / 2, height()));
  }

  bool tutorial_waveform_preview =
      tutorial_overlay_visible_ && !running_ui &&
      (tutorial_step_ >= 9 && tutorial_step_ <= 12);

  bool redraw = false;
  auto now = std::chrono::steady_clock::now();
  const int win_width = width();
  const int win_height = height();
  const QRect osm_rect(0, 0, win_width / 2, win_height);
  const QRect map_rect(win_width / 2, 0, win_width - win_width / 2,
                       win_height / 2);
  const QRect bottom_right_rect(win_width / 2, win_height / 2,
                                win_width - win_width / 2,
                                win_height - win_height / 2);
  bool receiver_moved = false;
  update_receiver_animation(now, running_ui, &receiver_moved);

    const bool smart_route_loading_anim =
      running_ui && has_preview_segment_ &&
      preview_mode_ == PATH_MODE_PLAN && !preview_plan_route_ready_;

  if (running_ui && receiver_anim_valid_ && receiver_moved &&
      now >= next_receiver_draw_tick_) {
    do {
      next_receiver_draw_tick_ += std::chrono::milliseconds(16);
    } while (next_receiver_draw_tick_ <= now);
    update(osm_rect);
    update(map_rect);
  }

  if (smart_route_loading_anim && now >= next_receiver_draw_tick_) {
    do {
      next_receiver_draw_tick_ += std::chrono::milliseconds(16);
    } while (next_receiver_draw_tick_ <= now);
    update(osm_rect);
  }

  const bool tx_active_now = g_tx_active.load();
  const bool crossbow_staging_panel = (interference_selection == 2 && running_ui);
  if (!running_ui) {
    last_tx_active = false;
  } else if (tx_active_now != last_tx_active) {
    last_tx_active = tx_active_now;
    update(osm_rect);
  }

  if (!map_panel_bootstrap_redraw_done_ && !map_rect.isEmpty()) {
    update(map_rect);
    map_panel_bootstrap_redraw_done_ = true;
  }

  bool time_dirty = false;
  if (now >= next_time_tick_) {
    do {
      next_time_tick_ += std::chrono::milliseconds(100);
    } while (next_time_tick_ <= now);
    build_time_info(&time_info_);
    redraw = true;
    time_dirty = true;
  }

  bool scene_dirty = false;
  if (now >= next_scene_tick_) {
    do {
      next_scene_tick_ += std::chrono::seconds(1);
    } while (next_scene_tick_ <= now);
    compute_sat_points(sats_, time_info_.bdt_week, time_info_.bdt_sow,
                       signal_mode);
    bool used_mixed_fallback = false;
    if (sats_.empty() && signal_mode != SIG_MODE_MIXED) {
      compute_sat_points(sats_, time_info_.bdt_week, time_info_.bdt_sow,
                         SIG_MODE_MIXED);
      used_mixed_fallback = !sats_.empty();
    }
    char buf[64];
    const QString sys_name =
        (signal_mode == SIG_MODE_GPS)
            ? tr_text("scene.sys_gps")
            : ((signal_mode == SIG_MODE_MIXED) ? tr_text("scene.sys_mixed")
                                               : tr_text("scene.sys_bds"));
    if (interference_mode)
      std::snprintf(buf, sizeof(buf), "%s",
                    tr_text("scene.jam_fmt").arg(sys_name).toUtf8().constData());
    else if (used_mixed_fallback)
      std::snprintf(buf, sizeof(buf), "%s",
                    tr_text("scene.sat_fallback_fmt")
                        .arg(sys_name)
                        .arg((int)sats_.size())
                        .toUtf8()
                        .constData());
    else
      std::snprintf(buf, sizeof(buf), "%s",
                    tr_text("scene.sat_fmt")
                        .arg(sys_name)
                        .arg((int)sats_.size())
                        .toUtf8()
                        .constData());
    stat_text_ = buf;
    // Update visible sat counts in g_ctrl so ch slider limit stays current
    {
      int ng = 0, nb = 0;
      for (const auto &sp : sats_) { if (sp.is_gps) ++ng; else ++nb; }
      std::lock_guard<std::mutex> lk(g_ctrl_mtx);
      g_ctrl.n_gps_sats = ng;
      g_ctrl.n_bds_sats = nb;
      // Clamp max_ch to new limit in case mode/sats changed
      int lim_n = (g_ctrl.signal_mode == SIG_MODE_GPS)  ? ng :
                  (g_ctrl.signal_mode == SIG_MODE_BDS)  ? nb :
                                                           ng + nb;
      int lim = (lim_n > 0) ? lim_n : 16;
      if (g_ctrl.max_ch > lim) g_ctrl.max_ch = lim;
    }
    redraw = true;
    scene_dirty = true;
  }

  bool spec_draw_tick = false;
  bool waterfall_dirty = false;
  pthread_mutex_lock(&g_gui_spectrum_mtx);
  uint64_t seq = g_gui_spectrum_seq;
  pthread_mutex_unlock(&g_gui_spectrum_mtx);
  if (seq != last_spec_seq_) {
    last_spec_seq_ = seq;
    spec_draw_tick = true;
    fetch_spectrum_snapshot(&spec_snap_);
    redraw = true;
  }

  if (g_gui_reset_waterfall_req.exchange(0) != 0) {
    wf_.image = QImage();
    wf_.width = 0;
    wf_.height = 0;
    waterfall_dirty = true;
    redraw = true;
  }

  if (spec_draw_tick) {
    update_waterfall_image();
    waterfall_dirty = true;
  }

  if (tutorial_state_changed) {
    redraw = true;
    update();
  } else {
    if (tutorial_overlay_visible_) {
      // Full-window refresh avoids clip-region artifacts when tutorial card moves.
      update();
    }

    if (scene_dirty) {
      update(map_rect);
    }

    if (crossbow_staging_panel) {
      if (time_dirty || scene_dirty || spec_draw_tick || waterfall_dirty) {
        update(bottom_right_rect);
      }
    }
    if (running_ui) {
      // OSM left-panel clock/label must keep refreshing even while the
      // Crossbow Live Capture staging panel replaces the bottom-right panel.
      static long long last_runtime_sec = -1;
      long long runtime_sec = 0;
      {
        std::lock_guard<std::mutex> lk(g_time_mtx);
        const auto &base_tp = g_tx_active.load() ? g_tx_start_tp : g_start_tp;
        runtime_sec = std::chrono::duration_cast<std::chrono::seconds>(
                          now - base_tp)
                          .count();
        if (runtime_sec < 0)
          runtime_sec = 0;
      }
      if (runtime_sec != last_runtime_sec) {
        last_runtime_sec = runtime_sec;
        update(osm_runtime_rect_);
      }
    } else if (!crossbow_staging_panel && time_dirty) {
      update(bottom_right_rect);
    }

    if (waterfall_dirty) {
      if (running_ui || tutorial_waveform_preview) {
        int panel_x = 0, panel_y = 0, panel_w = 0, panel_h = 0;
        get_rb_lq_panel_rect(win_width, win_height, &panel_x, &panel_y,
                             &panel_w, &panel_h, false);
        update(QRect(panel_x, panel_y, panel_w, panel_h));
        get_rb_lq_panel_rect(win_width, win_height, &panel_x, &panel_y,
                             &panel_w, &panel_h, true);
        update(QRect(panel_x, panel_y, panel_w, panel_h));
        get_rb_rq_panel_rect(win_width, win_height, &panel_x, &panel_y,
                             &panel_w, &panel_h, false);
        update(QRect(panel_x, panel_y, panel_w, panel_h));
        get_rb_rq_panel_rect(win_width, win_height, &panel_x, &panel_y,
                             &panel_w, &panel_h, true);
        update(QRect(panel_x, panel_y, panel_w, panel_h));
      }
    }

    if (redraw && !scene_dirty && !time_dirty && !spec_draw_tick &&
        !waterfall_dirty) {
      update();
    }
  }

  update_alert_overlay();
  refresh_tick_timer();
}

void MapWidget::draw_map_panel(QPainter &p, const QRect &map_rect) {
  if (map_rect.width() <= 0 || map_rect.height() <= 0)
    return;
  double raw_receiver_lat = 0.0;
  double raw_receiver_lon = 0.0;
  const bool raw_receiver_valid =
      receiver_state_get(&raw_receiver_lat, &raw_receiver_lon) != 0;
  const bool receiver_valid = receiver_anim_valid_ || raw_receiver_valid;
  const double receiver_lat = receiver_anim_valid_ ? receiver_anim_lat_deg_
                                                   : raw_receiver_lat;
  const double receiver_lon = receiver_anim_valid_ ? receiver_anim_lon_deg_
                                                   : raw_receiver_lon;

  if (map_panel_static_bg_.isNull() || map_panel_static_bg_size_ != map_rect.size()) {
    map_panel_static_bg_size_ = map_rect.size();
    map_panel_static_bg_ = QImage(map_panel_static_bg_size_, QImage::Format_RGB32);
    map_panel_static_bg_.fill(QColor("#0b1f36"));

    QPainter cache_p(&map_panel_static_bg_);
    cache_p.setRenderHint(QPainter::Antialiasing, false);

    QColor color_ocean_top("#15395d");
    QColor color_ocean_bottom("#0b1f36");
    QColor color_grid("#5f7ea0");
    QColor color_land("#8ac07a");

    QLinearGradient map_grad(QPointF(0.0, 0.0), QPointF(0.0, (double)map_rect.height()));
    map_grad.setColorAt(0.0, color_ocean_top);
    map_grad.setColorAt(1.0, color_ocean_bottom);
    cache_p.fillRect(QRect(QPoint(0, 0), map_rect.size()), map_grad);

    cache_p.setPen(QPen(color_grid, 1));
    for (int lon = -180; lon <= 180; lon += 30) {
      int x = lon_to_x((double)lon, map_rect.width());
      cache_p.drawLine(x, 0, x, map_rect.height() - 1);
    }
    for (int lat = -60; lat <= 60; lat += 30) {
      int y = lat_to_y((double)lat, map_rect.height());
      cache_p.drawLine(0, y, map_rect.width() - 1, y);
    }

    cache_p.setPen(QPen(color_land, 1));
    cache_p.setBrush(Qt::NoBrush);
    if (shp_ok_) {
      map_draw_shp_land(cache_p, shp_parts_, QRect(QPoint(0, 0), map_rect.size()));
    } else {
      map_draw_fallback_land(cache_p, QRect(QPoint(0, 0), map_rect.size()));
    }

    cache_p.setPen(QColor("#f7fbff"));
    map_draw_ticks(cache_p, QRect(QPoint(0, 0), map_rect.size()));
  }

  GuiControlState st;
  {
    std::lock_guard<std::mutex> lk(g_ctrl_mtx);
    st = g_ctrl;
  }

  p.drawImage(map_rect.topLeft(), map_panel_static_bg_);

  QColor color_border("#c6d4e6");

  // Crossbow radar must only appear after START is pressed, matching
  // spoof/jam behaviour (selecting the mode alone does nothing).
  const bool show_crossbow_radar = (st.interference_selection == 2 && st.running_ui);
  if (show_crossbow_radar) {
    const QRect radar_rect = map_rect.adjusted(8, 8, -8, -8);
    const QPoint c = radar_rect.center();
    const int r = std::max(
        36, std::min(radar_rect.width(), radar_rect.height()) / 2 - 7);

    QLinearGradient panel_grad(radar_rect.topLeft(), radar_rect.bottomLeft());
    panel_grad.setColorAt(0.0, QColor("#0c1d2f"));
    panel_grad.setColorAt(1.0, QColor("#071321"));
    p.setPen(Qt::NoPen);
    p.setBrush(panel_grad);
    p.drawRoundedRect(radar_rect, 10, 10);

    p.setRenderHint(QPainter::Antialiasing, true);

    // Use the Controller's configured radial range as the common scale shared
    // by the Controller preview, GUI radar, and OSM overview.
    const double square_half_m = std::max(10.0, controller_boundary_half_m_);
    const double circle_radius_m = 150.0;
    const double max_range_m = square_half_m;
    const double scale_px_per_m = (double)r / max_range_m;

    // Configured maximum center-distance boundary.
    {
      const int half_px = (int)std::llround(square_half_m * scale_px_per_m);
      p.setPen(QPen(QColor(255, 255, 255, 200), 2));
      p.setBrush(Qt::NoBrush);
      p.drawEllipse(c, half_px, half_px);
    }

    p.save();
    QFont ring_font = p.font();
    ring_font.setPointSize(std::max(8, ring_font.pointSize() - 1));
    ring_font.setBold(true);
    p.setFont(ring_font);
    struct RingSpec { double radius_m; QColor color; Qt::PenStyle style; bool labeled; };
    const RingSpec rings[] = {
        {10.0, QColor(150, 255, 170, 220), Qt::DotLine, true},
        {100.0, QColor(120, 175, 255, 220), Qt::DashLine, true},
        {circle_radius_m, QColor(64, 224, 208, 230), Qt::SolidLine, false},
        {controller_minimum_distance_m_, QColor(245, 158, 11, 230),
         Qt::DashLine, true},
        {max_range_m, QColor(255, 255, 255, 220), Qt::SolidLine, true},
    };
    for (const auto &ring : rings) {
      if (ring.radius_m <= 0.0 || ring.radius_m > max_range_m)
        continue;
      const double rr = ring.radius_m * scale_px_per_m;
      const int rp = (int)std::llround(std::max(3.0, rr));
      p.setPen(QPen(ring.color, 2, ring.style));
      p.setBrush(Qt::NoBrush);
      p.drawEllipse(c, rp, rp);
      if (ring.labeled) {
        const QPointF label_pos(c.x() + rr + 4.0, c.y() - 3.0);
        p.setPen(ring.color);
        p.drawText(label_pos, QStringLiteral("%1 m").arg((int)ring.radius_m));
      }
    }
    p.restore();

    // Center marker: yellow "x", matching the simulator's symbol="x" marker.
    {
      const int m = 6;
      p.setPen(QPen(QColor(255, 235, 59, 230), 2));
      p.drawLine(c.x() - m, c.y() - m, c.x() + m, c.y() + m);
      p.drawLine(c.x() - m, c.y() + m, c.x() + m, c.y() - m);
    }

    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::TextAntialiasing, true);

    if (dji_detect_mgr_) {
      const auto snap = dji_detect_mgr_->targets_snapshot();
      auto bearing_from_to_deg = [](double lat0, double lon0, double lat1, double lon1) {
        const double to_rad = M_PI / 180.0;
        const double to_deg = 180.0 / M_PI;
        const double phi1 = lat0 * to_rad;
        const double phi2 = lat1 * to_rad;
        const double dlon = (lon1 - lon0) * to_rad;
        const double y = std::sin(dlon) * std::cos(phi2);
        const double x = std::cos(phi1) * std::sin(phi2) -
                         std::sin(phi1) * std::cos(phi2) * std::cos(dlon);
        double brg = std::atan2(y, x) * to_deg;
        if (brg < 0.0) brg += 360.0;
        return brg;
      };

      struct RadarTarget {
        const DjiDetectTargetSnapshot *target = nullptr;
        double bearing_deg = 0.0;
        double distance_m = 0.0;
        long long age_ms = 0;
        QColor color;
        QPointF position;
      };
      std::vector<RadarTarget> radar_targets;
      std::vector<PowerSectorSample> sector_samples;
      bool center_10m_detected = false;
      const long long now_epoch_ms =
          (long long)std::chrono::duration_cast<std::chrono::milliseconds>(
              std::chrono::system_clock::now().time_since_epoch()).count();
      const long long render_epoch_ms = now_epoch_ms - 130;

      for (const auto &t : snap) {
        if (!target_within_controller_count(t.device_id)) {
          continue;
        }
        if (t.has_geo && !target_inside_controller_boundary(
                             t.drone_lat, t.drone_lon)) {
          continue;
        }
        double used_bearing = t.bearing_deg;
        double used_distance = t.distance_m;
        bool used_has_bearing = t.has_bearing;
        bool used_has_distance = t.has_distance;
        if (t.has_geo && receiver_valid) {
          double smooth_lat = t.drone_lat;
          double smooth_lon = t.drone_lon;
          if (t.geo_trajectory.size() >= 2) {
            for (size_t gi = 1; gi < t.geo_trajectory.size(); ++gi) {
              const auto &a = t.geo_trajectory[gi - 1];
              const auto &b = t.geo_trajectory[gi];
              if (render_epoch_ms < a.timestamp_ms ||
                  render_epoch_ms > b.timestamp_ms ||
                  b.timestamp_ms <= a.timestamp_ms)
                continue;
              const double f = std::clamp(
                  (double)(render_epoch_ms - a.timestamp_ms) /
                      (double)(b.timestamp_ms - a.timestamp_ms),
                  0.0, 1.0);
              smooth_lat = a.lat + (b.lat - a.lat) * f;
              double lon_step = b.lon - a.lon;
              while (lon_step > 180.0) lon_step -= 360.0;
              while (lon_step < -180.0) lon_step += 360.0;
              smooth_lon = wrap_lon_deg(a.lon + lon_step * f);
              break;
            }
          }
          used_distance = distance_m_approx(receiver_lat, receiver_lon,
                                            smooth_lat, smooth_lon);
          used_bearing = bearing_from_to_deg(receiver_lat, receiver_lon,
                                             smooth_lat, smooth_lon);
          used_has_bearing = std::isfinite(used_bearing);
          used_has_distance = std::isfinite(used_distance) && used_distance > 0.0;
        }

        const long long age_ms_raw = now_epoch_ms - (long long)t.last_seen_ms;
        const long long age_ms = std::max(0LL, std::min(2000LL, age_ms_raw));
        // Never forward-predict a target from speed/heading. Radar positions
        // come only from received measurements; geolocated RID targets use
        // interpolation strictly between two already received GPS fixes.

        if (t.whitelisted || !used_has_bearing || !used_has_distance || used_distance <= 0.0) {
          continue;
        }
        const bool drawable_target =
            (t.confirmed_dji || t.source == QStringLiteral("aoa-passive") ||
             t.source == QStringLiteral("bt-le-rid") ||
             t.source == QStringLiteral("ble-rid") ||
             t.source == QStringLiteral("esp32-rid") ||
             t.source == QStringLiteral("usrp-rid") ||
             t.source == QStringLiteral("wifi-nan-rid") ||
             t.source == QStringLiteral("wifi-rid"));
        if (!drawable_target) {
          continue;
        }

        const double norm = std::max(0.0, std::min(1.0, used_distance / max_range_m));
      const double rr = std::max(0.0, norm * r);
        const double ang = (used_bearing - 90.0) * M_PI / 180.0;
        const double x = c.x() + std::cos(ang) * rr;
        const double y = c.y() + std::sin(ang) * rr;

        const QColor point_color =
            (t.confirmed_dji || t.source == QStringLiteral("aoa-passive"))
                ? QColor(255, 85, 85, 230)
                : ((t.source == QStringLiteral("wifi-rid") ||
                    t.source == QStringLiteral("wifi-nan-rid") ||
                    t.source == QStringLiteral("esp32-rid") ||
                    t.source == QStringLiteral("usrp-rid"))
                       ? QColor(132, 204, 22, 220)
                       : QColor(56, 189, 248, 230));
        radar_targets.push_back(
            {&t, used_bearing, used_distance, age_ms, point_color, QPointF(x, y)});
        if (used_distance <= 10.0)
          center_10m_detected = true;
        // Targets from 150 m to the Controller maximum remain visible as
        // preparation/reference data, but only the primary <=150 m zone may
        // influence sector selection and signal direction.
        if (used_distance <= 150.0) {
          sector_samples.push_back(
              {t.device_id, used_bearing, used_distance,
               t.radial_velocity_mps});
        }
      }

      // Fixed 360-degree partition: [0,120), [120,240), [240,360).
      // Never rotate the sectors. The sector containing the most detected
      // UAVs lights up; keep the previous winner on ties to prevent flicker.
      crossbow_sector_counts_ = {0, 0, 0};
      for (const auto &sample : sector_samples) {
        double bearing = std::fmod(sample.bearing_deg + 360.0, 360.0);
        const int sector = std::min(2, (int)(bearing / 120.0));
        ++crossbow_sector_counts_[(size_t)sector];
      }
      int best_sector = std::clamp(crossbow_active_sector_, 0, 2);
      for (int sector = 0; sector < 3; ++sector) {
        if (crossbow_sector_counts_[(size_t)sector] >
            crossbow_sector_counts_[(size_t)best_sector])
          best_sector = sector;
      }
      crossbow_active_sector_ = best_sector;
      crossbow_power_decision_ = PowerSectorDecision{};
      crossbow_power_decision_.target_bearing_deg = 60.0 + 120.0 * best_sector;
      crossbow_power_decision_.eligible_count = (int)sector_samples.size();
      for (const auto &sample : sector_samples) {
        const double bearing = std::fmod(sample.bearing_deg + 360.0, 360.0);
        if (std::min(2, (int)(bearing / 120.0)) == best_sector)
          crossbow_power_decision_.uav_ids.push_back(sample.uav_id);
      }

      const double solid_radius_m = std::min(150.0, max_range_m);
      const double solid_radius_px = solid_radius_m / max_range_m * r;
      const bool sector_detected =
          crossbow_sector_counts_[(size_t)best_sector] > 0;
      if (sector_detected) {
        QPainterPath lit_sector;
        lit_sector.moveTo(c);
        for (int i = 0; i <= 64; ++i) {
          const double bearing = best_sector * 120.0 + 120.0 * i / 64.0;
          const double angle = (bearing - 90.0) * M_PI / 180.0;
          lit_sector.lineTo(c.x() + std::cos(angle) * solid_radius_px,
                            c.y() + std::sin(angle) * solid_radius_px);
        }
        lit_sector.closeSubpath();
        p.setPen(QPen(QColor(255, 196, 64, 235), 2.0));
        p.setBrush(QColor(255, 196, 64, 80));
        p.drawPath(lit_sector);
      }

      // Three fixed divider rays. Inside 150 m the active sector is a solid
      // area; from the 150 m circle to the outer boundary its radii continue
      // as segmented (dashed) lines.
      for (int boundary = 0; boundary < 3; ++boundary) {
        const double bearing = boundary * 120.0;
        const double angle = (bearing - 90.0) * M_PI / 180.0;
        const QPointF inner(c.x() + std::cos(angle) * solid_radius_px,
                            c.y() + std::sin(angle) * solid_radius_px);
        const QPointF outer(c.x() + std::cos(angle) * r,
                            c.y() + std::sin(angle) * r);
        const bool active_edge = sector_detected &&
            (boundary == best_sector || boundary == ((best_sector + 1) % 3));
        // Every 120-degree divider is permanent. Keep the primary 0-150 m
        // portion solid even when no UAV is present; detection only changes
        // its highlight colour.
        p.setPen(QPen(active_edge ? QColor(255, 196, 64, 240)
                                 : QColor(191, 219, 254, 210),
                      active_edge ? 2.2 : 1.5, Qt::SolidLine,
                      Qt::RoundCap));
        p.drawLine(QPointF(c), inner);
        p.setPen(QPen(active_edge ? QColor(255, 196, 64, 240)
                                 : QColor(148, 163, 184, 165),
                      active_edge ? 2.2 : 1.2, Qt::DashLine,
                      Qt::RoundCap));
        p.drawLine(inner, outer);
      }
      const QStringList sector_labels = {
          QStringLiteral("0–120°"), QStringLiteral("120–240°"),
          QStringLiteral("240–360°")};
      for (int sector = 0; sector < 3; ++sector) {
        const double mid = 60.0 + sector * 120.0;
        const double angle = (mid - 90.0) * M_PI / 180.0;
        const double label_r = r * 0.82;
        const QPointF label_pos(c.x() + std::cos(angle) * label_r,
                                 c.y() + std::sin(angle) * label_r);
        const QRectF label_box(label_pos.x() - 38.0, label_pos.y() - 10.0,
                               76.0, 20.0);
        p.setPen(sector == best_sector && sector_detected
                     ? QColor(255, 224, 120)
                     : QColor(191, 219, 254, 205));
        p.drawText(label_box, Qt::AlignCenter, sector_labels[sector]);
      }

      // Paint only the complete center 0-10 m disk like an active sector area. Keep this
      // above the yellow sector fill so proximity is unmistakably light green
      // rather than appearing as only a green circumference.
      if (center_10m_detected) {
        const double center_radius_px = 10.0 * scale_px_per_m;
        p.setPen(QPen(QColor(134, 239, 172, 255), 2.8,
                      Qt::DashLine, Qt::RoundCap));
        p.setBrush(QColor(134, 239, 172, 165));
        p.drawEllipse(QPointF(c), center_radius_px, center_radius_px);
      }

      auto selected_by_sector = [&](const QString &device_id) {
        return std::find(crossbow_power_decision_.uav_ids.begin(),
                         crossbow_power_decision_.uav_ids.end(), device_id) !=
               crossbow_power_decision_.uav_ids.end();
      };

      // Draw one persistent 30-point tail per UAV. Older segments and point
      // icons are dimmer, while the latest history approaches full opacity.
      for (const auto &rendered : radar_targets) {
        QPoint previous;
        bool have_previous = false;
        const auto &gps_track = rendered.target->geo_trajectory;
        if (receiver_valid && !gps_track.empty()) {
          for (size_t i = 0; i < gps_track.size(); ++i) {
            const auto &history = gps_track[i];
            if (history.timestamp_ms > render_epoch_ms) break;
            if (!std::isfinite(history.lat) || !std::isfinite(history.lon))
              continue;
            const double history_distance = distance_m_approx(
                receiver_lat, receiver_lon, history.lat, history.lon);
            const double history_bearing = bearing_from_to_deg(
                receiver_lat, receiver_lon, history.lat, history.lon);
            if (!std::isfinite(history_distance) || history_distance <= 0.0 ||
                history_distance > max_range_m)
              continue;
            const double history_r = history_distance / max_range_m * r;
            const double history_angle =
                (history_bearing - 90.0) * M_PI / 180.0;
            const QPoint point(
                c.x() + (int)std::llround(std::cos(history_angle) * history_r),
                c.y() + (int)std::llround(std::sin(history_angle) * history_r));
            const int alpha = 32 + (int)std::llround(
                178.0 * (i + 1) / std::max<size_t>(1, gps_track.size()));
            QColor trail_color = rendered.color;
            trail_color.setAlpha(alpha);
            if (have_previous) {
              p.setPen(QPen(trail_color, 1.5));
              p.setBrush(Qt::NoBrush);
              p.drawLine(previous, point);
            }
            p.setPen(Qt::NoPen);
            p.setBrush(trail_color);
            p.drawEllipse(point, 2, 2);
            previous = point;
            have_previous = true;
          }
        } else {
          // Non-GPS sources retain only their directly measured polar history;
          // no speed/heading prediction is applied.
          const auto &track = rendered.target->trajectory;
          for (size_t i = 0; i < track.size(); ++i) {
            const auto &history = track[i];
            if (history.timestamp_ms > render_epoch_ms) break;
            if (!std::isfinite(history.bearing_deg) ||
                !std::isfinite(history.distance_m) ||
                history.distance_m <= 0.0 || history.distance_m > max_range_m)
              continue;
            const double history_r = history.distance_m / max_range_m * r;
            const double history_angle =
                (history.bearing_deg - 90.0) * M_PI / 180.0;
          const QPoint point(
              c.x() + (int)std::llround(std::cos(history_angle) * history_r),
              c.y() + (int)std::llround(std::sin(history_angle) * history_r));
          const int alpha = 32 + (int)std::llround(
                178.0 * (i + 1) / std::max<size_t>(1, track.size()));
          QColor trail_color = rendered.color;
          trail_color.setAlpha(alpha);
          if (have_previous) {
            p.setPen(QPen(trail_color, 1.5));
            p.setBrush(Qt::NoBrush);
            p.drawLine(previous, point);
          }
          p.setPen(Qt::NoPen);
          p.setBrush(trail_color);
          p.drawEllipse(point, 2, 2);
          previous = point;
          have_previous = true;
          }
        }
        // Join the last genuine history sample to the same interpolated GPS
        // position used by the marker. This keeps the radar trail continuous
        // and prevents the trail endpoint from jumping ahead of the UAV dot.
        if (have_previous && previous != rendered.position) {
          QColor trail_color = rendered.color;
          trail_color.setAlpha(220);
          p.setPen(QPen(trail_color, 1.5, Qt::SolidLine,
                        Qt::RoundCap, Qt::RoundJoin));
          p.setBrush(Qt::NoBrush);
          p.drawLine(previous, rendered.position);
        }
      }

      for (const auto &rendered : radar_targets) {
        const auto &t = *rendered.target;
        const double x = rendered.position.x();
        const double y = rendered.position.y();
        if (selected_by_sector(t.device_id)) {
          p.setPen(QPen(QColor(255, 220, 96, 245), 2));
          p.setBrush(Qt::NoBrush);
          p.drawEllipse(rendered.position, 7, 7);
        }
        p.setPen(Qt::NoPen);
        p.setBrush(rendered.color);
        p.drawEllipse(rendered.position, 4, 4);

        if (t.confirmed_dji || t.source == QStringLiteral("wifi-rid") ||
            t.source == QStringLiteral("wifi-nan-rid") ||
            t.source == QStringLiteral("bt-le-rid") ||
            t.source == QStringLiteral("ble-rid") ||
            t.source == QStringLiteral("esp32-rid") ||
            t.source == QStringLiteral("usrp-rid")) {
          p.setPen(QColor(196, 255, 223, 210));
          QFont old_target_font = p.font();
          QFont target_font = old_target_font;
          target_font.setPointSize(std::max(8, old_target_font.pointSize() - 1));
          p.setFont(target_font);
          QString id_number;
          for (int id_pos = t.device_id.size() - 1; id_pos >= 0; --id_pos) {
            const QChar ch = t.device_id.at(id_pos);
            if (!ch.isDigit()) break;
            id_number.prepend(ch);
          }
          if (!id_number.isEmpty()) {
            p.drawText(x + 6, y - 6, id_number);
          }
          p.setFont(old_target_font);
        }
      }

      // True-scale central magnifier: the main radar remains proportional to
      // Maximum, while this inset makes the 10 m circle readable for large
      // scenes such as an 800 m range.
      const double center_zoom_range_m = 25.0;
      const int inset_base = std::max(96, std::min(132, radar_rect.height() / 3));
      const int inset_limit = std::max(
          96, std::min(radar_rect.width() - 24, radar_rect.height() - 24));
      const int inset_size = std::min(
          inset_limit, static_cast<int>(std::lround(inset_base * 1.5)));
      const int inset_height = std::min(
          radar_rect.height() - 24,
          static_cast<int>(std::lround(inset_size * 1.25)));
      const QRect inset(radar_rect.x() + 12,
                        radar_rect.bottom() - inset_height - 12,
                        inset_size, inset_height);
      const QPoint inset_c = inset.center();
      const double inset_r = inset_size / 2.0 - 14.0;
      p.setPen(QPen(QColor(125, 211, 252, 210), 1.2));
      p.setBrush(QColor(4, 13, 25, 235));
      p.drawRoundedRect(inset, 7, 7);
      p.setBrush(Qt::NoBrush);
      p.setPen(QPen(QColor(71, 85, 105, 220), 1.0));
      p.drawEllipse(inset_c, (int)std::llround(inset_r),
                    (int)std::llround(inset_r));
      p.setPen(QPen(QColor(71, 85, 105, 220), 2));
      p.drawEllipse(inset_c, (int)std::llround(inset_r),
                    (int)std::llround(inset_r));
      // Fixed 120-degree angular grid matching the main Crossbow radar.
      for (int boundary = 0; boundary < 3; ++boundary) {
        const double angle = (boundary * 120.0 - 90.0) * M_PI / 180.0;
        const QPointF edge(inset_c.x() + std::cos(angle) * inset_r,
                           inset_c.y() + std::sin(angle) * inset_r);
        p.setPen(QPen(QColor(148, 163, 184, 175), 1.0, Qt::DashLine));
        p.drawLine(QPointF(inset_c), edge);
        const QPointF label(inset_c.x() + std::cos(angle) * (inset_r - 9.0),
                            inset_c.y() + std::sin(angle) * (inset_r - 9.0));
        p.setPen(QColor(191, 219, 254, 210));
        p.drawText(QRectF(label.x() - 13.0, label.y() - 8.0, 26.0, 16.0),
                   Qt::AlignCenter, QStringLiteral("%1°").arg(boundary * 120));
      }
      // The inset represents 0-25 m. Only its true-scale inner 0-10 m disk
      // lights up; the surrounding panel and 10-25 m annulus stay dark.
      const double inset_10m_r = inset_r * (10.0 / center_zoom_range_m);
      p.setPen(QPen(center_10m_detected ? QColor(134, 239, 172, 255)
                                       : QColor(150, 255, 170, 220), 2.0,
                    Qt::DashLine, Qt::RoundCap));
      if (center_10m_detected)
        p.setBrush(QColor(134, 239, 172, 165));
      else
        p.setBrush(Qt::NoBrush);
      p.drawEllipse(QPointF(inset_c), inset_10m_r, inset_10m_r);
      // Center cross and true-scale distance labels.
      p.setPen(QPen(QColor(255, 235, 59, 235), 1.8));
      p.drawLine(inset_c.x() - 4, inset_c.y() - 4,
                 inset_c.x() + 4, inset_c.y() + 4);
      p.drawLine(inset_c.x() - 4, inset_c.y() + 4,
                 inset_c.x() + 4, inset_c.y() - 4);
      p.setPen(QColor(200, 240, 255, 220));
      p.drawText(QRectF(inset_c.x() + 4.0,
                        inset_c.y() - inset_10m_r - 20.0,
                        inset_r - 8.0, 18.0),
                 Qt::AlignRight | Qt::AlignVCenter, QStringLiteral("10m"));
      p.drawText(QRectF(inset_c.x() + 4.0,
                        inset_c.y() + inset_r - 18.0,
                        inset_r - 8.0, 18.0),
                 Qt::AlignRight | Qt::AlignVCenter, QStringLiteral("25m"));
      p.setPen(QColor(125, 211, 252, 220));
      p.drawText(QRect(inset.x() + 5, inset.y() + 2, inset.width() - 10, 18),
                 Qt::AlignLeft | Qt::AlignVCenter,
                 QStringLiteral("CENTER 0–25 m"));
      for (const auto &rendered : radar_targets) {
        if (rendered.distance_m < 0.0 ||
            rendered.distance_m > center_zoom_range_m)
          continue;
        const double zoom_rr = rendered.distance_m / center_zoom_range_m * inset_r;
        const double zoom_angle = (rendered.bearing_deg - 90.0) * M_PI / 180.0;
        const QPoint zoom_point(
            inset_c.x() + (int)std::llround(std::cos(zoom_angle) * zoom_rr),
            inset_c.y() + (int)std::llround(std::sin(zoom_angle) * zoom_rr));
        p.setPen(Qt::NoPen);
        p.setBrush(rendered.color);
        p.drawEllipse(zoom_point, 3, 3);
      }
    }

    p.setPen(QColor("#8ab4f8"));
    QFont old_font = p.font();
    QFont title_font = old_font;
    title_font.setPointSize(std::max(10, old_font.pointSize() + 1));
    title_font.setBold(true);
    p.setFont(title_font);
    p.drawText(QRect(radar_rect.x() + 10, radar_rect.y() + 8,
                     radar_rect.width() - 20, 20),
               Qt::AlignLeft | Qt::AlignVCenter,
               QStringLiteral("Radar · Optimized 60° sector  %1/%2 UAV  %3°")
                   .arg(crossbow_power_decision_.uav_ids.size())
                   .arg(crossbow_power_decision_.eligible_count)
                   .arg((int)std::llround(
                       crossbow_power_decision_.target_bearing_deg)));
    p.setFont(old_font);
    p.setRenderHint(QPainter::Antialiasing, false);

    p.setPen(QPen(color_border, 1));
    p.setBrush(Qt::NoBrush);
    p.drawRoundedRect(map_rect.adjusted(0, 0, -1, -1), 10, 10);
    return;
  }

  map_draw_satellite_layer(p, map_rect, sats_, st, g_active_prn_mask, MAX_SAT,
                           receiver_valid, receiver_lat,
                           receiver_lon, ui_language_);

  p.setPen(QPen(color_border, 1));
  p.setBrush(Qt::NoBrush);
  p.drawRoundedRect(map_rect.adjusted(0, 0, -1, -1), 10, 10);
}
#endif // MAIN_GUI_WIDGET_METHODS_INL_CONTEXT
