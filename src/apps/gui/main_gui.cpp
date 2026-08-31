#include "main_gui.h"
#include "gui/layout/geometry/control_layout.h"
#include "gui/control/panel/control_logic.h"
#include "gui/core/state/control_state.h"
#include "gui/nfz/dji_nfz.h"
#include "gui/nfz/dji_detect.h"
#include "gui/rid/usrp_rid_controller.h"
#include "gui/rid/power_sector_optimizer.h"
#include "gui/geo/geo_io.h"
#include "gui/core/runtime/gui_screen_utils.h"
#include "gui/map/render/map_fallback_land.h"
#include "gui/map/overlay/map_overlay_utils.h"
#include "gui/map/overlay/map_hover_utils.h"
#include "gui/map/overlay/crossbow_overlay.h"
#include "gui/layout/panels/map_control_panel_utils.h"
#include "gui/layout/panels/map_monitor_panels_utils.h"
#include "gui/core/i18n/gui_i18n.h"
#include "gui/core/i18n/gui_font_manager.h"
#include "gui/core/runtime/gui_language_runtime_utils.h"
#include "gui/map/osm/map_osm_interaction_utils.h"
#include "gui/map/osm/map_osm_panel_utils.h"
#include "gui/map/render/map_render_utils.h"
#include "gui/map/render/map_sat_render_utils.h"
#include "gui/map/route/map_route_utils.h"
#include "gui/map/route/map_route_service.h"
#include "gui/map/search/map_search_utils.h"
#include "gui/map/search/map_search_ui_utils.h"
#include "gui/map/osm/map_tile_utils.h"
#include "gui/nfz/nfz_hit_test_utils.h"
#include "gui/geo/osm_projection.h"
#include "gui/path/path_builder.h"
#include "gui/path/path_model_utils.h"
#include "gui/map/osm/map_viewport_utils.h"
#include "gui/layout/geometry/quad_panel_layout.h"
#include "gui/core/runtime/rf_mode_utils.h"
#include "gui/core/state/signal_snapshot.h"
#include "gui/tutorial/interaction/tutorial_interaction_utils.h"
#include "gui/tutorial/overlay/tutorial_overlay_utils.h"
#include "gui/tutorial/flow/tutorial_flow_utils.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QCloseEvent>
#include <QConicalGradient>
#include <QColorDialog>
#include <QCursor>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFileInfo>
#include <QFont>
#include <QFormLayout>
#include <QGroupBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QImage>
#include <QIcon>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QLinearGradient>
#include <QListWidget>
#include <QListWidgetItem>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QMessageBox>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QUdpSocket>
#include <QPaintEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QProcess>
#include <QPushButton>
#include <QRandomGenerator>
#include <QRect>
#include <QScreen>
#include <QSignalBlocker>
#include <QScrollArea>
#include <QShortcut>
#include <QSlider>
#include <QSpinBox>
#include <QSet>
#include <QHash>
#include <QTabWidget>
#include <QThread>
#include <QTimer>
#include <QWheelEvent>
#include <QWindow>
#include <QWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <fstream>
#include <limits>
#include <mutex>
#include <memory>
#include <set>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

extern "C" int enqueue_path_file_name(const char *path);
extern "C" int delete_last_queued_path(char *removed, size_t removed_sz);

extern "C" {
#include "bdssim.h"
#include "channel.h"
#include "coord.h"
#include "globals.h"
#include "orbits.h"
#include "path.h"
}

namespace {

constexpr quint16 kControllerCenterUdpPort = 39002;
constexpr quint16 kControllerControlUdpPort = 39003;

void send_esp32_controller_command(const QByteArray &command) {
  QUdpSocket socket;
  socket.writeDatagram(command, QHostAddress::LocalHost,
                       kControllerControlUdpPort);
  socket.flush();
  socket.waitForBytesWritten(50);
}

void launch_esp32_rid_controller(QWidget *parent) {
  if (QProcess::execute(QStringLiteral("pgrep"),
                        {QStringLiteral("-f"),
                         QStringLiteral(
                             "python3 (app.py|/home/user/esp32_rid_controller/app.py)$")}) == 0) {
    send_esp32_controller_command(QByteArrayLiteral("SHOW"));
    return;
  }
  const QString controller_dir =
      QStringLiteral("/home/user/esp32_rid_controller");
  const QString launcher = controller_dir + QStringLiteral("/run.sh");
  bool started = false;
  if (QFileInfo(launcher).isExecutable()) {
    started = QProcess::startDetached(launcher, {}, controller_dir);
  } else {
    started = QProcess::startDetached(
        QStringLiteral("python3"),
        {controller_dir + QStringLiteral("/app.py")}, controller_dir);
  }
  if (!started) {
    QMessageBox::warning(
        parent, QStringLiteral("ESP32 RID Controller"),
        QStringLiteral("Unable to start /home/user/esp32_rid_controller/app.py"));
  }
}

void close_esp32_rid_controller() {
  send_esp32_controller_command(QByteArrayLiteral("CLOSE"));
}

struct ControlElementAppearanceOverride {
  bool enabled = false;
  double master_scale = -1.0;
  double caption_scale = -1.0;
  double switch_scale = -1.0;
  double value_scale = -1.0;
  QColor accent_color;
  QColor border_color;
  QColor text_color;
  QColor dim_text_color;
};

static void apply_element_appearance_override(
    MapControlPanelInput *in, const ControlElementAppearanceOverride &ov) {
  if (!in || !ov.enabled) {
    return;
  }
  if (ov.master_scale > 0.0)
    in->control_text_scale = ov.master_scale;
  if (ov.caption_scale > 0.0)
    in->caption_text_scale = ov.caption_scale;
  if (ov.switch_scale > 0.0)
    in->switch_option_text_scale = ov.switch_scale;
  if (ov.value_scale > 0.0)
    in->value_text_scale = ov.value_scale;
  if (ov.accent_color.isValid())
    in->accent_color = ov.accent_color;
  if (ov.border_color.isValid())
    in->border_color = ov.border_color;
  if (ov.text_color.isValid())
    in->text_color = ov.text_color;
  if (ov.dim_text_color.isValid())
    in->dim_text_color = ov.dim_text_color;
}

class ControlPagePreviewWidget final : public QWidget {
public:
  enum class PreviewMode {
    ControlPage,
    Waveform,
  };

  explicit ControlPagePreviewWidget(QWidget *parent = nullptr) : QWidget(parent) {
    setMinimumSize(980, 520);
    setMouseTracking(true);
  }

  std::function<MapControlPanelInput()> build_input;
  std::function<MapMonitorPanelsInput()> build_monitor_input;
  std::function<const ControlElementAppearanceOverride *()>
      build_element_appearance_overrides;
  std::function<void(ControlLayoutElementId)> on_select;
  ControlLayoutElementId selected_element = CTRL_LAYOUT_ELEMENT_NONE;
  PreviewMode preview_mode = PreviewMode::ControlPage;

  QSize sizeHint() const override { return QSize(980, 520); }

  int layout_width() const { return std::max(1, width() * 2); }
  int layout_height() const { return std::max(1, height() * 2); }

  QRect map_layout_rect_to_widget(const Rect &r) const {
    return QRect(r.x - width(), r.y - height(), r.w, r.h);
  }

  QPoint map_widget_pos_to_layout(const QPoint &pt) const {
    return QPoint(pt.x() + width(), pt.y() + height());
  }

protected:
  void paintEvent(QPaintEvent *event) override {
    QWidget::paintEvent(event);
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.fillRect(rect(), QColor("#040b14"));
    if (preview_mode == PreviewMode::Waveform) {
      if (!build_monitor_input) {
        return;
      }
      const MapMonitorPanelsInput mon_in = build_monitor_input();
      painter.save();
      painter.translate(-width(), -height());
      map_draw_spectrum_panel(painter, layout_width(), layout_height(), mon_in);
      map_draw_waterfall_panel(painter, layout_width(), layout_height(), mon_in);
      map_draw_time_panel(painter, layout_width(), layout_height(), mon_in);
      map_draw_constellation_panel(painter, layout_width(), layout_height(), mon_in);
      painter.restore();
      return;
    }

    if (!build_input) {
      return;
    }

    const MapControlPanelInput in = build_input();
    painter.save();
    // Render using a virtual 2x canvas then translate so control panel fills preview.
    painter.translate(-width(), -height());
    map_draw_control_panel(painter, layout_width(), layout_height(), in);
    painter.restore();

    const ControlElementAppearanceOverride *element_overrides =
        build_element_appearance_overrides ? build_element_appearance_overrides()
                                           : nullptr;
    if (element_overrides) {
      ControlLayout lo;
      compute_control_layout(layout_width(), layout_height(), &lo,
                             in.ctrl.show_detailed_ctrl,
                             in.ctrl.signal_mode != SIG_MODE_MIXED,
                             in.layout_overrides);
      for (int i = 0; i < CTRL_LAYOUT_ELEMENT_COUNT; ++i) {
        const ControlElementAppearanceOverride &ov = element_overrides[i];
        if (!ov.enabled) {
          continue;
        }
        const Rect *rr =
            control_layout_rect(&lo, (ControlLayoutElementId)i);
        if (!rr || rr->w <= 0 || rr->h <= 0) {
          continue;
        }
        MapControlPanelInput scoped_in = in;
        apply_element_appearance_override(&scoped_in, ov);
        painter.save();
        painter.setClipRect(map_layout_rect_to_widget(*rr));
        painter.translate(-width(), -height());
        map_draw_control_panel(painter, layout_width(), layout_height(), scoped_in);
        painter.restore();
      }
    }

    if (selected_element == CTRL_LAYOUT_ELEMENT_NONE) {
      return;
    }

    ControlLayout lo;
    compute_control_layout(layout_width(), layout_height(), &lo, in.ctrl.show_detailed_ctrl,
                           in.ctrl.signal_mode != SIG_MODE_MIXED,
                           in.layout_overrides);
    const Rect *selected_rect = control_layout_rect(&lo, selected_element);
    if (!selected_rect || selected_rect->w <= 0 || selected_rect->h <= 0) {
      return;
    }
  const QRect qr = map_layout_rect_to_widget(*selected_rect);
    painter.setPen(QPen(QColor("#ffe082"), 2.0, Qt::DashLine));
    painter.setBrush(Qt::NoBrush);
    painter.drawRoundedRect(qr.adjusted(-2, -2, 2, 2), 6, 6);

    const QString label = QString::fromUtf8(
        control_layout_element_debug_name(selected_element));
    QFont label_font = painter.font();
    label_font.setPointSize(std::max(9, label_font.pointSize()));
    label_font.setBold(true);
    painter.setFont(label_font);
    QFontMetrics fm(label_font);
    const int label_w = fm.horizontalAdvance(label) + 18;
    const int label_h = fm.height() + 8;
    int label_x = std::max(8, std::min(qr.x(), width() - label_w - 8));
    int label_y = qr.y() - label_h - 6;
    if (label_y < 8) {
      label_y = qr.y() + 6;
    }
    QRect label_rect(label_x, label_y, label_w, label_h);
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(18, 28, 44, 220));
    painter.drawRoundedRect(label_rect, 6, 6);
    painter.setPen(QColor("#ffe082"));
    painter.drawText(label_rect, Qt::AlignCenter, label);
  }

