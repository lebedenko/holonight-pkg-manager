#pragma once

#include <QObject>
#include <QUrl>
#include <QtQmlIntegration/qqmlintegration.h>

#include <functional>

// external-sources-aur (DESIGN 5.7, REQ-F-038): hands a record link to the desktop opener only when it is an https URL
// with a host. It makes no request itself and owns no network manager. The check repeats the three lines of
// AdvisorReportView::isOfferableLink rather than coupling the Explore page to the advisor.
class LinkOpener : public QObject {
  Q_OBJECT
  QML_ELEMENT
  QML_UNCREATABLE("LinkOpener is provided by the application")

 public:
  using Opener = std::function<bool(const QUrl&)>;

  // The default opener is QDesktopServices::openUrl.
  explicit LinkOpener(Opener opener = {}, QObject* parent = nullptr);

  [[nodiscard]] static bool isOpenable(const QUrl& url);
  // Returns false, without calling the opener, for anything but an https URL with a host.
  Q_INVOKABLE bool openIfHttps(const QUrl& url);

 private:
  Opener opener_;
};
