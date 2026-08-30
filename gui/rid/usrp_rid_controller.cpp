#include "usrp_rid_controller.h"
#include "rid_rx.h"
#include "usrp_wrapper.h"
#include "usrp_wifi_rid_rx.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHostAddress>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QProcess>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
#include <QUdpSocket>
#include <QVBoxLayout>
#include <QTimer>

#include <algorithm>
#include <cmath>

namespace {

constexpr quint16 kRidUdpPort = 39001;
constexpr double kEarthRadiusM = 6371000.0;

double deg_to_rad(double value) { return value * M_PI / 180.0; }

void geometry(double observer_lat, double observer_lon, double target_lat,
              double target_lon, double *distance_m, double *bearing_deg) {
  const double lat1 = deg_to_rad(observer_lat);
  const double lat2 = deg_to_rad(target_lat);
  const double dlat = lat2 - lat1;
  const double dlon = deg_to_rad(target_lon - observer_lon);
  const double a = std::sin(dlat * 0.5) * std::sin(dlat * 0.5) +
                   std::cos(lat1) * std::cos(lat2) *
                       std::sin(dlon * 0.5) * std::sin(dlon * 0.5);
  *distance_m = kEarthRadiusM *
                (2.0 * std::atan2(std::sqrt(a), std::sqrt(std::max(0.0, 1.0 - a))));
  const double y = std::sin(dlon) * std::cos(lat2);
  const double x = std::cos(lat1) * std::sin(lat2) -
                   std::sin(lat1) * std::cos(lat2) * std::cos(dlon);
  *bearing_deg = std::fmod(std::atan2(y, x) * 180.0 / M_PI + 360.0, 360.0);
}

QString default_receiver_path() {
  const QString local = QStringLiteral("bin/usrp-rid-receiver");
  if (QFileInfo(local).isExecutable()) return local;
  return QStringLiteral("/home/user/rid_position_simulator/native_receiver/build/rid_usrp_receiver");
}

} // namespace

UsrpRidController::UsrpRidController(QObject *parent) : QObject(parent) {
  load_settings();
  process_ = new QProcess(this);
  process_->setProcessChannelMode(QProcess::SeparateChannels);
  connect(process_, &QProcess::readyReadStandardOutput, this,
          [this]() { consume_stdout(); });
  connect(process_, &QProcess::readyReadStandardError, this,
          [this]() { consume_stderr(); });
  connect(process_, &QProcess::started, this,
          [this]() { set_status(QStringLiteral("USRP receiver starting")); });
  connect(process_, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished),
          this, [this](int code, QProcess::ExitStatus) {
            set_status(QStringLiteral("USRP receiver stopped (exit %1)").arg(code));
          });
  connect(process_, &QProcess::errorOccurred, this,
          [this](QProcess::ProcessError) { set_status(process_->errorString()); });
  auto_start_timer_ = new QTimer(this);
  auto_start_timer_->setInterval(1000);
  connect(auto_start_timer_, &QTimer::timeout, this, [this]() {
    if (!settings_.auto_start || !settings_.shared_device || is_running()) return;
    if (!usrp_is_initialized()) return;
    char text[512] = {0};
    usrp_wifi_rid_get_status(text, sizeof(text));
    const QString current = QString::fromUtf8(text);
    if (current == QStringLiteral("Stopped") ||
        current.contains(QStringLiteral("not initialized")))
      start();
  });
  auto_start_timer_->start();
  if (settings_.auto_start &&
      (!settings_.shared_device || usrp_is_initialized())) start();
}

UsrpRidController::~UsrpRidController() { stop(); }