  void mousePressEvent(QMouseEvent *event) override {
    if (preview_mode == PreviewMode::Waveform) {
      QWidget::mousePressEvent(event);
      return;
    }

    if (event->button() == Qt::LeftButton && build_input) {
      const MapControlPanelInput in = build_input();
      ControlLayout lo;
      compute_control_layout(layout_width(), layout_height(), &lo,
                             in.ctrl.show_detailed_ctrl,
                             in.ctrl.signal_mode != SIG_MODE_MIXED,
                             in.layout_overrides);
      const QPoint layout_pt = map_widget_pos_to_layout(event->pos());
      selected_element =
          control_layout_hit_test(lo, layout_pt.x(), layout_pt.y());
      if (on_select) {
        on_select(selected_element);
      }
      update();
      event->accept();
      return;
    }
    QWidget::mousePressEvent(event);
  }
};

static bool has_loaded_navigation_data() {
  for (int prn = 0; prn < MAX_SAT; ++prn) {
    if (eph[prn].prn != 0) {
      return true;
    }
  }
  for (int prn = 0; prn < GPS_EPH_SLOTS; ++prn) {
    if (gps_eph[prn].prn != 0) {
      return true;
    }
  }
  return false;
}

#define MAIN_GUI_STATE_INL_CONTEXT 1
#include "main_gui_state.inl"
#undef MAIN_GUI_STATE_INL_CONTEXT

