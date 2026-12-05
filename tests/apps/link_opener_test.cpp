// external-sources-aur T-033 (REQ-F-001, REQ-F-038): record links reach the desktop opener only as https URLs.
#include "LinkOpener.h"

#include <QCoreApplication>
#include <QNetworkAccessManager>

#include <array>
#include <gtest/gtest.h>
#include <vector>

namespace {

TEST(LinkOpenerTest, OpensOnlyHttpsAndMakesNoRequest) {
  std::vector<QUrl> opened;
  LinkOpener opener([&](const QUrl& url) {
    opened.push_back(url);
    return true;
  });

  EXPECT_TRUE(opener.openIfHttps(QUrl(QStringLiteral("https://aur.archlinux.org/packages/yay"))));
  const auto rejected_urls = std::to_array<const char*>({
      "http://aur.archlinux.org/packages/yay",
      "file:///etc/passwd",
      "https://",
      "javascript:alert(1)",
      "aur.archlinux.org/packages/yay",
      "",
  });
  for (const char* rejected : rejected_urls) {
    EXPECT_FALSE(opener.openIfHttps(QUrl(QString::fromLatin1(rejected)))) << rejected;
  }

  ASSERT_EQ(opened.size(), 1U);
  EXPECT_EQ(opened.front(), QUrl(QStringLiteral("https://aur.archlinux.org/packages/yay")));
  // The opener owns no network manager, so handing over a link cannot make a request of its own.
  EXPECT_TRUE(opener.findChildren<QNetworkAccessManager*>().isEmpty());
}

}  // namespace
