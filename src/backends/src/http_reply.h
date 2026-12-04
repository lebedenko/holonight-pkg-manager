#pragma once

#include <QNetworkReply>

#include <cstdint>

namespace holonight_packages_backends::detail {

// external-sources-aur (DESIGN 5.4): whether a finished reply carries an HTTP response the caller may judge by its
// status, or failed in transport. A 200 or 304 with a transport error (a truncated body, a closed connection) is a
// transport failure; another status counts as a response unless Qt reports a connection-level error.
enum class HttpReply : std::uint8_t { Response, NetworkFailure };

[[nodiscard]] constexpr HttpReply classifyReply(int status, QNetworkReply::NetworkError error) {
  if (status == 200 || status == 304) {
    return error == QNetworkReply::NoError ? HttpReply::Response : HttpReply::NetworkFailure;
  }
  if (status != 0 && (error == QNetworkReply::NoError || error >= QNetworkReply::ContentAccessDenied)) {
    return HttpReply::Response;
  }
  return HttpReply::NetworkFailure;
}

}  // namespace holonight_packages_backends::detail