class MapWidget final : public QWidget {
public:
  MapWidget() {
    g_active_widget = this;
    setWindowTitle("GNSS-SDRSIM");

    // Prefer a user-provided GNSS logo if present in common project paths.
    const QStringList icon_candidates = {
        QStringLiteral("./assets/gnss-logo.png"),
        QStringLiteral("./assets/gnss.png"),
        QStringLiteral("./gnss-logo.png"),
        QStringLiteral("./gnss.png")};
    for (const QString &icon_path : icon_candidates) {
      if (QFileInfo::exists(icon_path)) {
        const QIcon app_icon(icon_path);
        if (!app_icon.isNull()) {
          setWindowIcon(app_icon);
          break;
        }
      }
    }

    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    setMinimumSize(1024, 768);

    controller_center_udp_ = new QUdpSocket(this);
    if (controller_center_udp_->bind(QHostAddress::LocalHost,
                                     kControllerCenterUdpPort,
                                     QUdpSocket::ShareAddress |
                                         QUdpSocket::ReuseAddressHint)) {
      connect(controller_center_udp_, &QUdpSocket::readyRead, this, [this]() {
        while (controller_center_udp_->hasPendingDatagrams()) {
          QByteArray datagram;
          datagram.resize(
              static_cast<int>(controller_center_udp_->pendingDatagramSize()));
          controller_center_udp_->readDatagram(datagram.data(), datagram.size());
          if (datagram.trimmed().startsWith(QByteArrayLiteral("TX_STATE,"))) {
            const QList<QByteArray> state_fields = datagram.trimmed().split(',');
            if (state_fields.size() == 2 && dji_detect_mgr_) {
              const bool transmitting = state_fields[1].trimmed() == QByteArrayLiteral("1");
              controller_transmission_active_ = transmitting;
              dji_detect_mgr_->set_enabled(transmitting);
              if (live_map_refresh_timer_) {
                if (transmitting && !live_map_refresh_timer_->isActive())
                  live_map_refresh_timer_->start();
                else if (!transmitting)
                  live_map_refresh_timer_->stop();
              }
              update();
            }
            continue;
          }
          if (datagram.trimmed() == QByteArrayLiteral("CLEAR_TARGETS")) {
            if (dji_detect_mgr_)
              dji_detect_mgr_->clear_targets();
            update();
            continue;
          }
          if (datagram.trimmed() == QByteArrayLiteral("RESET_TRACKS")) {
            if (dji_detect_mgr_)
              dji_detect_mgr_->clear_target_trajectories();
            update();
            continue;
          }
          const QList<QByteArray> fields = datagram.trimmed().split(',');
          if ((fields.size() < 3 || fields.size() > 6) ||
              fields[0] != QByteArrayLiteral("CENTER"))
            continue;
          bool lat_ok = false;
          bool lon_ok = false;
          const double lat = fields[1].toDouble(&lat_ok);
          const double lon = fields[2].toDouble(&lon_ok);
          if (!lat_ok || !lon_ok || !std::isfinite(lat) ||
              !std::isfinite(lon) || lat < -90.0 || lat > 90.0 ||
              lon < -180.0 || lon > 180.0)
            continue;
          if (fields.size() >= 4) {
            bool boundary_ok = false;
            const double boundary_half_m = fields[3].toDouble(&boundary_ok);
            if (boundary_ok && std::isfinite(boundary_half_m) &&
                boundary_half_m >= 10.0 && boundary_half_m <= 10000.0) {
              if (std::abs(controller_boundary_half_m_ - boundary_half_m) > 0.05)
                crossbow_auto_overview_done_ = false;
              controller_boundary_half_m_ = boundary_half_m;
            }
          }
          if (fields.size() >= 5) {
            bool count_ok = false;
            const int uav_count = fields[4].toInt(&count_ok);
            if (count_ok && uav_count >= 1 && uav_count <= 20) {
              controller_uav_count_ = uav_count;
            }
          }
          if (fields.size() >= 6) {
            bool minimum_ok = false;
            const double minimum_m = fields[5].toDouble(&minimum_ok);
            if (minimum_ok && std::isfinite(minimum_m) && minimum_m >= 0.0 &&
                minimum_m < controller_boundary_half_m_) {
              if (std::abs(controller_minimum_distance_m_ - minimum_m) > 0.05)
                crossbow_auto_overview_done_ = false;
              controller_minimum_distance_m_ = minimum_m;
            }
          }

          controller_center_valid_ =
              !(std::abs(lat) < 1e-9 && std::abs(lon) < 1e-9);
          if (!controller_center_valid_)
            continue;
          bool crossbow_center_locked = false;
          bool crossbow_running = false;
          {
            std::lock_guard<std::mutex> lk(g_ctrl_mtx);
            crossbow_running =
                g_ctrl.running_ui && g_ctrl.interference_selection == 2;
            crossbow_center_locked =
                crossbow_running && has_selected_llh_;
          }
          if (crossbow_center_locked)
            continue;
          const bool center_changed =
              !has_selected_llh_ ||
              std::abs(selected_lat_deg_ - lat) > 1e-9 ||
              std::abs(selected_lon_deg_ - lon) > 1e-9;
          if (!center_changed)
            continue;

          if (crossbow_running)
            osm_zoom_ = crossbow_zoom_for_100m_scale(lat);
          set_selected_llh_direct(lat, lon, selected_h_m_, true, true);
          notify_nfz_viewport_changed();
          osm_bg_needs_redraw_ = true;
          update(osm_panel_rect_);
          fprintf(stderr, "[controller] CENTER applied to GUI: %.8f, %.8f\n",
                  lat, lon);
        }
      });
    } else {
      fprintf(stderr, "[controller] unable to bind CENTER UDP port %u\n",
              static_cast<unsigned>(kControllerCenterUdpPort));
    }

    {
      const char *perf_env = std::getenv("BDS_GUI_MAP_PERF");
      if (perf_env && perf_env[0] != '\0') {
        const char c0 = (char)std::tolower((unsigned char)perf_env[0]);
        perf_map_profile_enabled_ = !(c0 == '0' || c0 == 'n' || c0 == 'f' || c0 == 'o');
      }
      if (perf_map_profile_enabled_) {
        fprintf(stderr, "[perf][map] realtime map profiler enabled (BDS_GUI_MAP_PERF)\n");
      }

      const char *ready_path_env = std::getenv("GNSS_MAP_READY_FILE");
      if (ready_path_env && ready_path_env[0] != '\0') {
        map_ready_signal_path_ = ready_path_env;
        std::remove(map_ready_signal_path_.c_str());
      }
      const char *ready_tiles_env = std::getenv("GNSS_MAP_READY_MIN_TILES");
      if (ready_tiles_env && ready_tiles_env[0] != '\0') {
        const int parsed = std::atoi(ready_tiles_env);
        if (parsed >= 4 && parsed <= 200) {
          map_ready_min_tiles_ = parsed;
        }
      }
    }

    auto toggle_fullscreen = [this]() {
      if (isFullScreen()) {
        showNormal();
        if (windowHandle()) {
          windowHandle()->setScreen(windowHandle()->screen());
        }
      } else {
        showFullScreen();
      }
      raise();
      activateWindow();
    };

    auto exit_fullscreen = [this]() {
      if (isFullScreen()) {
        showNormal();
        raise();
        activateWindow();
      }
    };

    auto *fullscreen_shortcut =
        new QShortcut(QKeySequence(Qt::Key_F11), this);
    fullscreen_shortcut->setContext(Qt::ApplicationShortcut);
    connect(fullscreen_shortcut, &QShortcut::activated, this,
            toggle_fullscreen);

    auto *exit_fullscreen_shortcut =
        new QShortcut(QKeySequence(Qt::Key_Escape), this);
    exit_fullscreen_shortcut->setContext(Qt::ApplicationShortcut);
    connect(exit_fullscreen_shortcut, &QShortcut::activated, this,
            exit_fullscreen);

    shp_ok_ = load_land_shapefile("./ne_50m_land/ne_50m_land.shp", shp_parts_);
    build_time_info(&time_info_);
    fetch_spectrum_snapshot(&spec_snap_);
    wf_.width = 0;
    wf_.height = 0;
    stat_text_ = "Satellites: 0";

    // Prewarm adaptive path-cap profile at GUI startup so later checks are immediate.
    {
      std::lock_guard<std::mutex> lk(g_ctrl_mtx);
      (void)path_dynamic_segment_cap_m(g_ctrl.path_vmax_kmh / 3.6);
    }

    auto now = std::chrono::steady_clock::now();
    next_time_tick_ = now;
    next_scene_tick_ = now;
    tutorial_anim_start_tp_ = now;
    tutorial_anim_step_anchor_ = -1;
    receiver_anim_last_tp_ = now;
    next_receiver_draw_tick_ = now;

    timer_ = new QTimer(this);
    timer_->setTimerType(Qt::PreciseTimer);
    connect(timer_, &QTimer::timeout, this, [this]() { this->onTick(); });
    refresh_tick_timer();

    control_gear_click_timer_ = new QTimer(this);
    control_gear_click_timer_->setSingleShot(true);
    connect(control_gear_click_timer_, &QTimer::timeout, this, [this]() {
      if (control_gear_tap_count_ > 0 && control_gear_tap_count_ < 6) {
        open_control_style_dialog();
      }
      control_gear_tap_count_ = 0;
      control_gear_tap_last_tp_ = std::chrono::steady_clock::time_point{};
    });

    tile_net_ = new QNetworkAccessManager(this);
    tile_redraw_timer_ = new QTimer(this);
    tile_redraw_timer_->setSingleShot(true);
    tile_redraw_timer_->setInterval(100);
    connect(tile_redraw_timer_, &QTimer::timeout, this, [this]() {
      if (!osm_panel_rect_.isEmpty())
        update(osm_panel_rect_);
    });
    live_map_refresh_timer_ = new QTimer(this);
    live_map_refresh_timer_->setSingleShot(false);
    live_map_refresh_timer_->setTimerType(Qt::PreciseTimer);
    live_map_refresh_timer_->setInterval(100);
    connect(live_map_refresh_timer_, &QTimer::timeout, this, [this]() {
      update(osm_panel_rect_);
      update(right_bottom_region());
    });
    connect(tile_net_, &QNetworkAccessManager::finished, this,
            [this](QNetworkReply *reply) { this->onTileReply(reply); });

    route_net_ = new QNetworkAccessManager(this);
    route_service_ = std::make_unique<MapRouteService>(route_net_);
    connect(route_net_, &QNetworkAccessManager::finished, this,
            [this](QNetworkReply *reply) { this->onRouteReply(reply); });

    inline_editor_ = new QLineEdit(this);
    inline_editor_->hide();
    inline_editor_->setAlignment(Qt::AlignCenter);
    inline_editor_->setMaxLength(32);
    inline_editor_->setStyleSheet("QLineEdit {"
                                  "background:#0f1b2b;"
                                  "color:#f8fbff;"
                                  "border:1px solid #b9cadf;"
                                  "border-radius:3px;"
                                  "padding:0 2px;"
                                  "}");
    connect(inline_editor_, &QLineEdit::returnPressed, this,
            [this]() { this->commit_inline_edit(true); });
    connect(inline_editor_, &QLineEdit::editingFinished, this, [this]() {
      if (inline_editor_ && inline_editor_->isVisible())
        this->commit_inline_edit(true);
    });
    crossbow_distance_spin_ = new QDoubleSpinBox(this);
    crossbow_distance_spin_->setRange(0.1, 1000.0);
    crossbow_distance_spin_->setDecimals(1);
    crossbow_distance_spin_->setValue(20.0);
    crossbow_distance_spin_->setPrefix(QStringLiteral("DIST "));
    crossbow_distance_spin_->setSuffix(QStringLiteral(" km"));
    crossbow_distance_spin_->setAlignment(Qt::AlignCenter);
    crossbow_distance_spin_->setStyleSheet(
        "QDoubleSpinBox{background:#111827;color:#fde68a;border:1px solid #f59e0b;"
        "border-radius:6px;padding:2px 5px;font-weight:600;}"
        "QDoubleSpinBox::up-button,QDoubleSpinBox::down-button{width:14px;}");
    crossbow_distance_spin_->hide();
    connect(crossbow_distance_spin_,
            QOverload<double>::of(&QDoubleSpinBox::valueChanged), this,
            [this](double value) {
            crossbow_projection_distance_km_.store(value);
          });
    crossbow_nfz_composite_check_ = new QCheckBox(
        QString::fromUtf8("複合式應用（禁飛區）"), this);
    crossbow_nfz_composite_check_->setStyleSheet(
        "QCheckBox { color:#dbeafe; font-weight:600; spacing:6px; }"
        "QCheckBox::indicator { width:18px; height:18px; }");
    crossbow_nfz_composite_check_->hide();
    connect(crossbow_nfz_composite_check_, &QCheckBox::toggled, this,
            [this](bool checked) {
              crossbow_nfz_composite_enabled_.store(checked);
            });
    crossbow_sort_combo_ = new QComboBox(this);
    crossbow_sort_combo_->addItems({
        QStringLiteral("DIST"), QStringLiteral("UAV ID"), QStringLiteral("SSID"),
        QStringLiteral("TX MAC"), QStringLiteral("LATITUDE"),
        QStringLiteral("LONGITUDE"), QStringLiteral("SPEED"),
        QStringLiteral("RID CNT")});
    crossbow_sort_combo_->setCurrentIndex(0);
    crossbow_sort_combo_->setStyleSheet(
        "QComboBox{background:#0f1e32;color:#cbd5e1;border:1px solid #475569;"
        "border-radius:5px;padding:2px 8px;font-weight:600;}"
        "QComboBox QAbstractItemView{background:#0f1e32;color:#e2e8f0;"
        "selection-background-color:#164e63;}");
    crossbow_sort_combo_->hide();
    connect(crossbow_sort_combo_, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, [this](int index) {
              crossbow_stage_sort_mode_ = std::clamp(index, 0, 7);
              crossbow_stage_page_ = 0;
              update(right_bottom_region());
            });
    // --- 新增：初始化 DJI NFZ 管理器 ---
    dji_nfz_mgr_ = new DjiNfzManager(this, [this]() {
      this->osm_bg_needs_redraw_ = true;
      this->update(this->osm_panel_rect_);
    });

    // ======== 新增這兩行來預設開啟 NFZ ========
    dji_nfz_mgr_->set_enabled(true);

    dji_detect_mgr_ = new DjiDetectManager(this, [this](const DjiDetectStatus &st) {
      dji_detect_ui_detected_ = st.detected;
      dji_detect_ui_confidence_ = st.confidence;
      dji_detect_ui_model_ = st.model;
      dji_detect_ui_source_ = st.source;
      dji_detect_ui_target_count_ = st.target_count;
      {
        std::lock_guard<std::mutex> lk(g_ctrl_mtx);
        g_ctrl.crossbow_dji_detected = st.detected;
        g_ctrl.crossbow_dji_confidence = st.confidence;
      }
      // Coalesce high-rate multi-UAV packets into one display refresh. Data is
      // still ingested immediately; this demo profile paints at 10 Hz.
      if (controller_transmission_active_) {
        if (live_map_refresh_timer_ && !live_map_refresh_timer_->isActive())
          live_map_refresh_timer_->start();
      } else {
        update(osm_panel_rect_);
        update(right_bottom_region());
      }
    });

    // ESP32 RID TDMA Controller launcher. The external panel owns firmware
    // upload and the CONFIG/INIT/START/STOP serial protocol.
    usrp_rid_controller_ = new UsrpRidController(this);
    auto *usrp_rid_shortcut =
        new QShortcut(QKeySequence(QStringLiteral("Ctrl+U")), this);
    usrp_rid_shortcut->setContext(Qt::ApplicationShortcut);
    connect(usrp_rid_shortcut, &QShortcut::activated, this, [this]() {
      launch_esp32_rid_controller(this);
    });

    // 新增：設定啟動後 0.5 秒自動抓取當下視角的禁航區
    QTimer::singleShot(500, this,
                       [this]() { this->notify_nfz_viewport_changed(); });
    // ======== =========================== ========
    // =========================================================
    // --- 新增：Search Box 初始化與事件綁定 ---
    // =========================================================
    search_box_ = new QLineEdit(this);
    search_box_->setAttribute(Qt::WA_InputMethodEnabled, true);
    gui_runtime_apply_search_placeholder(search_box_, ui_language_);
    search_box_->setGeometry(10, 10, 240, 30);
    search_box_->setStyleSheet(
        "background-color: rgba(18, 28, 45, 240); color: #c4d2e4; border: 1px "
        "solid rgb(80, 120, 160); border-radius: 6px; padding: 2px 6px; font-size: "
        "14px;");

    search_results_list_ = new QListWidget(this);
    search_results_list_->setVisible(false);
    search_results_list_->setHorizontalScrollBarPolicy(
        Qt::ScrollBarAlwaysOff);
    search_results_list_->setSelectionMode(QAbstractItemView::SingleSelection);
    search_results_list_->setWordWrap(true);
    search_results_list_->setGeometry(10, 46, 360, 220);
    search_results_list_->setStyleSheet(
        "QListWidget {"
        " background-color: rgba(18, 28, 45, 250);"
        " color: #c4d2e4;"
        " border: 1px solid rgb(80, 120, 160);"
        " border-radius: 6px;"
        " font-size: 13px;"
        " padding: 4px;"
        "}"
        "QListWidget::item {"
        " padding: 5px 7px;"
        " border-radius: 4px;"
        "}"
        "QListWidget::item:selected {"
        " background: rgb(80, 120, 160);"
        " color: #c4d2e4;"
        "}");

      alert_overlay_ = new QLabel(this);
      alert_overlay_->hide();
      alert_overlay_->setWordWrap(true);
      alert_overlay_->setAlignment(Qt::AlignCenter);
      alert_overlay_->setAttribute(Qt::WA_TransparentForMouseEvents, true);
      alert_overlay_->setFocusPolicy(Qt::NoFocus);

    connect(search_results_list_, &QListWidget::itemClicked, this,
            [this](QListWidgetItem *item) {
              if (!item) return;
              apply_search_result_selection(item);
            });

    connect(search_results_list_, &QListWidget::itemActivated, this,
            [this](QListWidgetItem *item) {
              if (!item) return;
              apply_search_result_selection(item);
            });

    search_net_ = new QNetworkAccessManager(this);
    geo_net_ = new QNetworkAccessManager(this);
    search_suggest_timer_ = new QTimer(this);
    search_suggest_timer_->setSingleShot(true);
    search_suggest_timer_->setInterval(280);
    connect(search_suggest_timer_, &QTimer::timeout, this, [this]() {
      if (is_jam_map_locked())
        return;
      const QString query = pending_search_query_.trimmed();
      if (query.isEmpty())
        return;
      if (search_box_ && search_box_->text().trimmed() != query)
        return;
      issue_place_search(query, true);
    });

    {
      QNetworkRequest req(QUrl("https://ipapi.co/json/"));
      req.setRawHeader("User-Agent", "gnss-sim-map-gui/1.0");
      QNetworkReply *reply = geo_net_->get(req);
      connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        if (reply->error() == QNetworkReply::NoError) {
          const QByteArray body = reply->readAll();
          const QJsonDocument doc = QJsonDocument::fromJson(body);
          if (doc.isObject()) {
            const QJsonObject obj = doc.object();
            double lat = 0.0;
            double lon = 0.0;
            bool ok = false;

            if (obj.contains("latitude") && obj.contains("longitude")) {
              lat = obj.value("latitude").toDouble(0.0);
              lon = obj.value("longitude").toDouble(0.0);
              ok = true;
            } else if (obj.contains("lat") && obj.contains("lon")) {
              lat = obj.value("lat").toDouble(0.0);
              lon = obj.value("lon").toDouble(0.0);
              ok = true;
            }

            if (ok && lat >= -90.0 && lat <= 90.0 && lon >= -180.0 && lon <= 180.0) {
              user_geo_lat_deg_ = lat;
              user_geo_lon_deg_ = lon;
              user_geo_valid_ = true;
              user_geo_focus_pending_ = true;

              // Keep startup map stable at default Taiwan overview; avoid
              // asynchronous geolocation recenter that causes visible jumping.
              user_geo_bootstrap_done_ = true;
            }
          }
        }
        if (!user_geo_bootstrap_done_) {
          user_geo_bootstrap_done_ = true;
        }
        reply->deleteLater();
      });
    }

    connect(search_box_, &QLineEdit::returnPressed, this, [this]() {
      if (is_jam_map_locked()) {
        hide_search_results();
        search_box_->clearFocus();
        return;
      }

      if (search_results_list_ && search_results_list_->isVisible()) {
        QListWidgetItem *current =
            map_search_current_or_first(search_results_list_);
        if (current) {
          apply_search_result_selection(current);
          return;
        }
      }

      QString query = search_box_->text().trimmed();
      if (query.isEmpty())
        return;

      double coord_lat = 0.0;
      double coord_lon = 0.0;
      if (map_search_parse_coordinate_query(query, &coord_lat, &coord_lon)) {
        if (!show_search_return_) {
          pre_search_center_x_ = osm_center_px_x_;
          pre_search_center_y_ = osm_center_px_y_;
          pre_search_zoom_ = osm_zoom_;
        }
        osm_zoom_ = 17;
        show_search_return_ = true;
        set_selected_llh_direct(coord_lat, coord_lon, 0.0, true);
        hide_search_results();
        notify_nfz_viewport_changed();
        search_box_->clearFocus();
        return;
      }

      hide_search_results();
      if (!show_search_return_) {
        pre_search_center_x_ = osm_center_px_x_;
        pre_search_center_y_ = osm_center_px_y_;
        pre_search_zoom_ = osm_zoom_;
      }
      issue_place_search(query, false);
    });

    connect(search_box_, &QLineEdit::textEdited, this,
            [this](const QString &text) {
              if (is_jam_map_locked()) {
                hide_search_results();
                return;
              }
              pending_search_query_ = text;
              if (text.trimmed().isEmpty()) {
                hide_search_results();
                return;
              }
              if (search_suggest_timer_)
                search_suggest_timer_->start();
            });

    connect(search_net_, &QNetworkAccessManager::finished, this,
            [this](QNetworkReply *reply) {
              const int seq = reply->property("search_seq").toInt();
              if (seq != latest_search_seq_) {
                reply->deleteLater();
                return;
              }

              const bool from_suggest = reply->property("search_suggest").toBool();
              const QString query = reply->property("search_query").toString();
              if (from_suggest && search_box_ &&
                  search_box_->text().trimmed() != query.trimmed()) {
                reply->deleteLater();
                return;
              }

              if (reply->error() == QNetworkReply::NoError) {
                const QByteArray body = reply->readAll();
                const QJsonDocument doc = QJsonDocument::fromJson(body);
                if (doc.isArray()) {
                  show_search_results(doc.array(), query, from_suggest);
                }
              }

              if (!from_suggest && search_box_) {
                search_box_->setFocus();
              }
              reply->deleteLater();
            });
    // =========================================================

    gui_runtime_load_bundled_fonts();
    gui_font_set_zh_kai_enabled(font_zh_kai_);
    gui_runtime_apply_optional_times_fonts(font_times_bold_, font_times_italic_, font_times_bold_italic_);
    gui_runtime_apply_language_font(this, ui_language_);
  } // <== 這是 MapWidget 建構子的結尾

  bool get_default_spoof_llh(double *lat_deg, double *lon_deg,
                             double *h_m) const {
    if (!lat_deg || !lon_deg || !h_m) {
      return false;
    }
    if (is_crossbow_mode() && has_selected_llh_) {
      const int sector = std::clamp(crossbow_active_sector_, 0, 2);
      if (crossbow_nfz_composite_enabled_.load()) {
        if (!dji_nfz_mgr_ ||
            !nfz_find_nearest_l0_center_in_sector(
                dji_nfz_mgr_->get_zones(), selected_lat_deg_,
                selected_lon_deg_, sector, lat_deg, lon_deg)) {
          return false;
        }
        *h_m = 0.0;
        return true;
      }
      const double bearing_deg_out = 60.0 + 120.0 * sector;
      const double distance_m =
          std::max(100.0, crossbow_projection_distance_km_.load() * 1000.0);
      const double bearing_rad = bearing_deg_out * M_PI / 180.0;
      const double cos_lat = std::max(
          0.15, std::cos(selected_lat_deg_ * M_PI / 180.0));
      *lat_deg = selected_lat_deg_ +
                 distance_m * std::cos(bearing_rad) / 111320.0;
      *lon_deg = wrap_lon_deg(selected_lon_deg_ +
                 distance_m * std::sin(bearing_rad) /
                     (111320.0 * cos_lat));
      *h_m = 0.0;
      return true;
    }
    if (!dji_nfz_mgr_) {
      return false;
    }

    double ref_lat = 25.0330;
    double ref_lon = 121.5654;
    (void)receiver_state_get(&ref_lat, &ref_lon);
    double out_lat = 0.0;
    double out_lon = 0.0;
    if (!nfz_find_nearest_zone_center(dji_nfz_mgr_->get_zones(), ref_lat,
                                      ref_lon, &out_lat, &out_lon)) {
      return false;
    }

    *lat_deg = out_lat;
    *lon_deg = out_lon;
    *h_m = 0.0;
    return true;
  }

  void set_selected_llh_direct_public(double lat_deg, double lon_deg,
                                      double h_m) {
    if (QThread::currentThread() != this->thread()) {
      QMetaObject::invokeMethod(
          this,
          [this, lat_deg, lon_deg, h_m]() {
            this->set_selected_llh_direct_public(lat_deg, lon_deg, h_m);
          },
          Qt::QueuedConnection);
      return;
    }
    set_selected_llh_direct(lat_deg, lon_deg, h_m, false, false);
    notify_nfz_viewport_changed();
    update(osm_panel_rect_);
  }

  void set_selected_llh_centered_public(double lat_deg, double lon_deg,
                                        double h_m) {
    if (QThread::currentThread() != this->thread()) {
      QMetaObject::invokeMethod(
          this,
          [this, lat_deg, lon_deg, h_m]() {
            this->set_selected_llh_centered_public(lat_deg, lon_deg, h_m);
          },
          Qt::QueuedConnection);
      return;
    }
    set_selected_llh_direct(lat_deg, lon_deg, h_m, true, false);
    notify_nfz_viewport_changed();
    update(osm_panel_rect_);
  }

  void set_selected_altitude_public(double h_m) {
    if (QThread::currentThread() != this->thread()) {
      QMetaObject::invokeMethod(
          this,
          [this, h_m]() { this->set_selected_altitude_public(h_m); },
          Qt::QueuedConnection);
      return;
    }
    if (!has_selected_llh_) {
      return;
    }

    selected_h_m_ = h_m;
    {
      std::lock_guard<std::mutex> lk(g_llh_pick_mtx);
      g_llh_pick_lat_deg = selected_lat_deg_;
      g_llh_pick_lon_deg = selected_lon_deg_;
      g_llh_pick_h_m = selected_h_m_;
    }
    g_gui_llh_pick_req.fetch_add(1);
    update(osm_panel_rect_);
  }

  void reset_interaction_state_public() {
    if (QThread::currentThread() != this->thread()) {
      QMetaObject::invokeMethod(
          this,
          [this]() { this->reset_interaction_state_public(); },
          Qt::QueuedConnection);
      return;
    }

    has_selected_llh_ = false;
    selected_lat_deg_ = 0.0;
    selected_lon_deg_ = 0.0;
    selected_h_m_ = 0.0;
    has_preview_segment_ = false;
    preview_confirm_in_progress_ = false;
    preview_mode_ = PATH_MODE_PLAN;
    preview_start_lat_deg_ = 0.0;
    preview_start_lon_deg_ = 0.0;
    preview_end_lat_deg_ = 0.0;
    preview_end_lon_deg_ = 0.0;
    preview_polyline_.clear();
    preview_route_key_.clear();
    plan_status_.clear();
    if (route_service_)
      route_service_->clear();
    show_search_return_ = false;

    scale_ruler_enabled_ = false;
    scale_ruler_has_start_ = false;
    scale_ruler_has_end_ = false;
    scale_ruler_end_fixed_ = false;

    update(osm_panel_rect_);
    update(right_bottom_region());
  }

