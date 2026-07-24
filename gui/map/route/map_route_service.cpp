#include "gui/map/route/map_route_service.h"

#include "gui/map/route/map_route_utils.h"

#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QUrl>

namespace {

constexpr int kMaxRouteCacheEntries = 320;
constexpr int kMaxRoutePending = 4;
constexpr char kRouteKeyProperty[] = "route_key";

}  // namespace

MapRouteService::MapRouteService(QNetworkAccessManager *network)
    : network_(network) {}

bool MapRouteService::abort_one_except(const QString &keep_key) {
  if (!network_) return false;
  const auto replies = network_->findChildren<QNetworkReply *>();
  for (QNetworkReply *reply : replies) {
    if (!reply) continue;
    const QString key = reply->property(kRouteKeyProperty).toString();
    if (key.isEmpty() || key == keep_key || !is_pending(key)) continue;
    pending_.erase(key);
    reply->abort();
    return true;
  }
  return false;
}

bool MapRouteService::request(double lat0, double lon0, double lat1,
                              double lon1, bool prioritize_latest) {
  if (!network_) return false;
  const QString key = map_route_cache_key(lat0, lon0, lat1, lon1);
  if (cache_.find(key) != cache_.end() || is_pending(key)) return false;

  if (prioritize_latest) {
    while (abort_one_except(key)) {
    }
  }
  if (static_cast<int>(pending_.size()) >= kMaxRoutePending &&
      prioritize_latest) {
    (void)abort_one_except(key);
  }
  if (static_cast<int>(pending_.size()) >= kMaxRoutePending) return false;

  QNetworkRequest request{QUrl(map_route_osrm_url(lat0, lon0, lat1, lon1))};
  request.setRawHeader("User-Agent", "gnss-sim-map-gui/1.0");
  request.setAttribute(QNetworkRequest::HttpPipeliningAllowedAttribute, true);
  request.setPriority(prioritize_latest ? QNetworkRequest::HighPriority
                                        : QNetworkRequest::NormalPriority);
  QNetworkReply *reply = network_->get(request);
  if (!reply) return false;
  reply->setProperty(kRouteKeyProperty, key);
  pending_[key] = true;
  return true;
}

MapRouteReplyResult MapRouteService::consume_reply(QNetworkReply *reply) {
  MapRouteReplyResult result;
  if (!reply) return result;

  result.key = reply->property(kRouteKeyProperty).toString();
  if (result.key.isEmpty()) return result;
  pending_.erase(result.key);
  if (reply->error() != QNetworkReply::NoError ||
      !map_route_parse_osrm_geojson(reply->readAll(), &result.polyline)) {
    return result;
  }

  auto existing = cache_.find(result.key);
  if (existing == cache_.end()) cache_order_.push_back(result.key);
  cache_[result.key] = result.polyline;
  map_route_trim_cache(cache_, cache_order_, kMaxRouteCacheEntries);
  result.ready = true;
  return result;
}

bool MapRouteService::is_pending(const QString &key) const {
  return pending_.find(key) != pending_.end();
}

bool MapRouteService::find_cached(const QString &key,
                                  std::vector<LonLat> *polyline) const {
  if (!polyline) return false;
  const auto found = cache_.find(key);
  if (found == cache_.end() || found->second.size() < 2) return false;
  *polyline = found->second;
  return true;
}

void MapRouteService::clear() {
  if (network_) {
    const auto replies = network_->findChildren<QNetworkReply *>();
    for (QNetworkReply *reply : replies) {
      if (reply && !reply->property(kRouteKeyProperty).toString().isEmpty()) {
        reply->abort();
      }
    }
  }
  pending_.clear();
  cache_.clear();
  cache_order_.clear();
}
