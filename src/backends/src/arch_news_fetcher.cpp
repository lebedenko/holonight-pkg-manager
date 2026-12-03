#include "holonight_packages_backends/arch_news_fetcher.h"

#include "arch_news_reply.h"
#include "holonight_packages_backends/arch_news_parser.h"

#include <QFile>
#include <QMetaObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QString>
#include <QThread>
#include <QTimer>

#include <span>
#include <utility>

namespace holonight_packages_backends {
namespace {

using holonight_packages_domain::NewsCache;
using holonight_packages_domain::NewsFileState;

constexpr int kMaxRedirects = 3;
constexpr std::size_t kMaxDetailBytes = 160;

// Control characters removed and the length bounded: the text is stored and shown (DESIGN 8).
std::string sanitized(const QString& text) {
  std::string clean;
  for (const char character : text.toStdString()) {
    if (static_cast<unsigned char>(character) >= 0x20 && character != 0x7F) {
      clean.push_back(character);
    }
    if (clean.size() == kMaxDetailBytes) {
      break;
    }
  }
  return clean;
}

bool isLoopbackHttp(const QUrl& url) {
  return url.scheme() == u"http" && (url.host() == u"127.0.0.1" || url.host() == u"localhost");
}

}  // namespace

FeedUrl resolveFeedUrl(const NewsEnvLookup& env) {
  const std::optional<std::string> value = env ? env(kArchNewsOverrideVariable) : std::nullopt;
  if (!value.has_value() || value->empty()) {
    return {.url = QUrl(QString::fromUtf8(kArchNewsUrl.data(), static_cast<qsizetype>(kArchNewsUrl.size()))),
            .rejection = {}};
  }
  const QUrl url(QString::fromStdString(*value), QUrl::StrictMode);
  if (url.isValid() && ((url.isLocalFile() && !url.toLocalFile().isEmpty()) || isLoopbackHttp(url))) {
    return {.url = url, .rejection = {}};
  }
  return {.url = {}, .rejection = std::string(news_failure::kOverride)};
}

ArchNewsFetcher::ArchNewsFetcher(ArchNewsOptions options, QObject* parent)
    : QObject(parent), options_(std::move(options)) {
  qRegisterMetaType<NewsFetchResult>();
}

ArchNewsFetcher::~ArchNewsFetcher() {
  if (reply_ != nullptr) {
    reply_->disconnect(this);
    reply_->abort();
  }
}

ArchNewsFetcher::Loaded ArchNewsFetcher::loadCache() const {
  const auto loaded = options_.store->load();
  if (loaded && loaded->state == NewsFileState::Valid && loaded->cache.has_value()) {
    return {.cache = *loaded->cache, .file_usable = true};
  }
  return {.cache = NewsCache{}, .file_usable = false};  // absent, invalid or unreadable: start empty (REQ-F-016)
}

void ArchNewsFetcher::fetch() {
  ++pending_;
  if (!busy_) {
    startNext();
  }
}

void ArchNewsFetcher::startNext() {
  if (QThread::currentThread()->isInterruptionRequested()) {
    pending_ = 0;
    busy_ = false;
    return;
  }
  busy_ = true;
  --pending_;
  loaded_ = loadCache();

  if (options_.enabled && !options_.enabled()) {  // REQ-F-018, REQ-F-019: no request; the items stay
    NewsFetchResult result{.outcome = NewsFetchOutcome::Disabled, .wrote = false, .detail = {}};
    if (auto reconciled = holonight_packages_domain::reconcileEnabled(loaded_.cache, false)) {
      (void)save(*reconciled, result);
    }
    complete(result);
    return;
  }
  if (!options_.url_rejection.empty()) {  // REQ-F-049
    completeWithFailure(options_.url_rejection);
    return;
  }
  if (options_.url.isLocalFile()) {
    readFileUrl();
    return;
  }
  startRequest();
}

void ArchNewsFetcher::readFileUrl() {
  QFile file(options_.url.toLocalFile());
  if (!file.open(QIODevice::ReadOnly)) {
    completeWithFailure("network error: " + sanitized(file.errorString()));
    return;
  }
  const QByteArray body = file.read(static_cast<qint64>(kArchNewsMaxBytes) + 1);
  if (std::cmp_greater(body.size(), kArchNewsMaxBytes)) {
    completeWithFailure(std::string(news_failure::kTooLarge));
    return;
  }
  completeWithFeed(body, {}, {});
}

void ArchNewsFetcher::startRequest() {
  if (network_ == nullptr) {
    network_ = new QNetworkAccessManager(this);  // NOLINT(cppcoreguidelines-owning-memory): Qt parent owns it
  }
  QNetworkRequest request(options_.url);
  // REQ-F-050: a generic client; no package, host or user data. Identity encoding keeps the 1 MiB cap on real bytes.
  request.setHeader(QNetworkRequest::UserAgentHeader,
                    QString::fromUtf8(kArchNewsUserAgent.data(), static_cast<qsizetype>(kArchNewsUserAgent.size())));
  request.setRawHeader("Accept", "application/rss+xml, application/xml;q=0.9");
  request.setRawHeader("Accept-Encoding", "identity");
  request.setRawHeader("Accept-Language", "en");  // instead of Qt's locale-derived default
  conditional_sent_ = false;
  if (!loaded_.cache.etag.empty()) {  // REQ-F-002
    request.setRawHeader("If-None-Match", QByteArray::fromStdString(loaded_.cache.etag));
    conditional_sent_ = true;
  }
  if (!loaded_.cache.last_modified.empty()) {
    request.setRawHeader("If-Modified-Since", QByteArray::fromStdString(loaded_.cache.last_modified));
    conditional_sent_ = true;
  }
  // No QAbstractNetworkCache is installed, so nothing is cached; AlwaysNetwork would add Cache-Control and Pragma.
  request.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
  request.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
  request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::UserVerifiedRedirectPolicy);
  request.setMaximumRedirectsAllowed(kMaxRedirects);

