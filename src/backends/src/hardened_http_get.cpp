#include "holonight_packages_backends/hardened_http_get.h"

#include "http_reply.h"

#include <QFile>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QTimer>
#include <QVariant>

#include <utility>

namespace holonight_packages_backends {
namespace {

constexpr int kMaxRedirects = 3;

}  // namespace

std::string sanitizeDetail(const QString& text) {
  std::string clean;
  for (const char character : text.toStdString()) {
    if (static_cast<unsigned char>(character) >= 0x20 && character != 0x7F) {
      clean.push_back(character);
    }
    if (clean.size() == kMaxHttpDetailBytes) {
      break;
    }
  }
  return clean;
}

HardenedHttpGet::HardenedHttpGet(QObject* parent) : QObject(parent) { qRegisterMetaType<HttpResult>(); }

HardenedHttpGet::~HardenedHttpGet() { abort(); }

void HardenedHttpGet::abort() {
  if (reply_ == nullptr) {
    return;
  }
  QNetworkReply* reply = reply_;
  reply_ = nullptr;
  reply->disconnect(this);
  reply->abort();
  reply->deleteLater();
  if (deadline_ != nullptr) {
    deadline_->stop();
  }
}

void HardenedHttpGet::start(HttpGetOptions options) {
  if (reply_ != nullptr) {
    return;
  }
  options_ = std::move(options);
  body_.clear();
  abort_failure_ = HttpFailure::None;
  if (options_.url.isLocalFile()) {
    readFileUrl();
    return;
  }
  if (network_ == nullptr) {
    network_ = new QNetworkAccessManager(this);  // NOLINT(cppcoreguidelines-owning-memory): Qt parent owns it
  }
  QNetworkRequest request(options_.url);
  // A generic client; no package, host or user data. Identity encoding keeps the byte cap on real bytes.
  request.setHeader(QNetworkRequest::UserAgentHeader,
                    QString::fromUtf8(kHttpUserAgent.data(), static_cast<qsizetype>(kHttpUserAgent.size())));
  request.setRawHeader("Accept", options_.accept);
  request.setRawHeader("Accept-Encoding", "identity");
  request.setRawHeader("Accept-Language", "en");  // instead of Qt's locale-derived default
  for (const auto& [name, value] : options_.extra_headers) {
    request.setRawHeader(name, value);
  }
  // No QAbstractNetworkCache is installed, so nothing is cached; AlwaysNetwork would add Cache-Control and Pragma.
  request.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
  request.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
  request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::UserVerifiedRedirectPolicy);
  request.setMaximumRedirectsAllowed(kMaxRedirects);

  reply_ = network_->get(request);
  connect(reply_, &QNetworkReply::readyRead, this, &HardenedHttpGet::onReadyRead);
  connect(reply_, &QNetworkReply::metaDataChanged, this, &HardenedHttpGet::onMetaDataChanged);
  connect(reply_, &QNetworkReply::redirected, this, &HardenedHttpGet::onRedirected);
  connect(reply_, &QNetworkReply::finished, this, &HardenedHttpGet::onFinished);

  // One overall deadline from the start of the request; Qt's transfer timeout is inactivity-based.
  if (deadline_ == nullptr) {
    deadline_ = new QTimer(this);  // NOLINT(cppcoreguidelines-owning-memory): Qt parent owns it
    deadline_->setSingleShot(true);
    deadline_->setTimerType(Qt::PreciseTimer);  // a coarse timer may fire up to 5 % before the deadline
    connect(deadline_, &QTimer::timeout, this, [this] { abortWith(HttpFailure::Timeout); });
  }
  deadline_->start(options_.timeout);
}

void HardenedHttpGet::readFileUrl() {
  QFile file(options_.url.toLocalFile());
  HttpResult result;
  if (!file.open(QIODevice::ReadOnly)) {
    result.failure = HttpFailure::Network;
    result.detail = sanitizeDetail(file.errorString());
    emit finished(result);
    return;
  }
  QByteArray body = file.read(static_cast<qint64>(options_.max_bytes) + 1);
  if (std::cmp_greater(body.size(), options_.max_bytes)) {
    result.failure = HttpFailure::TooLarge;
    emit finished(result);
    return;
  }
  result.status = 200;
  result.body = std::move(body);
  emit finished(result);
}

void HardenedHttpGet::abortWith(HttpFailure failure) {
  if (reply_ == nullptr || abort_failure_ != HttpFailure::None) {
    return;
  }
  abort_failure_ = failure;
  reply_->abort();  // emits finished
}

void HardenedHttpGet::onMetaDataChanged() {
  const int status = reply_->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
  if (options_.complete_on_headers && options_.complete_on_headers(status)) {
    HttpResult result;
    result.status = status;
    result.retry_after = reply_->rawHeader("Retry-After");
    abort();
    emit finished(result);
    return;
  }
  const QVariant length = reply_->header(QNetworkRequest::ContentLengthHeader);
  if (length.isValid() && length.toULongLong() > options_.max_bytes) {
    abortWith(HttpFailure::TooLarge);
  }
}

void HardenedHttpGet::onReadyRead() {
  body_.append(reply_->readAll());
  if (std::cmp_greater(body_.size(), options_.max_bytes)) {  // chunked bodies have no Content-Length
    abortWith(HttpFailure::TooLarge);
  }
}

void HardenedHttpGet::onRedirected(const QUrl& target) {
  if (options_.redirect_allowed && options_.redirect_allowed(target)) {  // part of this request, not a retry
    emit reply_->redirectAllowed();
    return;
  }
  abortWith(HttpFailure::RedirectRejected);
}

void HardenedHttpGet::onFinished() {
  deadline_->stop();
  QNetworkReply* reply = reply_;
  reply_ = nullptr;
  reply->deleteLater();
  HttpResult result;
  if (abort_failure_ != HttpFailure::None) {
    result.failure = std::exchange(abort_failure_, HttpFailure::None);
    body_.clear();
    emit finished(result);
    return;
  }
  const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
  if (detail::classifyReply(status, reply->error()) == detail::HttpReply::NetworkFailure) {
    result.failure = HttpFailure::Network;
    result.detail = sanitizeDetail(reply->errorString());
    body_.clear();
    emit finished(result);
    return;
  }
  body_.append(reply->readAll());
  if (std::cmp_greater(body_.size(), options_.max_bytes)) {
    result.failure = HttpFailure::TooLarge;
    body_.clear();
    emit finished(result);
    return;
  }
  result.status = status;
  result.body = std::exchange(body_, {});
  result.etag = reply->rawHeader("ETag");
  result.last_modified = reply->rawHeader("Last-Modified");
  result.retry_after = reply->rawHeader("Retry-After");
  emit finished(result);
}

}  // namespace holonight_packages_backends
