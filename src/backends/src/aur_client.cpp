#include "holonight_packages_backends/aur_client.h"

#include "holonight_packages_backends/hardened_http_get.h"

#include <QByteArray>
#include <QDateTime>
#include <QMetaObject>
#include <QString>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace holonight_packages_aur {
namespace {

using holonight_packages_backends::HttpFailure;
using holonight_packages_backends::HttpResult;
using Kind = AurRequestFailure::Kind;

constexpr std::size_t kMiB = 1'048'576;

QUrl withTrailingSlash(QUrl url) {
  QString path = url.path();
  if (!path.endsWith(u'/')) {
    path += u'/';
    url.setPath(path);
  }
  return url;
}

QByteArray percentEncoded(std::string_view text) {
  return QByteArray(text.data(), static_cast<qsizetype>(text.size())).toPercentEncoding();
}

std::string sizeText(std::size_t bytes) {
  if (bytes % kMiB == 0) {
    return std::to_string(bytes / kMiB) + " MiB";
  }
  return std::to_string(bytes) + " bytes";
}

std::string localTimeText(std::int64_t unix_seconds) {
  return QDateTime::fromSecsSinceEpoch(unix_seconds)
      .toLocalTime()
      .toString(QStringLiteral("yyyy-MM-dd HH:mm"))
      .toStdString();
}

// An integer number of seconds; an HTTP-date or anything else is not parsed (DESIGN 5.3).
std::optional<std::chrono::seconds> parseRetryAfter(const QByteArray& value) {
  const QByteArray text = value.trimmed();
  if (text.isEmpty() ||
      !std::ranges::all_of(text, [](char character) { return character >= '0' && character <= '9'; })) {
    return std::nullopt;
  }
  bool parsed = false;
  const qlonglong seconds = text.toLongLong(&parsed);
  // Too long for a qlonglong still means "a long time": the limiter clamps it to 24 h.
  return std::chrono::seconds{parsed ? seconds : std::chrono::seconds::rep{1} << 40U};
}

AurRequestFailure failure(Kind kind, std::string text) {
  return {.kind = kind, .text = std::move(text), .retry_at = {}};
}

}  // namespace

AurBase resolveAurBase(const holonight_packages_backends::EnvLookup& env) {
  const auto resolved = holonight_packages_backends::resolveUrlOverride(env, kAurOverrideVariable, kAurRpcBase);
  if (resolved.rejected) {
    return {
        .url = {},
        .rejection = "AUR URL override rejected",
    };
  }
  return {.url = withTrailingSlash(resolved.url), .rejection = {}};
}

bool aurRedirectAllowed(const QUrl& target) {
  return target.scheme() == u"https" && target.host() == QLatin1StringView(kAurHost.data(), kAurHost.size());
}

QUrl infoRequestUrl(const QUrl& base, std::span<const std::string> names) {
  const QUrl directory = withTrailingSlash(base);
  if (directory.isLocalFile()) {
    return directory.resolved(QUrl(QStringLiteral("info.json")));
  }
  QByteArray encoded = directory.toEncoded() + "info?";
  bool first = true;
  for (const std::string& name : names) {
    encoded += (first ? "" : "&");
    encoded += "arg%5B%5D=" + percentEncoded(name);
    first = false;
  }
  return QUrl::fromEncoded(encoded, QUrl::StrictMode);
}

QUrl searchRequestUrl(const QUrl& base, std::string_view keyword) {
  const QUrl directory = withTrailingSlash(base);
  if (directory.isLocalFile()) {
    return directory.resolved(QUrl(QStringLiteral("search.json")));
  }
  return QUrl::fromEncoded(directory.toEncoded() + "search/" + percentEncoded(keyword) + "?by=name-desc",
                           QUrl::StrictMode);
}

AurClient::AurClient(AurClientOptions options, QObject* parent) : QObject(parent), options_(std::move(options)) {}

AurClient::~AurClient() = default;

void AurClient::multiinfo(std::vector<std::string> names, std::function<void(AurResult)> done,
                          TransportAdmission admission) {
  start(
      Request{
          .url = options_.base.rejection.empty() ? infoRequestUrl(options_.base.url, names) : QUrl{},
          .timeout = options_.info_timeout,
          .max_bytes = options_.info_max_bytes,
          .type = AurResponseType::MultiInfo,
          .done = std::move(done),
      },
      std::move(admission));
}

