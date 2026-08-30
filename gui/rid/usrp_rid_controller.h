#ifndef USRP_RID_CONTROLLER_H
#define USRP_RID_CONTROLLER_H

#include <QObject>
#include <QString>

class QProcess;
class QLabel;
class QTimer;
class QWidget;

class UsrpRidController final : public QObject {
public:
  explicit UsrpRidController(QObject *parent = nullptr);
  ~UsrpRidController() override;

  void open_settings(QWidget *parent, double observer_lat, double observer_lon);
  void start();
  void stop();
  bool is_running() const;
  QString status_text() const { return status_text_; }

private:
  struct Settings {
    QString executable;
    QString device_args;
    QString antenna;
    int channel = 0;
    double gain_db = 30.0;
    double chunk_seconds = 0.1024;
    double power_threshold = 0.1;
    double observer_lat = 24.795;
    double observer_lon = 120.992;
    bool shared_device = true;
    bool auto_start = true;
  };

  void load_settings();
  void save_settings() const;
  void consume_stdout();
  void consume_stderr();
  void process_stdout_line(const QString &line);
  void process_stderr_line(const QString &line);
  void publish_rid(const QString &uas_id, double lat, double lon,
                   quint64 counter, quint64 sample);
  void publish_capture(const QString &uas_id, const QString &ssid,
                       const QString &mac, double lat, double lon,
                       quint64 counter, quint64 frame);
  void set_status(const QString &text);

  Settings settings_;
  QProcess *process_ = nullptr;
  QString stdout_buffer_;
  QString stderr_buffer_;
  QString status_text_ = QStringLiteral("Stopped");
  QLabel *status_label_ = nullptr;
  QTimer *auto_start_timer_ = nullptr;
};

#endif
