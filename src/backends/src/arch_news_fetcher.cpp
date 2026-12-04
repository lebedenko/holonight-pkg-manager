#include "holonight_packages_backends/arch_news_fetcher.h"

#include "arch_news_reply.h"
#include "holonight_packages_backends/arch_news_parser.h"
#include "holonight_packages_backends/hardened_http_get.h"
#include "holonight_packages_backends/url_override.h"

#include <QMetaObject>
#include <QThread>

#include <span>
#include <utility>

namespace holonight_packages_backends {
namespace {

using holonight_packages_domain::NewsCache;
using holonight_packages_domain::NewsFileState;

}  // namespace

FeedUrl resolveFeedUrl(const NewsEnvLookup& env) {
  const ResolvedUrl resolved = resolveUrlOverride(env, kArchNewsOverrideVariable, kArchNewsUrl);
  if (resolved.rejected) {
    return {.url = {}, .rejection = std::string(news_failure::kOverride)};
  }
  return {.url = resolved.url, .rejection = {}};
}

ArchNewsFetcher::ArchNewsFetcher(ArchNewsOptions options, QObject* parent)
    : QObject(parent), options_(std::move(options)) {
  qRegisterMetaType<NewsFetchResult>();
}

ArchNewsFetcher::~ArchNewsFetcher() = default;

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
  startRequest();
}

void ArchNewsFetcher::startRequest() {
  if (http_ == nullptr) {
    http_ = new HardenedHttpGet(this);  // NOLINT(cppcoreguidelines-owning-memory): Qt parent owns it
    connect(http_, &HardenedHttpGet::finished, this, &ArchNewsFetcher::onHttpFinished);
  }
  HttpGetOptions request{
      .url = options_.url,
      .timeout = options_.timeout,     // REQ-F-007
      .max_bytes = kArchNewsMaxBytes,  // REQ-F-043
      // REQ-F-047, REQ-F-048: a redirect is part of this fetch, not a retry, and must stay on https.
      .redirect_allowed = [](const QUrl& target) { return target.scheme() == u"https"; },
      .extra_headers = {},
      .accept = "application/rss+xml, application/xml;q=0.9",
  };
  conditional_sent_ = false;
  if (!loaded_.cache.etag.empty()) {  // REQ-F-002
    request.extra_headers.emplace_back("If-None-Match", QByteArray::fromStdString(loaded_.cache.etag));
    conditional_sent_ = true;
  }
  if (!loaded_.cache.last_modified.empty()) {
    request.extra_headers.emplace_back("If-Modified-Since", QByteArray::fromStdString(loaded_.cache.last_modified));
    conditional_sent_ = true;
  }
  http_->start(std::move(request));
}

void ArchNewsFetcher::onHttpFinished(const HttpResult& result) {
  switch (result.failure) {
    case HttpFailure::Timeout:
      completeWithFailure(std::string(news_failure::kTimeout));
      return;
    case HttpFailure::TooLarge:
      completeWithFailure(std::string(news_failure::kTooLarge));
      return;
    case HttpFailure::RedirectRejected:
      completeWithFailure(std::string(news_failure::kRedirect));
      return;
    case HttpFailure::Network:
      completeWithFailure("network error: " + result.detail);
      return;
    case HttpFailure::None:
      break;
  }
  // A file:// URL is never conditional: it always carries the feed (status 200).
  const bool conditional = conditional_sent_ && !options_.url.isLocalFile();
  switch (detail::newsReplyForStatus(result.status, conditional)) {
    case detail::NewsReply::NotModified:
      completeNotModified();
      return;
    case detail::NewsReply::Feed:
      completeWithFeed(result.body, result.etag.toStdString(), result.last_modified.toStdString());
      return;
    case detail::NewsReply::HttpFailure:
    case detail::NewsReply::NetworkFailure:
      completeWithFailure("HTTP " + std::to_string(result.status));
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
