#pragma once

#include "http_reply.h"

#include <QNetworkReply>

#include <cstdint>

namespace holonight_packages_backends::detail {

enum class NewsReply : std::uint8_t { Feed, NotModified, HttpFailure, NetworkFailure };

// The news meaning of an HTTP status on top of the shared transport classification (external-sources-aur D-2): a 304
// counts as "not modified" only when the request was conditional.
[[nodiscard]] constexpr NewsReply newsReplyForStatus(int status, bool conditional_sent) {
  if (status == 200) {
    return NewsReply::Feed;
  }
  if (status == 304 && conditional_sent) {
    return NewsReply::NotModified;
  }
  return NewsReply::HttpFailure;
}

[[nodiscard]] constexpr NewsReply classifyNewsReply(int status, QNetworkReply::NetworkError error,
                                                    bool conditional_sent) {
  if (classifyReply(status, error) == HttpReply::NetworkFailure) {
    return NewsReply::NetworkFailure;
  }
  return newsReplyForStatus(status, conditional_sent);
}

}  // namespace holonight_packages_backends::detail
