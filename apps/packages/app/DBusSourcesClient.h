#pragma once

#include "SourcesClient.h"

#include <QDBusMessage>
#include <QDBusPendingCall>

#include <functional>
#include <memory>

class DBusOwnerTracker;

// external-sources-aur (DESIGN 5.2, 5.7, D-21): SourcesClient over the session bus. Follows the owner of
// org.holonight.Packages1; reads ProtocolVersion and ListSources when an owner appears and follows SourcesChanged.
// Every call is asynchronous with a 20 s timeout and does not start the service, except the one ListSources that
// activate() sends while no owner exists. Anything that is not a version-1 Sources interface reads as "no sources
// service": no descriptors and no error text.
class DBusSourcesClient final : public SourcesClient {
  Q_OBJECT

 public:
  static constexpr int kCallTimeoutMs = 20'000;

  // The call transport; tests record each message (and its auto-start flag) and forward it.
  using Sender = std::function<QDBusPendingCall(const QDBusMessage&)>;

  explicit DBusSourcesClient(std::shared_ptr<DBusOwnerTracker> tracker, Sender sender = {}, QObject* parent = nullptr);
  ~DBusSourcesClient() override;
  DBusSourcesClient(const DBusSourcesClient&) = delete;
  DBusSourcesClient& operator=(const DBusSourcesClient&) = delete;
  DBusSourcesClient(DBusSourcesClient&&) = delete;
  DBusSourcesClient& operator=(DBusSourcesClient&&) = delete;

  [[nodiscard]] std::vector<holonight_packages_domain::SourceDescriptor> descriptors() const override {
    return descriptors_;
  }
  void activate() override;
  quint64 search(const QString& source, const QString& query) override;
  quint64 details(const QString& source, const QString& record_id) override;

 private slots:
  void onSourcesChanged(const QDBusMessage& message);

 private:
  void onOwnerChanged();
  void listSources(bool auto_start);
  void setDescriptors(std::vector<holonight_packages_domain::SourceDescriptor> descriptors);
  [[nodiscard]] QDBusMessage methodCall(const QString& method, const QVariantList& arguments) const;
  void send(const QDBusMessage& message, std::function<void(const QDBusMessage&)> done);
  void subscribe();
  void unsubscribe();

  std::shared_ptr<DBusOwnerTracker> tracker_;
  Sender sender_;
  std::vector<holonight_packages_domain::SourceDescriptor> descriptors_;
  QString subscribed_owner_;
  quint64 next_token_ = 0;
  bool activation_sent_ = false;
};
