#pragma once

#include "holonight_packages_domain/arch_news.h"
#include "holonight_packages_domain/news_cache_store.h"

#include <QByteArray>
#include <QMetaType>
#include <QObject>
#include <QPointer>
#include <QUrl>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

class QNetworkAccessManager;
class QNetworkReply;
class QTimer;

namespace holonight_packages_backends {

// arch-news-matching (DESIGN 5.2): one conditional fetch of the Arch News feed into arch-news.json.
inline constexpr std::string_view kArchNewsUrl = "https://archlinux.org/feeds/news/";         // REQ-F-047
inline constexpr std::chrono::milliseconds kArchNewsTimeout{15'000};                          // REQ-F-007
inline constexpr std::size_t kArchNewsMaxBytes = 1'048'576;                                   // REQ-F-043
inline constexpr std::string_view kArchNewsOverrideVariable = "HOLONIGHT_PACKAGED_NEWS_URL";  // OQ-N5
inline constexpr std::string_view kArchNewsUserAgent = "holonight-packaged";                  // REQ-F-050

using NewsEnvLookup = std::function<std::optional<std::string>(std::string_view name)>;

struct FeedUrl {
  QUrl url;               // empty when rejected
  std::string rejection;  // non-empty: no request is made and the text becomes lastError
};

// REQ-F-047, REQ-F-049: unset or empty gives the fixed URL. A set value is accepted only as a file:// URL or as an
// http:// URL whose host is 127.0.0.1 or localhost (tests, the integration run and the VM gate).
[[nodiscard]] FeedUrl resolveFeedUrl(const NewsEnvLookup& env);

struct ArchNewsOptions {
  QUrl url;                                                          // from resolveFeedUrl
  std::string url_rejection;                                         // non-empty: fetch() records it and sends nothing
  std::chrono::milliseconds timeout = kArchNewsTimeout;              // injectable for tests (REQ-F-007)
  std::function<holonight_packages_domain::NewsTime()> now;          // required
  std::function<bool()> enabled;                                     // the setting, read at every fetch (REQ-F-018)
  std::shared_ptr<holonight_packages_domain::NewsCacheStore> store;  // required
};

enum class NewsFetchOutcome : std::uint8_t { Disabled, Updated, NotModified, Failed };

struct NewsFetchResult {
  NewsFetchOutcome outcome = NewsFetchOutcome::Failed;
  bool wrote = false;
  std::string detail;  // the failure text (lastError or a store error); empty otherwise
};

// Lives on, and is used from, one thread with an event loop (the worker of ArchNewsService, or a test thread).
// Single flight: fetch() queues one turn (REQ-NF-004). At most one request per turn, no retry.
class ArchNewsFetcher : public QObject {
  Q_OBJECT

 public:
  explicit ArchNewsFetcher(ArchNewsOptions options, QObject* parent = nullptr);
  ~ArchNewsFetcher() override;
  ArchNewsFetcher(const ArchNewsFetcher&) = delete;
  ArchNewsFetcher& operator=(const ArchNewsFetcher&) = delete;
  ArchNewsFetcher(ArchNewsFetcher&&) = delete;
  ArchNewsFetcher& operator=(ArchNewsFetcher&&) = delete;

  [[nodiscard]] bool busy() const noexcept { return busy_; }

 public slots:
  void fetch();

 signals:
  void finished(const holonight_packages_backends::NewsFetchResult& result);  // once per accepted fetch()

 private:
  struct Loaded {
    holonight_packages_domain::NewsCache cache;
    bool file_usable = false;  // the file existed and was valid
  };
  [[nodiscard]] Loaded loadCache() const;
  void startNext();
  void startRequest();
  void readFileUrl();
  void onReadyRead();
  void onMetaDataChanged();
  void onRedirected(const QUrl& target);
  void onFinished();
  void abortWith(std::string reason);
  void completeWithFeed(const QByteArray& body, std::string etag, std::string last_modified);
  void completeNotModified();
  void completeWithFailure(std::string message);
  void complete(const NewsFetchResult& result);
  [[nodiscard]] bool save(const holonight_packages_domain::NewsCache& cache, NewsFetchResult& result);

  ArchNewsOptions options_;
  QNetworkAccessManager* network_ = nullptr;  // lazy, child of this
  QPointer<QNetworkReply> reply_;
  QTimer* deadline_ = nullptr;
  QByteArray body_;
  std::string abort_reason_;
  bool conditional_sent_ = false;
  bool busy_ = false;
  std::size_t pending_ = 0;
  Loaded loaded_;
};

// The stored failure texts (DESIGN 8), shared by tests and notes.
namespace news_failure {
inline constexpr std::string_view kTimeout = "request timeout";
inline constexpr std::string_view kTooLarge = "response larger than 1 MiB";
inline constexpr std::string_view kRedirect = "redirect rejected";
inline constexpr std::string_view kOverride = "feed URL override rejected";
}  // namespace news_failure

}  // namespace holonight_packages_backends

Q_DECLARE_METATYPE(holonight_packages_backends::NewsFetchResult)
