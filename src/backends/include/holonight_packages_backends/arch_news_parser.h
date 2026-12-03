#pragma once

#include "holonight_packages_domain/arch_news.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <string_view>
#include <vector>

namespace holonight_packages_backends {

// arch-news-matching (DESIGN 5.1, REQ-F-042..046): the Arch News RSS parser. Pure over bytes; one QXmlStreamReader.
enum class NewsParseError : std::uint8_t { NotXml, DtdNotAllowed, NoItems, MissingField, BadDate, TooManyItems };

// "malformed XML", "DOCTYPE not allowed", ...: the reason part of lastError ("malformed feed: <reason>").
[[nodiscard]] std::string_view parseErrorText(NewsParseError error) noexcept;

// Reads only rss/channel/item/{guid,title,link,pubDate} (no namespace); every other element, the description
// included, is skipped and never stored (REQ-F-013). Any DOCTYPE is rejected, so no entity is ever declared or
// resolved (REQ-F-045). A bad item rejects the whole feed: partial feeds are not merged (REQ-F-042).
[[nodiscard]] std::expected<std::vector<holonight_packages_domain::NewsItem>, NewsParseError> parseArchNewsFeed(
    std::span<const std::byte> document);

}  // namespace holonight_packages_backends
