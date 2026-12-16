#pragma once

#include "holonight_packages_domain/batch_pipeline.h"

#include <QDBusMessage>
#include <QDBusPendingCall>
#include <QObject>
#include <QString>

#include <functional>
#include <memory>

class DBusOwnerTracker;

// aur-bulk-update DESIGN 5.1, 5.4: the GUI's BatchPipelinePort over org.holonight.Packages1.Batches, and the only GUI
// code that calls that interface. Every call is asynchronous (REQ-NF-001) with the timeout of its class; a timeout is
// PipelineFailure::Timeout, an unknown outcome. It follows the owner of org.holonight.Packages1: a new owner is read
// with GetAll, and only ProtocolVersion 1 makes batches available; then BatchChanged is followed. No call starts the
// service, except ListCandidates, the first call of the user's action.
class DBusBatchesClient final : public QObject, public holonight_packages_domain::BatchPipelinePort {
  Q_OBJECT

 public:
  struct Timeouts {
    int status_ms = 10'000;  // ListCandidates, Get, List, GetCleanup, DismissCleanup
    int begin_ms = 120'000;  // Begin: the sandbox probe
    int call_ms = 30'000;    // Plan, Decide, Continue, StartBuilds, End, BeginInstall, EndInstall, Discard
    int cancel_ms = 60'000;  // Skip, Cancel: the unit stop waits up to 40 s
  };

  // The call transport; tests record each message with its timeout and answer it.
  using Sender = std::function<QDBusPendingCall(const QDBusMessage& message, int timeout_ms)>;

  explicit DBusBatchesClient(std::shared_ptr<DBusOwnerTracker> tracker, Sender sender = {}, QObject* parent = nullptr);
  DBusBatchesClient(std::shared_ptr<DBusOwnerTracker> tracker, Sender sender, Timeouts timeouts,
                    QObject* parent = nullptr);
  ~DBusBatchesClient() override;
  DBusBatchesClient(const DBusBatchesClient&) = delete;
  DBusBatchesClient& operator=(const DBusBatchesClient&) = delete;
  DBusBatchesClient(DBusBatchesClient&&) = delete;
  DBusBatchesClient& operator=(DBusBatchesClient&&) = delete;

  [[nodiscard]] const Timeouts& timeouts() const noexcept { return timeouts_; }

  void setEvents(Events events) override { events_ = std::move(events); }
  [[nodiscard]] bool available() const override { return available_; }

  void listCandidates(Done<std::vector<holonight_packages_domain::CandidateSummary>> done) override;
  void begin(const std::vector<std::string>& pkgbases, Done<holonight_packages_domain::BatchBeginReply> done) override;
  void plan(const holonight_packages_domain::BatchRef& batch,
            Done<holonight_packages_domain::BuildResult> done) override;
  void decide(const holonight_packages_domain::BatchRef& batch, const std::string& pkgbase,
              holonight_packages_domain::MemberDecision decision, const std::string& commit,
              Done<holonight_packages_domain::BuildResult> done) override;
  void continueReview(const holonight_packages_domain::BatchRef& batch,
                      Done<holonight_packages_domain::BatchContinueReply> done) override;
  void startBuilds(const holonight_packages_domain::BatchRef& batch,
                   Done<holonight_packages_domain::BuildResult> done) override;
  void end(const holonight_packages_domain::BatchRef& batch, holonight_packages_domain::BatchEndReason reason,
           Done<holonight_packages_domain::BuildResult> done) override;
  void skip(const holonight_packages_domain::BatchRef& batch,
            Done<holonight_packages_domain::BuildResult> done) override;
  void cancel(const holonight_packages_domain::BatchRef& batch,
              Done<holonight_packages_domain::BuildResult> done) override;
  void get(const holonight_packages_domain::BatchRef& batch,
           Done<holonight_packages_domain::BatchGetReply> done) override;
  void list(Done<std::vector<holonight_packages_domain::BatchSummary>> done) override;
  void beginInstall(const holonight_packages_domain::BatchRef& batch, const std::vector<std::string>& pkgbases,
                    Done<holonight_packages_domain::BuildBeginInstallReply> done) override;
  void endInstall(const holonight_packages_domain::BatchRef& batch, holonight_packages_domain::BatchInstallEnd end,
                  Done<holonight_packages_domain::BuildResult> done) override;
  void discard(const holonight_packages_domain::BatchRef& batch,
               Done<holonight_packages_domain::BuildResult> done) override;
  void cleanup(const holonight_packages_domain::BatchRef& batch, Done<std::vector<std::string>> done) override;
  void dismissCleanup(const holonight_packages_domain::BatchRef& batch, Done<void> done) override;

 private slots:
  void onBatchChanged(const QDBusMessage& message);

 private:
  template <typename T>
  using Decoder = std::function<std::expected<T, holonight_packages_domain::PipelineFailure>(const QDBusMessage&)>;

  template <typename T>
  void call(const QString& method, const QVariantList& arguments, int timeout_ms, bool auto_start,
            const Decoder<T>& decode, Done<T> done);
  template <typename T>
  void refuse(Done<T> done, holonight_packages_domain::PipelineFailure failure);
  void result(const QString& method, const QVariantList& arguments, int timeout_ms,
              Done<holonight_packages_domain::BuildResult> done);

  void onOwnerChanged();
  void setAvailable(bool available);
  void subscribe();
  void unsubscribe();
  [[nodiscard]] QDBusMessage methodCall(const QString& method, const QVariantList& arguments) const;
  void send(const QDBusMessage& message, int timeout_ms, std::function<void(const QDBusMessage&)> done);

  std::shared_ptr<DBusOwnerTracker> tracker_;
  Sender sender_;
  Timeouts timeouts_;
  Events events_;
  bool available_ = false;
  QString subscribed_owner_;
};
