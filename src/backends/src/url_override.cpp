#include "holonight_packages_backends/url_override.h"

#include <QString>

namespace holonight_packages_backends {
namespace {

bool isLoopbackHttp(const QUrl& url) {
  return url.scheme() == u"http" && (url.host() == u"127.0.0.1" || url.host() == u"localhost");
}

}  // namespace

ResolvedUrl resolveUrlOverride(const EnvLookup& env, std::string_view variable_name, std::string_view default_url) {
  const std::optional<std::string> value = env ? env(variable_name) : std::nullopt;
  if (!value.has_value() || value->empty()) {
    const QString fixed = QString::fromUtf8(default_url.data(), static_cast<qsizetype>(default_url.size()));
    return {.url = QUrl(fixed), .rejected = false};
  }
  const QUrl url(QString::fromStdString(*value), QUrl::StrictMode);
  if (url.isValid() && ((url.isLocalFile() && !url.toLocalFile().isEmpty()) || isLoopbackHttp(url))) {
    return {.url = url, .rejected = false};
  }
  return {.url = {}, .rejected = true};
}

}  // namespace holonight_packages_backends