void UsrpRidController::load_settings() {
  QSettings s(QStringLiteral("GNSS-SDRSIM"), QStringLiteral("USRP-RID"));
  settings_.executable = s.value(QStringLiteral("executable"), default_receiver_path()).toString();
  settings_.device_args = s.value(QStringLiteral("deviceArgs"), QStringLiteral("serial=30F59A8")).toString();
  settings_.antenna = s.value(QStringLiteral("antenna"), QStringLiteral("RX2")).toString();
  settings_.channel = s.value(QStringLiteral("channel"), 0).toInt();
  settings_.gain_db = s.value(QStringLiteral("gainDb"), 30.0).toDouble();
  settings_.chunk_seconds = s.value(QStringLiteral("chunkSeconds"), 0.1024).toDouble();
  settings_.power_threshold = s.value(QStringLiteral("powerThreshold"), 0.1).toDouble();
  settings_.observer_lat = s.value(QStringLiteral("observerLat"), 24.795).toDouble();
  settings_.observer_lon = s.value(QStringLiteral("observerLon"), 120.992).toDouble();
  // A second UHD process cannot open the same B210 while GNSS-SDRSIM owns it.
  // Migrate legacy sharedDevice=false settings and enforce the single-handle
  // path so RF A TX/RX and RF A RX2 can operate concurrently.
  settings_.shared_device = true;
  s.setValue(QStringLiteral("sharedDevice"), true);
  settings_.auto_start = s.value(QStringLiteral("autoStart"), true).toBool();
}

void UsrpRidController::save_settings() const {
  QSettings s(QStringLiteral("GNSS-SDRSIM"), QStringLiteral("USRP-RID"));
  s.setValue(QStringLiteral("executable"), settings_.executable);
  s.setValue(QStringLiteral("deviceArgs"), settings_.device_args);
  s.setValue(QStringLiteral("antenna"), settings_.antenna);
  s.setValue(QStringLiteral("channel"), settings_.channel);
  s.setValue(QStringLiteral("gainDb"), settings_.gain_db);
  s.setValue(QStringLiteral("chunkSeconds"), settings_.chunk_seconds);
  s.setValue(QStringLiteral("powerThreshold"), settings_.power_threshold);
  s.setValue(QStringLiteral("observerLat"), settings_.observer_lat);
  s.setValue(QStringLiteral("observerLon"), settings_.observer_lon);
  s.setValue(QStringLiteral("sharedDevice"), true);
  s.setValue(QStringLiteral("autoStart"), settings_.auto_start);
}

bool UsrpRidController::is_running() const {
  if (settings_.shared_device) return usrp_wifi_rid_is_active() != 0;
  return process_ && process_->state() != QProcess::NotRunning;
}

void UsrpRidController::start() {
  if (is_running()) return;
  if (settings_.shared_device) {
    rid_rx_stop();
    const QByteArray antenna = settings_.antenna.toUtf8();
    const int result = usrp_wifi_rid_start(
        settings_.channel, antenna.constData(), settings_.gain_db,
        settings_.chunk_seconds, settings_.power_threshold,
        settings_.observer_lat, settings_.observer_lon);
    char status[512] = {0};
    usrp_wifi_rid_get_status(status, sizeof(status));
    set_status(result == 0 ? QStringLiteral("Shared-USRP RID receiver starting")
                           : QString::fromUtf8(status));
    return;
  }
  if (!QFileInfo(settings_.executable).isExecutable()) {
    set_status(QStringLiteral("Receiver is not executable: %1").arg(settings_.executable));
    return;
  }
  stdout_buffer_.clear();
  stderr_buffer_.clear();
  process_->setProgram(settings_.executable);
  process_->setArguments({QStringLiteral("--live"),
                          QStringLiteral("--chunk"), QString::number(settings_.chunk_seconds, 'g', 8),
                          QStringLiteral("--gain"), QString::number(settings_.gain_db, 'g', 8),
                          QStringLiteral("--power-threshold"), QString::number(settings_.power_threshold, 'g', 8),
                          QStringLiteral("--channel"), QString::number(settings_.channel),
                          QStringLiteral("--antenna"), settings_.antenna,
                          QStringLiteral("--device-args"), settings_.device_args});
  process_->setArguments(process_->arguments()
                         << QStringLiteral("--pcap")
                         << QStringLiteral("/tmp/b210-rid-live.pcap"));
  process_->start();
}

void UsrpRidController::stop() {
  if (settings_.shared_device) {
    usrp_wifi_rid_stop();
    set_status(QStringLiteral("Stopped"));
    return;
  }
  if (!is_running()) return;
  process_->terminate();
  if (!process_->waitForFinished(1500)) {
    process_->kill();
    process_->waitForFinished(1000);
  }
}

