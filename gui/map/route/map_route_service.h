#ifndef MAP_ROUTE_SERVICE_H
#define MAP_ROUTE_SERVICE_H

#include "gui/geo/geo_io.h"

#include <QHash>
#include <QString>

#include <unordered_map>
#include <vector>

class QNetworkAccessManager;
class QNetworkReply;

struct MapRouteReplyResult {
  QString key;
  bool ready = false;
  std::vector<LonLat> polyline;
};

// Owns asynchronous OSRM request scheduling and its bounded route cache.
// UI code remains responsible only for deciding when to request a route and
// how to present the completed geometry.
class MapRouteService {
 public:
  explicit MapRouteService(QNetworkAccessManager *network);

  bool request(double lat0, double lon0, double lat1, double lon1,
               bool prioritize_latest);
  MapRouteReplyResult consume_reply(QNetworkReply *reply);

  bool is_pending(const QString &key) const;
  bool find_cached(const QString &key, std::vector<LonLat> *polyline) const;
  void clear();

 private:
  bool abort_one_except(const QString &keep_key);

  QNetworkAccessManager *network_ = nullptr;
  std::unordered_map<QString, std::vector<LonLat>> cache_;
  std::unordered_map<QString, bool> pending_;
  std::vector<QString> cache_order_;
};

#endif
