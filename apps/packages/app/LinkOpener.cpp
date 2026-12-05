#include "LinkOpener.h"

#include <QDesktopServices>

#include <utility>

LinkOpener::LinkOpener(Opener opener, QObject* parent) : QObject(parent), opener_(std::move(opener)) {
  if (!opener_) {
    opener_ = [](const QUrl& url) { return QDesktopServices::openUrl(url); };
  }
}

bool LinkOpener::isOpenable(const QUrl& url) {
  return url.isValid() && url.scheme() == QStringLiteral("https") && !url.host().isEmpty();
}

bool LinkOpener::openIfHttps(const QUrl& url) { return isOpenable(url) && opener_(url); }