protected:
  void paintEvent(QPaintEvent *event) override;

  void resizeEvent(QResizeEvent *event) override;

  void mousePressEvent(QMouseEvent *event) override;

  void mouseDoubleClickEvent(QMouseEvent *event) override;

  void mouseMoveEvent(QMouseEvent *event) override;

  void leaveEvent(QEvent *event) override {
    if (tutorial_toggle_hovered_) {
      tutorial_toggle_hovered_ = false;
      if (!tutorial_toggle_rect_.isNull())
        update(tutorial_toggle_rect_.adjusted(-12, -12, 12, 12));
    }
    // 重置面板懸停狀態
    {
      std::lock_guard<std::mutex> lk(g_ctrl_mtx);
      if (g_ctrl.hover_lb_panel || g_ctrl.hover_rb_panel) {
        g_ctrl.hover_lb_panel = false;
        g_ctrl.hover_rb_panel = false;
        
        int win_width = width();
        int win_height = height();
        QRect bottom_right_rect(win_width / 2, win_height / 2,
                                win_width - win_width / 2,
                                win_height - win_height / 2);
        update(bottom_right_rect);
      }
    }
    
    QWidget::leaveEvent(event);
  }

  void mouseReleaseEvent(QMouseEvent *event) override;

  void wheelEvent(QWheelEvent *event) override;

  void keyPressEvent(QKeyEvent *event) override;

  void closeEvent(QCloseEvent *event) override;

  void begin_inline_edit(int field_id);
  void commit_inline_edit(bool apply);
  bool current_alert(QString *out_text, int *out_level) const;
  void update_alert_overlay();

