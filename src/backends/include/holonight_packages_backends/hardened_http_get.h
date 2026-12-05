#pragma once

#include <QByteArray>
#include <QMetaType>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QUrl>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

class QNetworkAccessManager;
class QNetworkReply;
class QTimer;

namespace holonight_packages_backends {

// external-sources-aur (DESIGN 5.4, D-2): the hardened GET shared by the Arch News fetcher and the AUR client. It owns
// the request policy both need: a generic client identity, identity encoding (the byte cap counts real bytes), no
// cookies, at most three redirects each approved by the caller, one overall deadline from the start, and a byte cap
// checked against Content-Length and the running count. A file:// URL is read from disk with the same cap.
inline constexpr std::string_view kHttpUserAgent = "holonight-packaged";
inline constexpr std::size_t kMaxHttpDetailBytes = 160;

struct HttpGetOptions {
  QUrl url;                                                  // validated by the caller (fixed URL or override rule)
  std::chrono::milliseconds timeout{0};                      // one overall deadline from start()
  std::size_t max_bytes = 0;                                 // exactly max_bytes passes, one more aborts
  std::function<bool(const QUrl& target)> redirect_allowed;  // false rejects the redirect and ends the request
  std::vector<std::pair<QByteArray, QByteArray>> extra_headers;
  QByteArray accept;  // the Accept header value
  std::function<bool(int)> complete_on_headers;
};

enum class HttpFailure : std::uint8_t { None, Timeout, TooLarge, RedirectRejected, Network };

struct HttpResult {
  HttpFailure failure = HttpFailure::None;
  int status = 0;  // the HTTP status when failure is None; 200 for a file:// URL that was read
  QByteArray body;
  QByteArray etag;
  QByteArray last_modified;
  QByteArray retry_after;
  std::string detail;  // the sanitised error text of a Network failure; empty otherwise
};

// Control characters removed and the length bounded to kMaxHttpDetailBytes: failure texts are stored and shown.
[[nodiscard]] std::string sanitizeDetail(const QString& text);

// Lives on, and is used from, one thread with an event loop. One request at a time: start() while a request runs is a
// programming error and is ignored.
class HardenedHttpGet : public QObject {
  Q_OBJECT

 public:
  explicit HardenedHttpGet(QObject* parent = nullptr);
  ~HardenedHttpGet() override;
  HardenedHttpGet(const HardenedHttpGet&) = delete;
  HardenedHttpGet& operator=(const HardenedHttpGet&) = delete;
  HardenedHttpGet(HardenedHttpGet&&) = delete;
  HardenedHttpGet& operator=(HardenedHttpGet&&) = delete;

  [[nodiscard]] bool busy() const noexcept { return reply_ != nullptr; }

  void start(HttpGetOptions options);  // emits finished() exactly once, possibly before returning for file:// URLs
  void abort();                        // ends a running request; finished() is not emitted for it

 signals:
  void finished(const holonight_packages_backends::HttpResult& result);

 private:
  void readFileUrl();
  void onReadyRead();
  void onMetaDataChanged();
  void onRedirected(const QUrl& target);
  void onFinished();
  void abortWith(HttpFailure failure);

  HttpGetOptions options_;
  QNetworkAccessManager* network_ = nullptr;  // lazy, child of this
  QPointer<QNetworkReply> reply_;
  QTimer* deadline_ = nullptr;
  QByteArray body_;
  HttpFailure abort_failure_ = HttpFailure::None;
};

}  // namespace holonight_packages_backends

Q_DECLARE_METATYPE(holonight_packages_backends::HttpResult)