void UsrpRidController::consume_stdout() {
  stdout_buffer_ += QString::fromUtf8(process_->readAllStandardOutput());
  qsizetype newline = -1;
  while ((newline = stdout_buffer_.indexOf('\n')) >= 0) {
    const QString line = stdout_buffer_.left(newline).trimmed();
    stdout_buffer_.remove(0, newline + 1);
    process_stdout_line(line);
  }
}

void UsrpRidController::consume_stderr() {
  stderr_buffer_ += QString::fromUtf8(process_->readAllStandardError());
  qsizetype newline = -1;
  while ((newline = stderr_buffer_.indexOf('\n')) >= 0) {
    const QString line = stderr_buffer_.left(newline).trimmed();
    stderr_buffer_.remove(0, newline + 1);
    process_stderr_line(line);
  }
}

void UsrpRidController::process_stdout_line(const QString &line) {
  if (line.startsWith(QStringLiteral("CAPTURE\t"))) {
    const QStringList c = line.split('\t');
    if (c.size() == 8) {
      bool lat_ok = false, lon_ok = false, counter_ok = false, frame_ok = false;
      const double lat = c[4].toDouble(&lat_ok);
      const double lon = c[5].toDouble(&lon_ok);
      const quint64 counter = c[6].toULongLong(&counter_ok);
      const quint64 frame = c[7].toULongLong(&frame_ok);
      if (lat_ok && lon_ok && counter_ok && frame_ok)
        publish_capture(c[1].trimmed(), c[2], c[3].trimmed(), lat, lon,
                        counter, frame);
    }
    return;
  }
  const QStringList f = line.split(',');
  if (f.size() != 6 || f[0] != QStringLiteral("RID")) return;
  bool lat_ok = false, lon_ok = false, counter_ok = false, sample_ok = false;
  const double lat = f[2].toDouble(&lat_ok);
  const double lon = f[3].toDouble(&lon_ok);
  const quint64 counter = f[4].toULongLong(&counter_ok);
  const quint64 sample = f[5].toULongLong(&sample_ok);
  if (!lat_ok || !lon_ok || !counter_ok || !sample_ok ||
      lat < -90.0 || lat > 90.0 || lon < -180.0 || lon > 180.0) {
    set_status(QStringLiteral("Invalid RID event: %1").arg(line));
    return;
  }
  publish_rid(f[1].trimmed(), lat, lon, counter, sample);
}

void UsrpRidController::publish_capture(const QString &uas_id, const QString &ssid,
                                        const QString &mac, double lat, double lon,
                                        quint64 counter, quint64 frame) {
  QJsonObject o;
  o.insert(QStringLiteral("detected"), true);
  o.insert(QStringLiteral("confidence"), 0.99);
  o.insert(QStringLiteral("source"), QStringLiteral("esp32-rid"));
  o.insert(QStringLiteral("emitter"), QStringLiteral("esp32"));
  o.insert(QStringLiteral("receiver"), QStringLiteral("usrp-rx2"));
  o.insert(QStringLiteral("vendor"), QStringLiteral("odid"));
  o.insert(QStringLiteral("model"), QStringLiteral("esp32-wifi-rid"));
  o.insert(QStringLiteral("device_id"), uas_id);
  o.insert(QStringLiteral("remote_id_id"), uas_id);
  o.insert(QStringLiteral("mac"), mac);
  o.insert(QStringLiteral("essid"), ssid);
  o.insert(QStringLiteral("ssid"), ssid);
  o.insert(QStringLiteral("remote_id"), true);
  o.insert(QStringLiteral("rid"), true);
  o.insert(QStringLiteral("drone_lat"), lat);
  o.insert(QStringLiteral("drone_lon"), lon);
  o.insert(QStringLiteral("channel"), 6);
  o.insert(QStringLiteral("frame_counter"), static_cast<double>(counter));
  o.insert(QStringLiteral("tshark_frame"), static_cast<double>(frame));
  o.insert(QStringLiteral("capture_only"), true);
  o.insert(QStringLiteral("capture_verified"), true);
  o.insert(QStringLiteral("capture_backend"), QStringLiteral("tshark"));
  o.insert(QStringLiteral("pcap_path"), QStringLiteral("/tmp/b210-rid-live.pcap"));
  QUdpSocket socket;
  socket.writeDatagram(QJsonDocument(o).toJson(QJsonDocument::Compact),
                       QHostAddress::LocalHost, kRidUdpPort);
}