  body_.clear();
  abort_reason_.clear();
  reply_ = network_->get(request);
  connect(reply_, &QNetworkReply::readyRead, this, &ArchNewsFetcher::onReadyRead);
  connect(reply_, &QNetworkReply::metaDataChanged, this, &ArchNewsFetcher::onMetaDataChanged);
  connect(reply_, &QNetworkReply::redirected, this, &ArchNewsFetcher::onRedirected);
  connect(reply_, &QNetworkReply::finished, this, &ArchNewsFetcher::onFinished);

  // One overall deadline from the start of the request (REQ-F-007); Qt's transfer timeout is inactivity-based.
  if (deadline_ == nullptr) {
    deadline_ = new QTimer(this);  // NOLINT(cppcoreguidelines-owning-memory): Qt parent owns it
    deadline_->setSingleShot(true);
    connect(deadline_, &QTimer::timeout, this, [this] { abortWith(std::string(news_failure::kTimeout)); });
  }
  deadline_->start(options_.timeout);
}

void ArchNewsFetcher::abortWith(std::string reason) {
  if (reply_ == nullptr || !abort_reason_.empty()) {
    return;
  }
  abort_reason_ = std::move(reason);
  reply_->abort();  // emits finished
}

void ArchNewsFetcher::onMetaDataChanged() {
  const QVariant length = reply_->header(QNetworkRequest::ContentLengthHeader);
  if (length.isValid() && length.toULongLong() > kArchNewsMaxBytes) {  // REQ-F-043
    abortWith(std::string(news_failure::kTooLarge));
  }
}

void ArchNewsFetcher::onReadyRead() {
  body_.append(reply_->readAll());
  if (std::cmp_greater(body_.size(), kArchNewsMaxBytes)) {  // chunked bodies have no Content-Length
    abortWith(std::string(news_failure::kTooLarge));
  }
}