private:
  QString tr_text(const char *key) const {
    return gui_runtime_text(ui_language_, key);
  }

  void update_overlay_widget_visibility();
  void layout_overlay_widgets(int win_width, int win_height);
  void hide_search_results();
  void show_search_results(const QJsonArray &arr, const QString &query,
                           bool from_suggest);
  QRect right_bottom_region() const;
  void apply_search_result_selection(QListWidgetItem *item);
  void issue_place_search(const QString &query, bool from_suggest);

  void request_visible_tiles() {
    if (QThread::currentThread() != this->thread()) {
      QMetaObject::invokeMethod(
          this, [this]() { this->request_visible_tiles(); },
          Qt::QueuedConnection);
      return;
    }
    if (!tile_net_)
      return;
    if (osm_panel_rect_.width() <= 0 || osm_panel_rect_.height() <= 0)
      return;

    MapTileRange range = map_tile_visible_range(
        osm_zoom_, osm_center_px_x_, osm_center_px_y_, osm_panel_rect_.width(),
        osm_panel_rect_.height());

    auto enqueue_range = [&](int tx0, int tx1, int ty0, int ty1) {
      for (int ty = ty0; ty <= ty1; ++ty) {
        if (ty < 0 || ty >= range.n)
          continue;
        for (int tx = tx0; tx <= tx1; ++tx) {
          int tx_wrap = map_tile_wrap_x(tx, range.n);
          QString key = map_tile_key(osm_zoom_, tx_wrap, ty, dark_map_mode_);
          if (tile_cache_.find(key) != tile_cache_.end())
            continue;
          if (tile_pending_.find(key) != tile_pending_.end())
            continue;

          tile_pending_.insert(key);
          QString url = map_tile_url(osm_zoom_, tx_wrap, ty, dark_map_mode_);
          QNetworkRequest req{QUrl(url)};
          req.setRawHeader("User-Agent", "gnss-sim-map-gui/1.0");
          QNetworkReply *reply = tile_net_->get(req);
          reply->setProperty("tile_key", key);
          reply->setProperty("tile_zoom", osm_zoom_);
          reply->setProperty("tile_x", tx_wrap);
          reply->setProperty("tile_y", ty);
          reply->setProperty("tile_fallback", false);
        }
      }
    };

    // Prioritize strictly visible tiles first for faster perceived fill.
    enqueue_range(range.tx0, range.tx1, range.ty0, range.ty1);

    // Warm one extra ring only when viewport is not tiny.
    const int panel_area = osm_panel_rect_.width() * osm_panel_rect_.height();
    if (panel_area >= 220000) {
      enqueue_range(range.tx0 - 1, range.tx1 + 1, range.ty0 - 1, range.ty1 + 1);
    }
  }

  void onTileReply(QNetworkReply *reply) {
    if (!reply)
      return;

    // ======== 替換開始：直接從標籤拿 key，不再解析 URL ========
    QString key = reply->property("tile_key").toString();
    // ======== 替換結束 =================================== ========
    bool tile_inserted = false;
    bool tile_loaded = false;

    if (!key.isEmpty()) {
      if (reply->error() == QNetworkReply::NoError) {
        QPixmap px;
        QByteArray bytes = reply->readAll();
        
        // 注意這裡：把原本的 loadFromData(bytes, "PNG") 
        // 改成 loadFromData(bytes)，讓 Qt 自動判斷是 JPG 還是 PNG
        if (px.loadFromData(bytes)) {
          map_tile_store_cache_item(&tile_cache_, &tile_cache_order_, key,
                                    std::move(px));
          tile_inserted = true;
          tile_loaded = true;
          osm_bg_needs_redraw_ = true;
        }
      }

      // Satellite tiles occasionally fail or return an invalid image. Retry
      // the same coordinate once using OpenStreetMap while retaining the
      // pending key, so the panel never becomes a permanent blank surface.
      if (!tile_loaded && !reply->property("tile_fallback").toBool()) {
        const int zoom = reply->property("tile_zoom").toInt();
        const int tx = reply->property("tile_x").toInt();
        const int ty = reply->property("tile_y").toInt();
        const QString fallback_url =
            QString("https://tile.openstreetmap.org/%1/%2/%3.png")
                .arg(zoom).arg(tx).arg(ty);
        QNetworkRequest fallback_request{QUrl(fallback_url)};
        fallback_request.setRawHeader("User-Agent", "gnss-sim-map-gui/1.0");
        QNetworkReply *fallback_reply = tile_net_->get(fallback_request);
        fallback_reply->setProperty("tile_key", key);
        fallback_reply->setProperty("tile_zoom", zoom);
        fallback_reply->setProperty("tile_x", tx);
        fallback_reply->setProperty("tile_y", ty);
        fallback_reply->setProperty("tile_fallback", true);
        reply->deleteLater();
        return;
      }
      tile_pending_.erase(key);
    }

    reply->deleteLater();
    request_visible_tiles();
    // Several visible tiles often complete in the same event-loop burst.
    // Recompose the cached background once per batch instead of once per tile.
    if (tile_inserted && tile_redraw_timer_ &&
        !tile_redraw_timer_->isActive())
      tile_redraw_timer_->start();
  }

  void set_selected_llh_from_point(const QPoint &pos) {
    double left = osm_center_px_x_ - (double)osm_panel_rect_.width() * 0.5;
    double top = osm_center_px_y_ - (double)osm_panel_rect_.height() * 0.5;
    double local_x = (double)(pos.x() - osm_panel_rect_.x());
    double local_y = (double)(pos.y() - osm_panel_rect_.y());
    double world_x = left + local_x;
    double world_y = top + local_y;

    selected_lat_deg_ = osm_world_y_to_lat(world_y, osm_zoom_);
    selected_lon_deg_ = osm_world_x_to_lon(world_x, osm_zoom_);
    selected_h_m_ = 0.0;
    has_selected_llh_ = true;
    // The scale shown for the newly selected Crossbow center starts here.
    // This prevents a stale startup base (for example zoom 7) from making a
    // normal zoom-17 map appear as 1024.00X.
    crossbow_selected_zoom_ = osm_zoom_;
    osm_zoom_base_ = osm_zoom_;

    receiver_state_set(selected_lat_deg_, selected_lon_deg_);

    {
      std::lock_guard<std::mutex> lk(g_ctrl_mtx);
      g_ctrl.llh_ready = true;
    }

    {
      std::lock_guard<std::mutex> lk(g_llh_pick_mtx);
      g_llh_pick_lat_deg = selected_lat_deg_;
      g_llh_pick_lon_deg = selected_lon_deg_;
      g_llh_pick_h_m = selected_h_m_;
    }
    g_gui_llh_pick_req.fetch_add(1);
  }

  bool panel_point_to_llh(const QPoint &pos, double *lat_deg,
                          double *lon_deg) const;
  void normalize_osm_center();
  bool fit_paths_into_view();
  void start_route_prefetch(double lat0, double lon0, double lat1,
                            double lon1, bool prioritize_latest = false);
  void onRouteReply(QNetworkReply *reply);
  bool get_current_plan_anchor(double *lat_deg, double *lon_deg);
  void set_preview_target(const QPoint &pos, int mode);
  void confirm_preview_segment();
  void try_undo_last_segment();
  bool lonlat_to_osm_screen(double lat_deg, double lon_deg, const QRect &panel,
                            QPoint *out) const;
  void draw_osm_panel(QPainter &p, const QRect &panel);

  void draw_tutorial_overlay(QPainter &p, int win_width, int win_height);

  void update_receiver_animation(std::chrono::steady_clock::time_point now,
                                 bool running_ui, bool *moved);



  void onTick();

  void refresh_tick_timer();

  void draw_map_panel(QPainter &p, const QRect &map_rect);

  void draw_control_panel(QPainter &p, int win_width, int win_height);
  bool request_crossbow_unlock_with_sudo_prompt();
  void on_control_gear_click();
  void open_control_style_dialog();
  void update_waterfall_image();
  void draw_spectrum_panel(QPainter &p, int win_width, int win_height);
  void draw_waterfall_panel(QPainter &p, int win_width, int win_height);
  void draw_time_panel(QPainter &p, int win_width, int win_height);
  void draw_constellation_panel(QPainter &p, int win_width, int win_height);

