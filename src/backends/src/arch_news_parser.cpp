#include "holonight_packages_backends/arch_news_parser.h"

#include <QByteArray>
#include <QDateTime>
#include <QString>
#include <QXmlStreamReader>

#include <chrono>
#include <optional>
#include <string>
#include <utility>

namespace holonight_packages_backends {
namespace {

using holonight_packages_domain::NewsItem;
using holonight_packages_domain::NewsTime;

constexpr int kEntityExpansionLimit = 1024;  // defence in depth; no DTD is accepted anyway (D-11)

struct RawItem {
  std::optional<std::string> guid;
  std::optional<std::string> title;
  std::optional<std::string> link;
  std::optional<QString> pub_date;
};

std::optional<NewsTime> parsePubDate(const QString& text) {
  const QDateTime parsed = QDateTime::fromString(text, Qt::RFC2822Date);
  if (!parsed.isValid()) {
    return std::nullopt;
  }
  return NewsTime{std::chrono::seconds{parsed.toSecsSinceEpoch()}};
}

std::expected<NewsItem, NewsParseError> finishItem(RawItem raw) {
  const auto fits = [](const std::optional<std::string>& field, std::size_t max_bytes) {
    return field.has_value() && !field->empty() && field->size() <= max_bytes;
  };
  if (!fits(raw.guid, holonight_packages_domain::kMaxNewsGuidBytes) ||
      !fits(raw.title, holonight_packages_domain::kMaxNewsTitleBytes) ||
      !fits(raw.link, holonight_packages_domain::kMaxNewsLinkBytes) || !raw.pub_date.has_value()) {
    return std::unexpected(NewsParseError::MissingField);
  }
  const auto published = parsePubDate(*raw.pub_date);
  if (!published) {
    return std::unexpected(NewsParseError::BadDate);
  }
  return NewsItem{.guid = std::move(*raw.guid),
                  .title = std::move(*raw.title),
                  .link = std::move(*raw.link),
                  .published = *published};
}

class FeedReader {
 public:
  explicit FeedReader(const QByteArray& bytes) : reader_(bytes) {
    reader_.setEntityExpansionLimit(kEntityExpansionLimit);
  }

  std::expected<std::vector<NewsItem>, NewsParseError> read() {
    std::vector<NewsItem> items;
    int depth = 0;  // 1 = rss, 2 = channel
    bool in_rss = false;
    bool in_channel = false;
    while (!reader_.atEnd()) {
      const QXmlStreamReader::TokenType token = reader_.readNext();
      if (token == QXmlStreamReader::DTD) {
        return std::unexpected(NewsParseError::DtdNotAllowed);
      }
      if (token == QXmlStreamReader::EndElement) {
        --depth;
        in_channel = in_channel && depth >= 2;
        in_rss = in_rss && depth >= 1;
        continue;
      }
      if (token != QXmlStreamReader::StartElement) {
        continue;
      }
      ++depth;
      const bool plain = reader_.namespaceUri().isEmpty();
      const QStringView name = reader_.name();
      if (depth == 1 && plain && name == u"rss") {
        in_rss = true;
      } else if (depth == 2 && in_rss && plain && name == u"channel") {
        in_channel = true;
      } else if (depth == 3 && in_channel && plain && name == u"item") {
        auto item = readItem();
        --depth;  // readItem consumed the item's end element
        if (!item) {
          return std::unexpected(item.error());
        }
        if (items.size() == holonight_packages_domain::kMaxFeedItems) {
          return std::unexpected(NewsParseError::TooManyItems);
        }
        items.push_back(std::move(*item));
      } else if (depth >= 2) {
        reader_.skipCurrentElement();
        --depth;
      }
    }
    if (reader_.hasError()) {
      return std::unexpected(NewsParseError::NotXml);
    }
    if (items.empty()) {
      return std::unexpected(NewsParseError::NoItems);
    }
    return items;
  }

 private:
  // At the item's start element; returns at its end element.
  std::expected<NewsItem, NewsParseError> readItem() {
    RawItem raw;
    while (reader_.readNextStartElement()) {
      if (!reader_.namespaceUri().isEmpty()) {
        reader_.skipCurrentElement();
        continue;
      }
      const QStringView name = reader_.name();
      std::optional<std::string>* target = nullptr;
      if (name == u"guid") {
        target = &raw.guid;
      } else if (name == u"title") {
        target = &raw.title;
      } else if (name == u"link") {
        target = &raw.link;
      } else if (name == u"pubDate") {
        raw.pub_date = reader_.readElementText(QXmlStreamReader::ErrorOnUnexpectedElement).trimmed();
        continue;
      } else {
        reader_.skipCurrentElement();  // description, dc:creator, ...: never stored
        continue;
      }
      *target = reader_.readElementText(QXmlStreamReader::ErrorOnUnexpectedElement).trimmed().toStdString();
    }
    if (reader_.hasError()) {
      return std::unexpected(reader_.tokenType() == QXmlStreamReader::DTD ? NewsParseError::DtdNotAllowed
                                                                          : NewsParseError::NotXml);
    }
    return finishItem(std::move(raw));
  }

  QXmlStreamReader reader_;
};

}  // namespace

std::string_view parseErrorText(NewsParseError error) noexcept {
  switch (error) {
    case NewsParseError::NotXml:
      return "malformed XML";
    case NewsParseError::DtdNotAllowed:
      return "DOCTYPE not allowed";
    case NewsParseError::NoItems:
      return "no news items";
    case NewsParseError::MissingField:
      return "an item lacks a guid, title, link or publication date";
    case NewsParseError::BadDate:
      return "an item has an invalid publication date";
    case NewsParseError::TooManyItems:
      return "too many items";
  }
  return "unknown error";
}

std::expected<std::vector<NewsItem>, NewsParseError> parseArchNewsFeed(std::span<const std::byte> document) {
  if (document.empty()) {
    return std::unexpected(NewsParseError::NotXml);  // REQ-F-044
  }
  // QXmlStreamReader keeps a reference-counted copy; the input span need not outlive the call.
  const QByteArray bytes(
      reinterpret_cast<const char*>(document.data()),  // NOLINT(cppcoreguidelines-pro-type-reinterpret-cast)
      static_cast<qsizetype>(document.size()));
  return FeedReader(bytes).read();
}

}  // namespace holonight_packages_backends