void AurClient::info(std::string name, std::function<void(AurResult)> done, TransportAdmission admission) {
  multiinfo({std::move(name)}, std::move(done), std::move(admission));
}

void AurClient::search(std::string_view keyword, std::function<void(AurResult)> done, TransportAdmission admission) {
  start(
      Request{
          .url = options_.base.rejection.empty() ? searchRequestUrl(options_.base.url, keyword) : QUrl{},
          .timeout = options_.search_timeout,
          .max_bytes = options_.search_max_bytes,
          .type = AurResponseType::Search,
          .done = std::move(done),
      },
      std::move(admission));
}

bool AurClient::enabled() const { return !options_.enabled || options_.enabled(); }

void AurClient::start(Request request, TransportAdmission admission) {
  const auto refuse = [&](AurRequestFailure error) {
    if (admission) {
      admission(std::nullopt);
    }
    complete(std::move(request.done), std::unexpected(std::move(error)));
  };
  if (!enabled()) {
    refuse(failure(Kind::Disabled, "AUR is disabled"));
    return;
  }
  if (!options_.base.rejection.empty()) {
    refuse(failure(Kind::OverrideRejected, options_.base.rejection));
    return;
  }
  if (auto acquired = options_.limiter->tryAcquire(); !acquired) {
    const auto& refusal = acquired.error();
    auto refused = failure(Kind::RateLimited, refusal.backoff ? "rate limited until " + localTimeText(refusal.retry_at)
                                                              : std::string("request budget reached"));
    refused.retry_at = refusal.retry_at;
    refuse(std::move(refused));
    return;
  }
  holonight_packages_backends::HttpGetOptions get_options{
      .url = request.url,
      .timeout = request.timeout,
      .max_bytes = request.max_bytes,
      .redirect_allowed = [this](const QUrl& target) { return enabled() && aurRedirectAllowed(target); },
      .extra_headers = {},
      .accept = "application/json",
      .complete_on_headers = [](int status) { return status == 429 || status == 503; },
  };
  auto* get = new holonight_packages_backends::HardenedHttpGet(this);
  connect(get, &holonight_packages_backends::HardenedHttpGet::finished, this,
          [this, get, request = std::move(request)](const auto& result) mutable {
            get->deleteLater();
            complete(std::move(request.done), evaluate(result, request));
          });
  get->start(std::move(get_options));
  if (admission) {
    admission(std::chrono::steady_clock::now());
  }
}

AurResult AurClient::evaluate(const HttpResult& result, const Request& request) {
  if (!enabled()) {
    return std::unexpected(failure(Kind::Disabled, "AUR is disabled"));
  }
  switch (result.failure) {
    case HttpFailure::None:
      break;
    case HttpFailure::Timeout:
      return std::unexpected(failure(Kind::Network, "request timeout"));
    case HttpFailure::TooLarge:
      return std::unexpected(failure(Kind::Network, "response larger than " + sizeText(request.max_bytes)));
    case HttpFailure::RedirectRejected:
      return std::unexpected(failure(Kind::Network, "redirect rejected"));
    case HttpFailure::Network:
      return std::unexpected(failure(Kind::Network, "network error: " + result.detail));
  }
  if (result.status == 429 || result.status == 503) {
    AurRequestFailure limited = failure(Kind::RateLimited, "HTTP " + std::to_string(result.status));
    limited.retry_at = options_.limiter->onRateLimited(parseRetryAfter(result.retry_after));
    return std::unexpected(std::move(limited));
  }
  if (result.status != 200) {
    return std::unexpected(failure(Kind::Network, "HTTP " + std::to_string(result.status)));
  }
  auto parsed = parseAurResponse(result.body, request.type);
  if (!parsed) {
    if (parsed.error().kind == AurParseError::Kind::AurError) {
      return std::unexpected(failure(Kind::Remote, "AUR error: " + parsed.error().text));
    }
    return std::unexpected(failure(Kind::BadResponse, std::move(parsed.error().text)));
  }
  return std::move(*parsed);
}

void AurClient::complete(std::function<void(AurResult)> done, AurResult result) {
  QMetaObject::invokeMethod(
      this, [done = std::move(done), result = std::move(result)] mutable { done(std::move(result)); },
      Qt::QueuedConnection);
}

}  // namespace holonight_packages_aur
