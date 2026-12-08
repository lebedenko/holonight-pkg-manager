#pragma once

#include "holonight_packages_domain/build_pipeline.h"

#include <QDBusMessage>
#include <QDBusPendingCall>
#include <QObject>
#include <QString>

#include <functional>
#include <memory>

class DBusOwnerTracker;

// aur-build-workflow DESIGN 5.1, 5.7: the GUI's BuildPipelinePort over org.holonight.Packages1.Builds, and the only
// GUI code that calls that interface. Every call is asynchronous (REQ-NF-001) with the timeout of its class
// (REQ-NF-002); a timeout is PipelineFailure::Timeout, an unknown outcome. It follows the owner of
// org.holonight.Packages1: a new owner is read with GetAll, and only ProtocolVersion 1 makes builds available; then
// StateChanged and the targeted LogLine are followed. No call starts the service, except CheckToolchain, the first
// call of a user action (the service is D-Bus activated).
class DBusBuildsClient final : public QObject, public holonight_packages_domain::BuildPipelinePort {
  Q_OBJECT

 public:
  struct Timeouts {
    int status_ms = 10'000;  // list, attach, artifacts, cleanup, approve, discard, install bookkeeping
    int plan_ms = 120'000;   // Plan: clone and dependency planning
    int review_ms = 30'000;  // GetReviewFiles, GetReviewText
    int start_ms = 120'000;  // Start: export, verify, unit start
    int cancel_ms = 60'000;  // Cancel: the unit stop waits up to 40 s
  };

  // The call transport; tests record each message with its timeout and answer it.
  using Sender = std::function<QDBusPendingCall(const QDBusMessage& message, int timeout_ms)>;

  explicit DBusBuildsClient(std::shared_ptr<DBusOwnerTracker> tracker, Sender sender = {}, QObject* parent = nullptr);
  DBusBuildsClient(std::shared_ptr<DBusOwnerTracker> tracker, Sender sender, Timeouts timeouts,
                   QObject* parent = nullptr);
  ~DBusBuildsClient() override;
  DBusBuildsClient(const DBusBuildsClient&) = delete;
  DBusBuildsClient& operator=(const DBusBuildsClient&) = delete;
  DBusBuildsClient(DBusBuildsClient&&) = delete;
  DBusBuildsClient& operator=(DBusBuildsClient&&) = delete;

  [[nodiscard]] const Timeouts& timeouts() const noexcept { return timeouts_; }

  void setEvents(Events events) override { events_ = std::move(events); }
  [[nodiscard]] bool available() const override { return available_; }

  void checkToolchain(Done<std::vector<std::string>> done) override;
  void plan(const std::string& pkgname, holonight_packages_domain::BuildKind intent,
            Done<holonight_packages_domain::BuildPlanReply> done) override;
  void reviewPlan(const holonight_packages_domain::BuildRef& build,
                  Done<holonight_packages_domain::BuildPlanReply> done) override;
  void reviewFiles(const holonight_packages_domain::BuildRef& build,
                   Done<holonight_packages_domain::BuildReviewFilesReply> done) override;
  void reviewText(const holonight_packages_domain::BuildRef& build, std::uint32_t index, bool diff,
                  Done<holonight_packages_domain::BuildReviewTextReply> done) override;
  void approve(const holonight_packages_domain::BuildRef& build, const std::string& commit,
               Done<holonight_packages_domain::BuildResult> done) override;
  void start(const holonight_packages_domain::BuildRef& build,
             Done<holonight_packages_domain::BuildResult> done) override;
  void cancel(const holonight_packages_domain::BuildRef& build,
              Done<holonight_packages_domain::BuildResult> done) override;
  void attach(const holonight_packages_domain::BuildRef& build, std::uint64_t after,
              Done<holonight_packages_domain::BuildAttachReply> done) override;
  void detach(const holonight_packages_domain::BuildRef& build, Done<void> done) override;
  void list(Done<std::vector<holonight_packages_domain::BuildSummary>> done) override;
  void artifacts(const holonight_packages_domain::BuildRef& build,
                 Done<holonight_packages_domain::BuildArtifactsReply> done) override;
  void beginInstall(const holonight_packages_domain::BuildRef& build, const std::vector<std::string>& selected,
                    Done<holonight_packages_domain::BuildBeginInstallReply> done) override;
  void endInstall(const holonight_packages_domain::BuildRef& build, holonight_packages_domain::InstallOutcome outcome,
                  Done<holonight_packages_domain::BuildResult> done) override;
  void discard(const holonight_packages_domain::BuildRef& build,
               Done<holonight_packages_domain::BuildResult> done) override;
  void cleanup(const holonight_packages_domain::BuildRef& build, Done<std::vector<std::string>> done) override;
  void dismissCleanup(const holonight_packages_domain::BuildRef& build, Done<void> done) override;

 private slots:
  void onStateChanged(const QDBusMessage& message);
  void onLogLine(const QDBusMessage& message);

 private:
  // A decoded reply, or why there is none.
  template <typename T>
  using Decoder = std::function<std::expected<T, holonight_packages_domain::PipelineFailure>(const QDBusMessage&)>;

  template <typename T>
  void call(const QString& method, const QVariantList& arguments, int timeout_ms, bool auto_start,
            const Decoder<T>& decode, Done<T> done);
  template <typename T>
  void refuse(Done<T> done, holonight_packages_domain::PipelineFailure failure);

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
