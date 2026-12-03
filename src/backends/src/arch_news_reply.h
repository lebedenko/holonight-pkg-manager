#pragma once

#include <QNetworkReply>

#include <cstdint>

namespace holonight_packages_backends::detail {

enum class NewsReply : std::uint8_t { Feed, NotModified, HttpFailure, NetworkFailure };

[[nodiscard]] constexpr NewsReply classifyNewsReply(int status, QNetworkReply::NetworkError error,
                                                    bool conditional_sent) {
  if (status == 200 || status == 304) {
    if (error != QNetworkReply::NoError) {
      return NewsReply::NetworkFailure;
    }
    if (status == 200) {
      return NewsReply::Feed;
    }
    return conditional_sent ? NewsReply::NotModified : NewsReply::HttpFailure;
  }
  if (status != 0 && (error == QNetworkReply::NoError || error >= QNetworkReply::ContentAccessDenied)) {
    return NewsReply::HttpFailure;
  }
  return NewsReply::NetworkFailure;
}

}  // namespace holonight_packages_backends::detail