private:
  std::vector<std::vector<LonLat>> shp_parts_;
  bool shp_ok_ = false;
  std::vector<SatPoint> sats_;
  TimeInfo time_info_{};
  SpectrumSnapshot spec_snap_{};
  WaterfallState wf_{};
  QString stat_text_;
  QTimer *timer_ = nullptr;
  std::chrono::steady_clock::time_point next_time_tick_;
  std::chrono::steady_clock::time_point next_scene_tick_;
  bool perf_map_profile_enabled_ = false;
  std::chrono::steady_clock::time_point perf_map_report_tp_;
  std::array<double, 256> perf_map_window_ms_{};
  int perf_map_window_count_ = 0;
  int perf_map_window_head_ = 0;
  double perf_map_window_sum_ms_ = 0.0;
  double perf_map_window_max_ms_ = 0.0;
  double perf_map_tile_sum_ms_ = 0.0;
  double perf_map_bg_sum_ms_ = 0.0;
  double perf_map_overlay_sum_ms_ = 0.0;
  double perf_map_tile_max_ms_ = 0.0;
  double perf_map_bg_max_ms_ = 0.0;
  double perf_map_overlay_max_ms_ = 0.0;
  uint64_t perf_map_window_frames_ = 0;
  uint64_t last_spec_seq_ = 0;
  QImage map_panel_static_bg_;
  QSize map_panel_static_bg_size_;
  QNetworkAccessManager *tile_net_ = nullptr;
  QTimer *tile_redraw_timer_ = nullptr;
  QTimer *live_map_refresh_timer_ = nullptr;
  QNetworkAccessManager *route_net_ = nullptr;
  std::unique_ptr<MapRouteService> route_service_;
  std::unordered_map<QString, QPixmap> tile_cache_;
  std::vector<QString> tile_cache_order_;
  std::set<QString> tile_pending_;
    std::chrono::steady_clock::time_point last_route_prefetch_tp_{};
    double last_route_prefetch_end_lat_deg_ =
      std::numeric_limits<double>::quiet_NaN();
    double last_route_prefetch_end_lon_deg_ =
      std::numeric_limits<double>::quiet_NaN();
    int route_prefetch_min_interval_ms_ = 120;
    double route_prefetch_min_move_m_ = 35.0;
  QTimer *control_gear_click_timer_ = nullptr;
  QLineEdit *inline_editor_ = nullptr;
  int inline_edit_field_ = -1;
  QRect osm_panel_rect_;
  int osm_zoom_ = 7;
  int osm_zoom_base_ = 7;
  int crossbow_selected_zoom_ = 7;
  int map_wheel_delta_accum_ = 0;
  double osm_center_px_x_ = osm_lon_to_world_x(120.95, 7);
  double osm_center_px_y_ = osm_lat_to_world_y(23.75, 7);
  QImage osm_bg_cache_;
  QSize osm_bg_cache_size_;
  int osm_bg_cache_zoom_ = -1;
  double osm_bg_cache_center_px_x_ = -1.0;
  double osm_bg_cache_center_px_y_ = -1.0;
  bool osm_bg_cache_dark_map_mode_ = false;
  bool osm_bg_cache_valid_ = false;
  bool dragging_osm_ = false;
  bool drag_moved_osm_ = false;
  std::chrono::steady_clock::time_point last_tile_request_tp_{};
  std::chrono::steady_clock::time_point last_nfz_fetch_tp_{};
  int tile_request_throttle_ms_ = 120;
  int nfz_fetch_throttle_ms_ = 90;
  std::string map_ready_signal_path_;
  bool map_ready_signal_emitted_ = false;
  int map_ready_min_tiles_ = 18;
  int active_control_slider_ = -1;
  bool suppress_left_click_release_ = false;
  QPoint drag_last_pos_;
  bool has_selected_llh_ = false;
  double selected_lat_deg_ = 0.0;
  double selected_lon_deg_ = 0.0;
  double selected_h_m_ = 0.0;
  bool has_preview_segment_ = false;
  bool preview_confirm_in_progress_ = false;
  int preview_mode_ = PATH_MODE_PLAN;
  bool preview_plan_route_ready_ = false;
  double preview_start_lat_deg_ = 0.0;
  double preview_start_lon_deg_ = 0.0;
  double preview_end_lat_deg_ = 0.0;
  double preview_end_lon_deg_ = 0.0;
  std::vector<LonLat> preview_polyline_;
  QString preview_route_key_;
  QRect back_btn_rect_;
  std::string plan_status_;

  // --- 新增：DJI 禁航區管理器與狀態 ---
  DjiNfzManager *dji_nfz_mgr_ = nullptr;
  QRect nfz_btn_rect_;
  bool osm_bg_needs_redraw_ = false;

  // 輔助函式：通知 DJI NFZ 模組地圖視角改變了
  bool is_jam_map_locked() const {
    std::lock_guard<std::mutex> lk(g_ctrl_mtx);
    return g_ctrl.running_ui && g_ctrl.interference_selection == 2 &&
           !crossbow_launch_location_pending_;
  }

  bool is_map_center_locked() const {
    std::lock_guard<std::mutex> lk(g_ctrl_mtx);
    return g_ctrl.running_ui && g_ctrl.interference_selection == 2 &&
           !crossbow_launch_location_pending_;
  }

  void notify_nfz_viewport_changed() {
    if (!dji_nfz_mgr_ || !dji_nfz_mgr_->is_enabled() ||
        osm_panel_rect_.width() == 0)
      return;
    double left = osm_center_px_x_ - (double)osm_panel_rect_.width() * 0.5;
    double right = left + (double)osm_panel_rect_.width();
    double top = osm_center_px_y_ - (double)osm_panel_rect_.height() * 0.5;
    double bottom = top + (double)osm_panel_rect_.height();

    double lat_top = osm_world_y_to_lat(top, osm_zoom_);
    double lat_bot = osm_world_y_to_lat(bottom, osm_zoom_);
    double lon_left = osm_world_x_to_lon(left, osm_zoom_);
    double lon_right = osm_world_x_to_lon(right, osm_zoom_);

    dji_nfz_mgr_->trigger_fetch(lon_left, lon_right, lat_top, lat_bot,
                                osm_zoom_);
  }
  // =========================================================
  // --- 新增：搜尋功能與 Dark/Light 模式獨立變數 ---
  // =========================================================
  bool dark_map_mode_ = false;
  GuiLanguage ui_language_ = GuiLanguage::English;
  double control_text_scale_ = 1.0;          // Master = 100%
  double control_caption_scale_ = 0.75;      // Caption = 75%
  double control_switch_option_scale_ = 1.50; // Switch option = 150%
  double control_value_scale_ = 1.0;
  QColor control_accent_color_ = QColor("#00e5ff");
  QColor control_border_color_ = QColor("#b9cadf");
  QColor control_text_color_ = QColor("#f8fbff");
  QColor control_dim_text_color_ = QColor("#6b7b90");
  QColor wave_spectrum_color_ = QColor("#51a7ff");
  QColor wave_time_q_color_ = QColor("#51a7ff");
  QColor wave_time_i_color_ = QColor("#ef4444");
  QColor wave_constellation_color_ = QColor("#51a7ff");
  ControlElementAppearanceOverride
      control_element_appearance_overrides_[CTRL_LAYOUT_ELEMENT_COUNT]{};
  ControlLayoutOverrides control_layout_overrides_{};
  ControlSliderPartOverrides control_slider_part_overrides_{};
  QRect dark_mode_btn_rect_;
  QRect rid_controller_btn_rect_;
  QRect lang_btn_rect_;
  QRect control_gear_btn_rect_;
  int control_gear_tap_count_ = 0;
  std::chrono::steady_clock::time_point control_gear_tap_last_tp_{};
  bool nfz_diag_visible_ = false;
  bool font_times_bold_ = true;
  bool font_times_italic_ = true;
  bool font_times_bold_italic_ = true;
  bool font_zh_kai_ = false;

  QLineEdit *search_box_ = nullptr;
  QListWidget *search_results_list_ = nullptr;
  QNetworkAccessManager *search_net_ = nullptr;
  QNetworkAccessManager *geo_net_ = nullptr;
  QTimer *search_suggest_timer_ = nullptr;
  QString pending_search_query_;
  int search_seq_counter_ = 0;
  int latest_search_seq_ = 0;
  bool user_geo_valid_ = false;
  double user_geo_lat_deg_ = 0.0;
  double user_geo_lon_deg_ = 0.0;
  bool user_geo_bootstrap_done_ = false;
  bool user_geo_focus_pending_ = false;
  bool user_geo_focus_applied_ = false;
  int user_geo_focus_zoom_ = 12;
  bool user_map_interacted_ = false;
  bool show_search_return_ = false;
  double pre_search_center_x_ = 0.0;
  double pre_search_center_y_ = 0.0;
  int pre_search_zoom_ = 12;
  QRect search_return_btn_rect_;
  QRect osm_stop_btn_rect_;
  QRect osm_launch_btn_rect_;
  QRect controller_gear_btn_rect_;
  QRect crossbow_demo_shape_btn_rect_;
  qint64 controller_keepalive_last_ms_ = 0;
  struct CrossbowStageRowHit {
    QRect btn_rect;
    QString action_key;
    int action_kind = 0;
    bool currently_whitelisted = false;
  };
  std::vector<CrossbowStageRowHit> crossbow_whitelist_hit_rows_;
  QRect crossbow_whitelist_clear_btn_rect_;
  QRect crossbow_whitelist_unsync_btn_rect_;
  QRect crossbow_wifi_allow_apply_btn_rect_;
  QRect crossbow_blacklist_clear_btn_rect_;
  QRect crossbow_tab_original_rect_;
  QRect crossbow_tab_whitelist_rect_;
  QRect crossbow_tab_blacklist_rect_;
  QRect crossbow_tab_bridge_rect_;
  QRect crossbow_bridge_mode_checkbox_rect_;
  QRect crossbow_sort_btn_rect_;
  struct CrossbowColumnHit { QRect rect; int column = 0; };
  std::vector<CrossbowColumnHit> crossbow_column_hits_;
  std::array<bool, 8> crossbow_collapsed_columns_ = {
      false, false, false, false, false, false, false, false};
  QRect crossbow_page_prev_btn_rect_;
  QRect crossbow_page_next_btn_rect_;
  int crossbow_view_mode_ = 0; /* 0=original, 1=whitelist, 2=blacklist, 3=bridge */
  int crossbow_stage_sort_mode_ = 0; /* distance, UAV, SSID, MAC, lat, lon, speed, RID */
  int crossbow_stage_page_ = 0;
  int crossbow_stage_total_pages_ = 1;
  QRect osm_runtime_rect_;
  QRect osm_scale_bar_rect_;
  QRect osm_recenter_btn_rect_;
  std::vector<QRect> osm_status_badge_rects_;
  std::vector<QRect> osm_nfz_legend_row_rects_;
  bool scale_ruler_enabled_ = false;
  bool scale_ruler_has_start_ = false;
  double scale_ruler_start_lat_deg_ = 0.0;
  double scale_ruler_start_lon_deg_ = 0.0;
  bool scale_ruler_has_end_ = false;
  double scale_ruler_end_lat_deg_ = 0.0;
  double scale_ruler_end_lon_deg_ = 0.0;
  bool scale_ruler_end_fixed_ = false;
  std::array<bool, 4> nfz_layer_visible_ = {true, true, true, true};
  QRect tutorial_toggle_rect_;
  QRect tutorial_prev_btn_rect_;
  QRect tutorial_next_btn_rect_;
  QRect tutorial_close_btn_rect_;
  QRect tutorial_toc_btn_rects_[5];
  int tutorial_toc_btn_targets_[5] = {1, 3, 4, 5, 7};
  QRect tutorial_contents_btn_rect_;
  std::vector<QRectF> tutorial_callout_hit_boxes_;
  std::vector<QPointF> tutorial_callout_hit_anchors_;
  bool tutorial_has_glow_ = false;
  QPointF tutorial_glow_anchor_;
  int tutorial_glow_step_ = -1;
  std::chrono::steady_clock::time_point tutorial_glow_start_tp_;
  bool tutorial_toggle_hovered_ = false;
  QLabel *alert_overlay_ = nullptr;
  bool tutorial_enabled_ = false;       // default off
  bool tutorial_overlay_visible_ = false;
  int tutorial_step_ = 0;
  int tutorial_anim_step_anchor_ = -1;
  std::chrono::steady_clock::time_point tutorial_anim_start_tp_;
  int tutorial_spotlight_index_ = 0;
  int tutorial_text_page_ = 0;
  int tutorial_text_page_count_ = 1;
  int tutorial_text_page_anchor_step_ = -1;
  int tutorial_text_page_anchor_spotlight_ = -1;
  int hover_region_id_ = -1;
  bool hover_help_visible_ = false;
  QString hover_help_text_;
  QRect hover_help_anchor_rect_;
  bool map_panel_bootstrap_redraw_done_ = false;
  std::chrono::steady_clock::time_point hover_enter_tp_;
  bool receiver_anim_valid_ = false;
  double receiver_anim_lat_deg_ = 0.0;
  double receiver_anim_lon_deg_ = 0.0;
  double receiver_anim_target_lat_deg_ = 0.0;
  double receiver_anim_target_lon_deg_ = 0.0;
  std::chrono::steady_clock::time_point receiver_anim_last_tp_;
  std::chrono::steady_clock::time_point next_receiver_draw_tick_;

  // 獨立輔助函數：瞬間跳轉並釘上目標座標點
  void set_selected_llh_direct(double lat_deg, double lon_deg, double h_m = 0.0,
                               bool recenter_map = true, bool notify_pick = true) {
    selected_lat_deg_ = lat_deg;
    selected_lon_deg_ = lon_deg;
    selected_h_m_ = h_m;
    has_selected_llh_ = true;
    crossbow_selected_zoom_ = osm_zoom_;
    osm_zoom_base_ = osm_zoom_;
    receiver_state_set(selected_lat_deg_, selected_lon_deg_);

    {
      std::lock_guard<std::mutex> lk(g_ctrl_mtx);
      g_ctrl.llh_ready = true;
    }
    if (notify_pick) {
      {
        std::lock_guard<std::mutex> lk(g_llh_pick_mtx);
        g_llh_pick_lat_deg = selected_lat_deg_;
        g_llh_pick_lon_deg = selected_lon_deg_;
        g_llh_pick_h_m = selected_h_m_;
      }
      g_gui_llh_pick_req.fetch_add(1);
    }

    if (recenter_map) {
      osm_center_px_x_ = osm_lon_to_world_x(lon_deg, osm_zoom_);
      osm_center_px_y_ = osm_lat_to_world_y(lat_deg, osm_zoom_);
      normalize_osm_center();
      request_visible_tiles();
    }
  }
  // =========================================================
  // --- 新增：DJI 偵測管理器與 Crossbow 狀態機成員 ---
  // =========================================================
  DjiDetectManager *dji_detect_mgr_ = nullptr;
  UsrpRidController *usrp_rid_controller_ = nullptr;
  QDoubleSpinBox *crossbow_distance_spin_ = nullptr;
  QCheckBox *crossbow_nfz_composite_check_ = nullptr;
  QComboBox *crossbow_sort_combo_ = nullptr;
  std::atomic<double> crossbow_projection_distance_km_{20.0};
  std::atomic<bool> crossbow_nfz_composite_enabled_{false};
  QUdpSocket *controller_center_udp_ = nullptr;
  double controller_boundary_half_m_ = 400.0;
  double controller_minimum_distance_m_ = 100.0;
  bool controller_center_valid_ = false;
  int controller_uav_count_ = 0;
  bool controller_transmission_active_ = false;
  bool crossbow_launch_location_pending_ = false;
  int crossbow_demo_shape_mode_ = 0; /* 0=circle/off, 1=triangle/evict, 2=square/respawn */
  QHash<QString, qint64> crossbow_demo_deadline_ms_;
  QHash<QString, qint64> crossbow_demo_respawn_ms_;
  QSet<QString> crossbow_demo_permanent_hidden_;
  QSet<QString> crossbow_demo_temporary_hidden_;
  bool crossbow_osm_sector_visible_ = true;
  QRect osm_sector_btn_rect_;

  bool target_within_controller_count(const QString &device_id) const {
    if (crossbow_demo_permanent_hidden_.contains(device_id) ||
        crossbow_demo_temporary_hidden_.contains(device_id))
      return false;
    if (controller_uav_count_ <= 0)
      return true;
    int start = device_id.size();
    while (start > 0 && device_id.at(start - 1).isDigit())
      --start;
    if (start == device_id.size())
      return true;
    bool ok = false;
    const int number = device_id.mid(start).toInt(&ok);
    return !ok || (number >= 1 && number <= controller_uav_count_);
  }

  void clear_crossbow_demo_session() {
    crossbow_demo_deadline_ms_.clear();
    crossbow_demo_respawn_ms_.clear();
    crossbow_demo_permanent_hidden_.clear();
    crossbow_demo_temporary_hidden_.clear();
  }

  bool target_inside_controller_boundary(double lat_deg, double lon_deg) const {
    if (!has_selected_llh_ || !std::isfinite(lat_deg) ||
        !std::isfinite(lon_deg)) {
      return false;
    }
    const double north_m = (lat_deg - selected_lat_deg_) * 111320.0;
    double lon_delta = lon_deg - selected_lon_deg_;
    while (lon_delta > 180.0) lon_delta -= 360.0;
    while (lon_delta < -180.0) lon_delta += 360.0;
    const double cos_lat = std::max(
        0.15, std::cos(selected_lat_deg_ * M_PI / 180.0));
    const double east_m = lon_delta * 111320.0 * cos_lat;
    return std::hypot(east_m, north_m) <= controller_boundary_half_m_;
  }

  int crossbow_zoom_for_100m_scale(double lat_deg) const {
    // The scale bar targets about 120 px and chooses the largest 1/2/5 value
    // not exceeding that span. Aim for a 140 m raw span so its label is
    // reliably 100 m, then define that integer OSM zoom as Crossbow 1.00X.
    constexpr double kTargetMetersPerPixel = 140.0 / 120.0;
    const double cos_lat = std::max(
        0.15, std::cos(lat_deg * M_PI / 180.0));
    const double zoom_f = std::log2(
        (40075016.68557849 * cos_lat) /
        (256.0 * kTargetMetersPerPixel));
    return std::clamp((int)std::llround(zoom_f), 0, 20);
  }

  // Crossbow 自動干擾（spoofing/jamming）狀態機
  bool crossbow_auto_jam_latched_ = false;
  bool crossbow_spoof_zone_latched_ = false;
  bool crossbow_landing_hint_alerted_ = false;
  bool crossbow_spoof_following_ = false;
  bool crossbow_spoof_following_alerted_ = false;
  long long crossbow_start_ms_ = 0LL;
  bool crossbow_direction_locked_ = false;
  double crossbow_locked_bearing_deg_ = 0.0;
  double crossbow_beam_bearing_deg_ = 0.0;
  PowerSectorOptimizer crossbow_power_optimizer_{120.0, 90.0, 3.0};
  PowerSectorDecision crossbow_power_decision_;
  int crossbow_active_sector_ = 0;
  std::array<int, 3> crossbow_sector_counts_ = {0, 0, 0};
  std::chrono::steady_clock::time_point crossbow_power_last_tp_;
  double crossbow_auto_jam_trigger_m_ = 100.0;
  bool crossbow_cached_nfz_valid_ = false;
  bool crossbow_has_mouse_ = false;
  QPoint crossbow_mouse_pos_;
  bool crossbow_auto_overview_done_ = false;
  bool crossbow_far_fetch_done_ = false;
  double crossbow_cached_nfz_bearing_deg_ = 0.0;
  double crossbow_cached_nfz_lat_deg_ = 0.0;
  double crossbow_cached_nfz_lon_deg_ = 0.0;
  double crossbow_cached_nfz_dist_m_ = 0.0;
  std::chrono::steady_clock::time_point crossbow_oor_hold_until_tp_;
  double crossbow_oor_hold_dist_m_ = 0.0;

  // DJI 偵測 UI 緩衝狀態
  bool dji_detect_ui_detected_ = false;
  double dji_detect_ui_confidence_ = 0.0;
  QString dji_detect_ui_model_;
  QString dji_detect_ui_source_;
  int dji_detect_ui_target_count_ = 0;
  int last_interference_selection_ = -1;  // 用於偵測狀態模式切換

  // --- 輔助函式 ---
  bool is_crossbow_mode() const {
    std::lock_guard<std::mutex> lk(g_ctrl_mtx);
    return g_ctrl.interference_selection == 2;
  }