void ArchNewsFetcher::onRedirected(const QUrl& target) {
  if (target.scheme() == u"https") {  // REQ-F-047, REQ-F-048: a redirect is part of this fetch, not a retry
    emit reply_->redirectAllowed();
    return;
  }
  abortWith(std::string(news_failure::kRedirect));
}

void ArchNewsFetcher::onFinished() {
  deadline_->stop();
  QNetworkReply* reply = reply_;
  reply_ = nullptr;
  reply->deleteLater();
  if (!abort_reason_.empty()) {
    completeWithFailure(std::exchange(abort_reason_, {}));
    return;
  }
  const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
  switch (detail::classifyNewsReply(status, reply->error(), conditional_sent_)) {
    case detail::NewsReply::NotModified:
      completeNotModified();
      return;
    case detail::NewsReply::Feed:
      body_.append(reply->readAll());
      if (std::cmp_greater(body_.size(), kArchNewsMaxBytes)) {
        completeWithFailure(std::string(news_failure::kTooLarge));
        return;
      }
      completeWithFeed(body_, reply->rawHeader("ETag").toStdString(), reply->rawHeader("Last-Modified").toStdString());
      return;
    case detail::NewsReply::HttpFailure:
      completeWithFailure("HTTP " + std::to_string(status));
      return;
    case detail::NewsReply::NetworkFailure:
      completeWithFailure("network error: " + sanitized(reply->errorString()));
      return;
  }
}

void ArchNewsFetcher::completeWithFeed(const QByteArray& body, std::string etag, std::string last_modified) {
  auto items = parseArchNewsFeed(std::as_bytes(std::span(body.constData(), static_cast<std::size_t>(body.size()))));
  if (!items) {
    completeWithFailure("malformed feed: " + std::string(parseErrorText(items.error())));
    return;
  }
  NewsCache cache = loaded_.cache;
  cache.enabled = true;
  cache = holonight_packages_domain::applyFeed(std::move(cache), std::move(*items), std::move(etag),
                                               std::move(last_modified), options_.now());
  NewsFetchResult result{.outcome = NewsFetchOutcome::Updated, .wrote = false, .detail = {}};
  (void)save(cache, result);  // a success always writes, to renew checkedAt (REQ-F-015)
  complete(result);
}

void ArchNewsFetcher::completeNotModified() {
  NewsCache cache = loaded_.cache;
  cache.enabled = true;
  cache = holonight_packages_domain::applyNotModified(std::move(cache), options_.now());
  NewsFetchResult result{.outcome = NewsFetchOutcome::NotModified, .wrote = false, .detail = {}};
  (void)save(cache, result);
  complete(result);
}

void ArchNewsFetcher::completeWithFailure(std::string message) {
  NewsFetchResult result{.outcome = NewsFetchOutcome::Failed, .wrote = false, .detail = message};
  NewsCache base = loaded_.cache;
  const bool enabled_changed = !base.enabled;
  base.enabled = true;
  // REQ-F-005, REQ-F-015: write only when the text changes, or when the file must be created or replaced so the GUI
  // can show the reason (DESIGN G-4).
  std::optional<NewsCache> failed = holonight_packages_domain::applyFailure(base, std::move(message));
  if (!failed && (!loaded_.file_usable || enabled_changed)) {
    failed = base;
  }
  if (failed) {
    (void)save(*failed, result);
  }
  complete(result);
}

bool ArchNewsFetcher::save(const NewsCache& cache, NewsFetchResult& result) {
  const auto saved = options_.store->save(cache);
  if (!saved) {
    result.outcome = NewsFetchOutcome::Failed;
    result.detail = "cannot save the news cache: " + saved.error().message;
    return false;
  }
  result.wrote = true;
  return true;
}

void ArchNewsFetcher::complete(const NewsFetchResult& result) {
  busy_ = pending_ != 0;
  if (busy_) {
    QMetaObject::invokeMethod(this, &ArchNewsFetcher::startNext, Qt::QueuedConnection);
  }
  emit finished(result);
}

}  // namespace holonight_packages_backends