void UsrpRidController::process_stderr_line(const QString &line) {
  if (line.startsWith(QStringLiteral("USRP_READY"))) {
    set_status(line);
  } else if (line.startsWith(QStringLiteral("CHUNK,")) ||
             line.startsWith(QStringLiteral("WARN,")) ||
             line.startsWith(QStringLiteral("ERROR,"))) {
    set_status(line);
  }
}

void UsrpRidController::publish_rid(const QString &uas_id, double lat, double lon,
                                    quint64 counter, quint64 sample) {
  double distance_m = 0.0;
  double bearing_deg = 0.0;
  geometry(settings_.observer_lat, settings_.observer_lon, lat, lon,
           &distance_m, &bearing_deg);
  QJsonObject o;
  o.insert(QStringLiteral("detected"), true);
  o.insert(QStringLiteral("confidence"), 0.94);
  o.insert(QStringLiteral("source"), QStringLiteral("esp32-rid"));
  o.insert(QStringLiteral("emitter"), QStringLiteral("esp32"));
  o.insert(QStringLiteral("receiver"), QStringLiteral("usrp-rx2"));
  o.insert(QStringLiteral("vendor"), QStringLiteral("odid"));
  o.insert(QStringLiteral("model"), QStringLiteral("esp32-wifi-rid"));
  o.insert(QStringLiteral("device_id"), uas_id);
  o.insert(QStringLiteral("remote_id"), true);
  o.insert(QStringLiteral("rid"), true);
  o.insert(QStringLiteral("remote_id_id"), uas_id);
  o.insert(QStringLiteral("drone_lat"), lat);
  o.insert(QStringLiteral("drone_lon"), lon);
  o.insert(QStringLiteral("bearing_deg"), bearing_deg);
  o.insert(QStringLiteral("distance_m"), distance_m);
  o.insert(QStringLiteral("channel"), 6);
  o.insert(QStringLiteral("frame_counter"), static_cast<double>(counter));
  o.insert(QStringLiteral("sample_index"), static_cast<double>(sample));
  QUdpSocket socket;
  const QByteArray payload = QJsonDocument(o).toJson(QJsonDocument::Compact);
  socket.writeDatagram(payload, QHostAddress::LocalHost, kRidUdpPort);
  set_status(QStringLiteral("RID %1  %2 m / %3 deg")
                 .arg(uas_id)
                 .arg(distance_m, 0, 'f', 1)
                 .arg(bearing_deg, 0, 'f', 1));
}

void UsrpRidController::set_status(const QString &text) {
  status_text_ = text;
  if (status_label_) status_label_->setText(text);
  if (text.startsWith(QStringLiteral("ERROR,")))
    qWarning("[usrp-rid] %s", qPrintable(text));
}