public:
  // --- 公開橋接方法（提供 C API 轉接） ---
  void set_dji_detect_status_public(int detected, double confidence) {
    if (dji_detect_mgr_) {
      dji_detect_mgr_->set_manual_override(true, detected != 0, confidence, "C API override");
    }
  }

  void set_dji_whitelist_csv_public(const QString &csv) {
    if (dji_detect_mgr_) {
      dji_detect_mgr_->set_whitelist_csv(csv);
    }
  }

  void* get_dji_detect_manager_public() {
    return dji_detect_mgr_;
  }
  // =========================================================

  // Crossbow 相關輔助方法（狀態機重設）
  void reset_crossbow_direction_state() {
    crossbow_has_mouse_ = false;
    crossbow_mouse_pos_ = QPoint();
    crossbow_auto_overview_done_ = false;
    crossbow_direction_locked_ = false;
    crossbow_locked_bearing_deg_ = 0.0;
    crossbow_cached_nfz_valid_ = false;
    crossbow_far_fetch_done_ = false;
    crossbow_oor_hold_dist_m_ = 0.0;
    crossbow_oor_hold_until_tp_ = std::chrono::steady_clock::time_point{};
  }

  void sync_crossbow_ctrl_flags(bool direction_confirmed, bool distance_ok) {
    std::lock_guard<std::mutex> lk(g_ctrl_mtx);
    g_ctrl.crossbow_direction_confirmed = direction_confirmed;
    g_ctrl.crossbow_distance_ok = distance_ok;
  }

  void sync_receiver_marker_to_selected_llh() {
    const double snapped_lon = wrap_lon_deg(selected_lon_deg_);
    const auto now = std::chrono::steady_clock::now();

    receiver_state_set(selected_lat_deg_, snapped_lon);

    receiver_anim_valid_ = true;
    receiver_anim_lat_deg_ = selected_lat_deg_;
    receiver_anim_lon_deg_ = snapped_lon;
    receiver_anim_target_lat_deg_ = selected_lat_deg_;
    receiver_anim_target_lon_deg_ = snapped_lon;
    receiver_anim_last_tp_ = now;
    next_receiver_draw_tick_ = now;
  }

  friend class MapWidgetInitMethods;
};

