// arch-news-matching REQ-F-013, 042, 044, 045, 046: the Arch News RSS parser.
#include "holonight_packages_backends/arch_news_parser.h"

#include <QTemporaryDir>

#include <chrono>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>
#include <span>
#include <sstream>
#include <string>
#include <vector>

#ifndef HOLONIGHT_TEST_FIXTURES_DIR
#error "HOLONIGHT_TEST_FIXTURES_DIR must point at tests/fixtures"
#endif

namespace holonight_packages_backends {
namespace {

namespace fs = std::filesystem;
using holonight_packages_domain::NewsItem;
using holonight_packages_domain::NewsTime;

std::expected<std::vector<NewsItem>, NewsParseError> parse(const std::string& document) {
  return parseArchNewsFeed(std::as_bytes(std::span(document.data(), document.size())));
}

std::string slurp(const fs::path& path) {
  std::ifstream input(path, std::ios::binary);
  std::stringstream buffer;
  buffer << input.rdbuf();
  return buffer.str();
}

std::string itemXml(const std::string& guid, const std::string& title, const std::string& pub_date,
                    const std::string& extra = {}) {
  return "<item><title>" + title + "</title><link>https://archlinux.org/news/" + guid + "/</link>" +
         "<description>&lt;p&gt;BODY-MARKER-7431&lt;/p&gt;</description>" + extra + "<pubDate>" + pub_date +
         "</pubDate><guid isPermaLink=\"false\">" + guid + "</guid></item>";
}

std::string feed(const std::string& items) {
  return R"(<?xml version="1.0" encoding="utf-8"?><rss version="2.0" xmlns:dc="http://purl.org/dc/elements/1.1/">)"
         R"(<channel><title>Arch Linux: Recent news updates</title><link>https://archlinux.org/news/</link>)" +
         items + "</channel></rss>";
}

constexpr const char* kDate = "Wed, 21 Oct 2026 13:58:42 +0000";

TEST(ArchNewsParser, RealFeedParses) {
  const auto items = parse(slurp(fs::path(HOLONIGHT_TEST_FIXTURES_DIR) / "arch-news/real-feed.xml"));
  ASSERT_TRUE(items.has_value()) << parseErrorText(items.error());
  ASSERT_EQ(items->size(), 10U);
  const NewsItem& first = items->front();
  EXPECT_EQ(first.title,
            "Update to php \u2265 8.5.12 and/or php-legacy \u2265 8.3.36 to prevent remote code execution");
  EXPECT_EQ(first.link,
            "https://archlinux.org/news/update-to-php-8512-andor-php-legacy-8336-to-prevent-remote-code-execution/");
  EXPECT_EQ(first.guid,
            "tag:archlinux.org,2026-10-21:/news/"
            "update-to-php-8512-andor-php-legacy-8336-to-prevent-remote-code-execution/");
  // Wed, 21 Oct 2026 13:58:42 +0000
  EXPECT_EQ(first.published, std::chrono::sys_days{std::chrono::year{2026} / 10 / 21} + std::chrono::hours{13} +
                                 std::chrono::minutes{58} + std::chrono::seconds{42});
  EXPECT_EQ(items->back().title,
            "NVIDIA 590 driver drops Pascal and lower support; main packages switch to Open Kernel Modules");
}

TEST(ArchNewsParser, DateIsConvertedToUtc) {
  const auto items = parse(feed(itemXml("a", "x", "Wed, 21 Oct 2026 15:58:42 +0200")));
  ASSERT_TRUE(items.has_value());
  EXPECT_EQ(items->front().published, std::chrono::sys_days{std::chrono::year{2026} / 10 / 21} +
                                          std::chrono::hours{13} + std::chrono::minutes{58} + std::chrono::seconds{42});
}

TEST(ArchNewsParser, DescriptionIsNeverStored) {
  const auto items = parse(feed(itemXml("a", "glibc &amp; friends", kDate, "<dc:creator>someone</dc:creator>")));
  ASSERT_TRUE(items.has_value());
  ASSERT_EQ(items->size(), 1U);
  const NewsItem& item = items->front();
  EXPECT_EQ(item.title, "glibc & friends");
  for (const std::string& field : {item.guid, item.title, item.link}) {
    EXPECT_EQ(field.find("BODY-MARKER-7431"), std::string::npos);
    EXPECT_EQ(field.find("someone"), std::string::npos);
  }
}

TEST(ArchNewsParser, CdataTitleAndWhitespaceAreTrimmed) {
  const auto items = parse(feed(itemXml("a", "  <![CDATA[glibc <2.41> news]]>  ", kDate)));
  ASSERT_TRUE(items.has_value());
  EXPECT_EQ(items->front().title, "glibc <2.41> news");
}

TEST(ArchNewsParser, FourFailureFixturesKeepTheCache) {
  // The parser returns an error and no items; the fetcher then keeps the stored items (REQ-F-005, ArchNewsFetcher).
  EXPECT_EQ(parse(feed(itemXml("a", "x", kDate)).substr(0, 200)).error(), NewsParseError::NotXml);
  EXPECT_EQ(parse(feed("")).error(), NewsParseError::NoItems);
  EXPECT_EQ(
      parse(feed("<item><title>x</title><link>https://l/</link><pubDate>" + std::string(kDate) + "</pubDate></item>"))
          .error(),
      NewsParseError::MissingField);
  EXPECT_EQ(parse(feed(itemXml("a", "x", "yesterday"))).error(), NewsParseError::BadDate);
}

TEST(ArchNewsParser, OneBadItemRejectsTheWholeFeed) {
  EXPECT_EQ(parse(feed(itemXml("a", "x", kDate) + itemXml("b", "", kDate))).error(), NewsParseError::MissingField);
  EXPECT_EQ(parse(feed(itemXml("a", std::string(513, 't'), kDate))).error(), NewsParseError::MissingField);
}

TEST(ArchNewsParser, EmptyAndNonRssDocumentsAreRejected) {
  EXPECT_EQ(parse("").error(), NewsParseError::NotXml);
  EXPECT_EQ(parse("not xml at all").error(), NewsParseError::NotXml);
  EXPECT_EQ(parse(R"(<?xml version="1.0"?><feed>)" + itemXml("a", "x", kDate) + "</feed>").error(),
            NewsParseError::NoItems);
  // An item outside a channel is not a news item.
  EXPECT_EQ(parse(R"(<rss version="2.0">)" + itemXml("a", "x", kDate) + "</rss>").error(), NewsParseError::NoItems);
}

TEST(ArchNewsParser, TooManyItemsAreRejected) {
  std::string items;
  for (std::size_t index = 0; index <= holonight_packages_domain::kMaxFeedItems; ++index) {
    items += itemXml("g" + std::to_string(index), "x", kDate);
  }
  EXPECT_EQ(parse(feed(items)).error(), NewsParseError::TooManyItems);
}

TEST(ArchNewsParser, ExternalEntityIsNotResolvedAndFileNotOpened) {
  QTemporaryDir directory;
  ASSERT_TRUE(directory.isValid());
  const fs::path marker = fs::path(directory.path().toStdString()) / "marker.txt";
  std::ofstream(marker) << "SECRET-MARKER-5512";
  const std::string document = R"(<?xml version="1.0"?><!DOCTYPE rss [<!ENTITY leak SYSTEM "file://)" +
                               marker.string() + R"(">]><rss version="2.0"><channel>)" + itemXml("a", "&leak;", kDate) +
                               "</channel></rss>";
  const auto items = parse(document);
  ASSERT_FALSE(items.has_value());
  EXPECT_EQ(items.error(), NewsParseError::DtdNotAllowed);
}

TEST(ArchNewsParser, EntityExpansionIsRejected) {
  // A "billion laughs" document: refused at the DOCTYPE, before any entity is declared.
  std::string declarations = R"(<!ENTITY e0 "lol">)";
  for (int level = 1; level < 10; ++level) {
    std::string body;
    for (int copy = 0; copy < 10; ++copy) {
      body += "&e" + std::to_string(level - 1) + ";";
    }
    declarations += "<!ENTITY e" + std::to_string(level) + " \"" + body + "\">";
  }
  const std::string document = R"(<?xml version="1.0"?><!DOCTYPE rss [)" + declarations +
                               R"(]><rss version="2.0"><channel>)" + itemXml("a", "&e9;", kDate) + "</channel></rss>";
  EXPECT_EQ(parse(document).error(), NewsParseError::DtdNotAllowed);
}

TEST(ArchNewsParser, ErrorTextsNameTheReason) {
  EXPECT_EQ(parseErrorText(NewsParseError::NotXml), "malformed XML");
  EXPECT_EQ(parseErrorText(NewsParseError::DtdNotAllowed), "DOCTYPE not allowed");
}

}  // namespace
}  // namespace holonight_packages_backends
