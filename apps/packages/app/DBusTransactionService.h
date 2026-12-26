#pragma once

#include "holonight_packages_domain/transaction_service.h"

#include <QDBusConnection>
#include <QFutureWatcher>
#include <QObject>
#include <QString>

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

class DBusOwnerTracker;

// The QDBus implementation of the TransactionService port: the only code in the GUI that calls the package helper
// (REQ-F-040). Every call is asynchronous (REQ-F-043), the three calls and the Progress subscription share one bus
// connection (a plan belongs to the connection that prepared it), and every reply is decoded by helper_wire so no raw
// helper string reaches the caller.
class DBusTransactionService final : public QObject, public holonight_packages_domain::TransactionService {
  Q_OBJECT

 public:
  static constexpr const char* kServiceName = "org.holonight.PackageHelper1";
  static constexpr const char* kObjectPath = "/org/holonight/PackageHelper1";
  static constexpr const char* kInterfaceName = "org.holonight.PackageHelper1.Transactions";

  // Production defaults (REQ-F-041, REQ-F-042). Tests inject shorter values through the constructor only.
  struct Timeouts {
    int prepare_ms = 30'000;           // helper XML: "above 10 seconds"
    int execute_ms = 3'600'000;        // helper XML: "at least one hour"
    int cancel_ms = -1;                // QtDBus default (25 s); deliberately not the one-hour value
    int upgrade_prepare_ms = 600'000;  // helper XML: "a call timeout of 10 minutes" (system-upgrade REQ-F-003)
    int prepare_local_ms = 120'000;    // PrepareLocalPlan copies and checks the files (aur-build-workflow 5.6)
    int probe_ms = -1;
  };
  using ConnectionFactory = std::function<QDBusConnection()>;

  // Production: DBusTransactionService(factory). Tests inject shorter timeouts through the second constructor.
  explicit DBusTransactionService(ConnectionFactory connect, QObject* parent = nullptr);
  DBusTransactionService(ConnectionFactory connect, Timeouts timeouts, QObject* parent = nullptr);
  ~DBusTransactionService() override;

  DBusTransactionService(const DBusTransactionService&) = delete;
  DBusTransactionService& operator=(const DBusTransactionService&) = delete;
  DBusTransactionService(DBusTransactionService&&) = delete;
  DBusTransactionService& operator=(DBusTransactionService&&) = delete;

  void setCapabilityInvalidatedHandler(const std::function<void()>& handler) override;
  void setProgressHandler(ProgressHandler handler) override;
  void preparePlan(const holonight_packages_domain::PlanRequest& request, PrepareDone done) override;
  void execute(const std::string& plan_id, ExecuteDone done) override;
  void cancel(const std::string& plan_id, CancelDone done) override;
  void queryIdle(const std::function<void(bool)>& done) override;
  void queryProtocolVersion(holonight_packages_domain::ProbeMode mode, VersionDone done) override;
  // GetPlanTotals, to the owner that prepared the plan when it is known, never starting the helper.
  void planTotals(const std::string& plan_id, const TotalsDone& done) override;

  [[nodiscard]] const Timeouts& timeouts() const noexcept { return timeouts_; }
  // The match rule the Progress subscription installs (QtDBus does not expose the installed rule).
  [[nodiscard]] static QString progressMatchRule();
  // Headless diagnostics only. Never activates the service; empty means unavailable or an older helper.
  [[nodiscard]] static QString runningBuildId(const QDBusConnection& connection);

 private slots:
  void onProgress(const QString& plan_id, const QString& phase, uint current, uint total, const QString& item,
                  const QDBusMessage& message);
  // deterministic-advisor: the facts the helper sends just before the Execute reply (DESIGN 6).
  void onExecutionFacts(const QDBusMessage& message);

 private:
  // Connects lazily on the first use and subscribes to Progress once. Empty when no bus connection exists.
  void withConnection(std::function<void()> operation);
  void onConnected();
  void findVersionOwner(holonight_packages_domain::ProbeMode mode, VersionDone done, bool may_activate);
  void readVersion(const QString& owner, holonight_packages_domain::ProbeMode mode, VersionDone done,
                   quint64 generation, bool owner_was_unknown);
  [[nodiscard]] static QDBusMessage call(const QString& method);
  [[nodiscard]] static std::optional<QDBusMessage> localPlanMessage(
      const holonight_packages_domain::PlanRequest& request);
  template <typename Reply, typename Done, typename Decode>
  void send(const QDBusMessage& message, int timeout_ms, Done done, Decode decode);
  template <typename Reply, typename Done>
  void postUnavailable(Done done);
  void sendExecute();
  void completeExecute();

  ConnectionFactory connect_;
  Timeouts timeouts_;
  ProgressHandler progress_;
  std::optional<QDBusConnection> bus_;
  QFutureWatcher<QDBusConnection> connection_watcher_;
  std::vector<std::function<void()>> pending_operations_;
  std::unique_ptr<DBusOwnerTracker> owner_tracker_;
  std::function<void()> capability_invalidated_;
  struct UpgradeOwner {
    QString name;
    quint64 generation;
  };
  std::optional<UpgradeOwner> upgrade_owner_;
  QString active_owner_;
  std::string active_plan_id_;
  struct PendingExecute {
    std::string plan_id;
    QString owner;
    ExecuteDone done;
    std::optional<holonight_packages_domain::ExecuteReply> reply;
    std::optional<holonight_packages_domain::ExecutionFacts> facts;
  };
  std::optional<PendingExecute> pending_execute_;
  quint64 execute_generation_ = 0;
};