#define MAP_WIDGET_UI_METHODS_INL_CONTEXT 1
#include "gui/core/widget/map_widget_ui_methods.inl"
#undef MAP_WIDGET_UI_METHODS_INL_CONTEXT
#define MAP_WIDGET_TUTORIAL_METHODS_INL_CONTEXT 1
#include "gui/tutorial/widget/map_widget_tutorial_methods.inl"
#undef MAP_WIDGET_TUTORIAL_METHODS_INL_CONTEXT
#define MAP_WIDGET_CONTROL_METHODS_INL_CONTEXT 1
#include "gui/control/widget/map_widget_control_methods.inl"
#undef MAP_WIDGET_CONTROL_METHODS_INL_CONTEXT

#define MAIN_GUI_RENDER_EVENT_METHODS_INL_CONTEXT 1
#include "main_gui_render_event_methods.inl"
#undef MAIN_GUI_RENDER_EVENT_METHODS_INL_CONTEXT
#define MAIN_GUI_INPUT_EVENT_METHODS_INL_CONTEXT 1
#include "main_gui_input_event_methods.inl"
#undef MAIN_GUI_INPUT_EVENT_METHODS_INL_CONTEXT

#define MAPWIDGET_PATH_METHODS_INL_CONTEXT 1
#include "main_gui_path_methods.inl"
#undef MAPWIDGET_PATH_METHODS_INL_CONTEXT

#define MAIN_GUI_WIDGET_METHODS_INL_CONTEXT 1
#include "main_gui_widget_methods.inl"
#undef MAIN_GUI_WIDGET_METHODS_INL_CONTEXT

static void gui_thread_main() {
  int argc = 1;
  char app_name[] = "gnss";
  char *argv[] = {app_name, nullptr};

  QApplication app(argc, argv);
  app.setApplicationName(QStringLiteral("GNSS"));
  app.setApplicationDisplayName(QStringLiteral("GNSS"));
  QGuiApplication::setDesktopFileName(QStringLiteral("GNSS.desktop"));
  g_app = &app;

  MapWidget w;
  QScreen *target_screen = app.primaryScreen();
  const QList<QScreen *> screens = ordered_screens_left_to_right(app.screens());
  int requested = g_gui_screen_index.load();

  fprintf(stderr, "[gui] detected screens (ordered left-to-right):\n");
  for (int i = 0; i < screens.size(); ++i) {
    QScreen *screen = screens.at(i);
    const QRect geo = screen ? screen->availableGeometry() : QRect();
    const QString name = screen ? screen->name() : QString();
    const QByteArray name_bytes = name.toUtf8();
    fprintf(stderr, "[gui]   %d: %s  geom=%dx%d+%d+%d\n",
            i + 1,
            name_bytes.constData(),
            geo.width(), geo.height(), geo.x(), geo.y());
  }

  if (!screens.isEmpty() && requested > 0) {
    int idx = requested - 1;
    if (idx >= screens.size()) idx = screens.size() - 1;
    if (idx >= 0) target_screen = screens.at(idx);
  }

  if (target_screen) {
    QRect geo = target_screen->availableGeometry();
    int w_width = std::max(1024, (int)std::lround(geo.width() * 0.80));
    int w_height = std::max(768, (int)std::lround(geo.height() * 0.80));
    int x = geo.x() + (geo.width() - w_width) / 2;
    int y = geo.y() + (geo.height() - w_height) / 2;
    w.setGeometry(x, y, w_width, w_height);
  }
  w.showFullScreen();
  if (target_screen && w.windowHandle()) {
    w.windowHandle()->setScreen(target_screen);
    w.showFullScreen();
  }

  app.exec();

  g_active_widget = nullptr;
  g_app = nullptr;
  g_running.store(false);
}

} // namespace

#define MAIN_GUI_C_API_INL_CONTEXT 1
#include "main_gui_c_api.inl"
#undef MAIN_GUI_C_API_INL_CONTEXT