void UsrpRidController::open_settings(QWidget *parent, double observer_lat,
                                      double observer_lon) {
  if (std::isfinite(observer_lat) && observer_lat >= -90.0 && observer_lat <= 90.0)
    settings_.observer_lat = observer_lat;
  if (std::isfinite(observer_lon) && observer_lon >= -180.0 && observer_lon <= 180.0)
    settings_.observer_lon = observer_lon;

  QDialog dialog(parent);
  dialog.setWindowTitle(QStringLiteral("USRP Remote ID Receiver"));
  dialog.resize(620, 430);
  auto *root = new QVBoxLayout(&dialog);
  auto *form = new QFormLayout;
  auto *executable = new QLineEdit(settings_.executable);
  auto *device_args = new QLineEdit(settings_.device_args);
  auto *antenna = new QComboBox;
  antenna->addItems({QStringLiteral("RX2"), QStringLiteral("TX/RX")});
  antenna->setCurrentText(settings_.antenna);
  auto *channel = new QSpinBox;
  channel->setRange(0, 31);
  channel->setValue(settings_.channel);
  auto *gain = new QDoubleSpinBox;
  gain->setRange(0.0, 100.0);
  gain->setSuffix(QStringLiteral(" dB"));
  gain->setValue(settings_.gain_db);
  auto *chunk = new QDoubleSpinBox;
  chunk->setDecimals(4);
  chunk->setRange(0.02, 2.0);
  chunk->setSuffix(QStringLiteral(" s"));
  chunk->setValue(settings_.chunk_seconds);
  auto *threshold = new QDoubleSpinBox;
  threshold->setDecimals(4);
  threshold->setRange(0.0001, 1000.0);
  threshold->setValue(settings_.power_threshold);
  auto *lat = new QDoubleSpinBox;
  lat->setDecimals(8);
  lat->setRange(-90.0, 90.0);
  lat->setValue(settings_.observer_lat);
  auto *lon = new QDoubleSpinBox;
  lon->setDecimals(8);
  lon->setRange(-180.0, 180.0);
  lon->setValue(settings_.observer_lon);
  auto *auto_start = new QCheckBox(QStringLiteral("Start with GNSS-SDRSIM"));
  auto_start->setChecked(settings_.auto_start);
  auto *shared_device = new QCheckBox(
      QStringLiteral("Share GNSS-SDRSIM's open B210 (required)"));
  shared_device->setChecked(true);
  shared_device->setEnabled(false);
  shared_device->setToolTip(QStringLiteral(
      "RX2 and TX/RX must use the same UHD handle on this B210"));
  form->addRow(QStringLiteral("Receiver executable"), executable);
  form->addRow(QStringLiteral("UHD device args"), device_args);
  form->addRow(QStringLiteral("Channel"), channel);
  form->addRow(QStringLiteral("Antenna"), antenna);
  form->addRow(QStringLiteral("RX gain"), gain);
  form->addRow(QStringLiteral("Decode chunk"), chunk);
  form->addRow(QStringLiteral("Power threshold"), threshold);
  form->addRow(QStringLiteral("Observer latitude"), lat);
  form->addRow(QStringLiteral("Observer longitude"), lon);
  form->addRow(QString(), shared_device);
  form->addRow(QString(), auto_start);
  root->addLayout(form);
  auto *status = new QLabel(status_text_);
  status_label_ = status;
  status->setWordWrap(true);
  root->addWidget(status);
  auto *actions = new QHBoxLayout;
  auto *start_button = new QPushButton(QStringLiteral("Apply and Start"));
  auto *stop_button = new QPushButton(QStringLiteral("Stop"));
  actions->addWidget(start_button);
  actions->addWidget(stop_button);
  actions->addStretch();
  root->addLayout(actions);
  auto apply = [this, executable, device_args, antenna, channel, gain, chunk,
                threshold, lat, lon, auto_start]() {
    settings_.executable = executable->text().trimmed();
    settings_.device_args = device_args->text().trimmed();
    settings_.antenna = antenna->currentText();
    settings_.channel = channel->value();
    settings_.gain_db = gain->value();
    settings_.chunk_seconds = chunk->value();
    settings_.power_threshold = threshold->value();
    settings_.observer_lat = lat->value();
    settings_.observer_lon = lon->value();
    settings_.shared_device = true;
    settings_.auto_start = auto_start->isChecked();
    save_settings();
  };
  connect(start_button, &QPushButton::clicked, &dialog, [this, apply, status]() {
    stop();
    apply();
    start();
    status->setText(status_text_);
  });
  connect(stop_button, &QPushButton::clicked, &dialog, [this, status]() {
    stop();
    status->setText(status_text_);
  });
  auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Close);
  connect(buttons->button(QDialogButtonBox::Save), &QPushButton::clicked,
          &dialog, [apply, status, this]() { apply(); status->setText(status_text_); });
  connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
  root->addWidget(buttons);
  QTimer status_timer;
  status_timer.setInterval(300);
  connect(&status_timer, &QTimer::timeout, &dialog, [this, status]() {
    if (!settings_.shared_device) return;
    char text[512] = {0};
    if (usrp_wifi_rid_get_status(text, sizeof(text)) == 0)
      status->setText(QString::fromUtf8(text));
  });
  status_timer.start();
  dialog.exec();
  status_label_ = nullptr;
}
