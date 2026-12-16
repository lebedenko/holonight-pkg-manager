#pragma once

// aur-build-workflow (DESIGN 10): holonight-packaged with the Builds interface on a private bus, the BuildEngine on
// its "build" thread against the engine rig (file:// git fixtures, scripted units, fake AUR). Shared by the service
// test and the GUI client test.
#include "BuildWiring.h"
#include "BuildsProtocol.h"
#include "build_engine_rig.h"
#include "packaged_sources_rig.h"

#include <QDBusPendingCallWatcher>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace holonight_packages_testing {

inline const QString kRigBuilds = QStringLiteral("org.holonight.Packages1.Builds");

class BuildsSignalRecorder : public QObject {
  Q_OBJECT

 public:
  std::vector<QDBusMessage> messages;

 public slots:
  void onMessage(const QDBusMessage& message) { messages.push_back(message); }
};

class PackagedBuildsDbusTest : public PackagedSourcesRig {
 protected:
  void TearDown() override {
    release_clone_ = true;
    builds_.reset();
    PackagedSourcesRig::TearDown();
  }

  // The service with the Builds interface; `with_host` false: no cache or state directory.
  void buildService(bool with_host = true, LogTokenBucket bucket = LogTokenBucket()) {
    RigOptions options;
    options.before_register = [&] {
      builds_ = std::make_unique<BuildsInterface>(
          service_.get(), [service = service_.get()] { return service->connection(); },
          with_host ? std::make_unique<BuildHost>(engine_.options(), batch_options_) : nullptr, std::move(bucket));
    };
    build(std::move(options));
    if (auto* host = builds_->host(); host != nullptr) {
      host->recover();
    }
  }

  // git clone blocks until release_clone_ (or 20 s), as a stalled network clone does.
  void stallClones() {
    engine_.processes->on_run =
        [this](const holonight_packages_build::ProcessSpec& spec,
               const holonight_packages_build::RunOptions&) -> std::optional<holonight_packages_build::ProcessResult> {
      if (std::ranges::find(spec.arguments, "clone") != spec.arguments.end()) {
        clone_started_ = true;
        // A real clone ends when the runner is interrupted; this one ends then too.
        const int interrupts = engine_.processes->interrupts;
        for (int waited = 0; !release_clone_ && engine_.processes->interrupts == interrupts && waited < 2000;
             ++waited) {
          std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
      }
      return std::nullopt;  // then the real git runs
    };
  }

  builds_wire::PlanReplyData plan(const QString& name, const QString& intent = QStringLiteral("install")) {
    const QDBusMessage reply = call(kRigBuilds, QStringLiteral("Plan"), {name, intent});
    EXPECT_EQ(reply.type(), QDBusMessage::ReplyMessage) << reply.errorMessage().toStdString();
    auto data = builds_wire::planFromArguments(reply.arguments());
    EXPECT_TRUE(data.has_value()) << (data ? std::string() : data.error());
    return data.value_or(builds_wire::PlanReplyData{});
  }

  holonight_packages_domain::BuildResult result(const QString& method, const QVariantList& args) {
    const QDBusMessage reply = call(kRigBuilds, method, args);
    EXPECT_EQ(reply.type(), QDBusMessage::ReplyMessage) << reply.errorMessage().toStdString();
    return builds_wire::resultFromArguments(reply.arguments()).value_or(holonight_packages_domain::BuildResult{});
  }

  std::vector<holonight_packages_domain::BuildSummary> list(int* elapsed_ms = nullptr) {
    const QDBusMessage reply = call(kRigBuilds, QStringLiteral("ListBuilds"), {}, elapsed_ms);
    return builds_wire::listFromArguments(reply.arguments())
        .value_or(std::vector<holonight_packages_domain::BuildSummary>{});
  }

  std::optional<holonight_packages_domain::BuildSummary> summary(const std::string& build) {
    for (holonight_packages_domain::BuildSummary& kept : list()) {
      if (kept.id == build) {
        return kept;
      }
    }
    return std::nullopt;
  }

  bool waitForState(const std::string& build, holonight_packages_domain::BuildState state, int timeout = 15000) {
    return QTest::qWaitFor(
        [&] {
          const auto kept = summary(build);
          return kept && kept->state == state;
        },
        timeout);
  }

  builds_wire::AttachData attach(const std::string& build, quint64 after, QDBusConnection* connection = nullptr) {
    QDBusMessage message = QDBusMessage::createMethodCall(kRigService, kRigPath, kRigBuilds, QStringLiteral("Attach"));
    message.setArguments({QString::fromStdString(build), QVariant::fromValue(qulonglong{after})});
    QDBusPendingCall pending = (connection != nullptr ? *connection : client_).asyncCall(message, 25'000);
    QDBusPendingCallWatcher watcher(pending);
    EXPECT_TRUE(QTest::qWaitFor([&] { return watcher.isFinished(); }, 25'000));
    auto data = builds_wire::attachFromArguments(pending.reply().arguments());
    EXPECT_TRUE(data.has_value()) << pending.reply().errorMessage().toStdString();
    return data.value_or(builds_wire::AttachData{});
  }

  // Plan and approve over the bus; returns the build id.
  std::string planApproved(const std::string& name, const QString& intent = QStringLiteral("install")) {
    const auto planned = plan(QString::fromStdString(name), intent);
    EXPECT_TRUE(planned.result.ok()) << planned.result.text;
    EXPECT_TRUE(result(QStringLiteral("Approve"),
                       {QString::fromStdString(planned.summary.id), QString::fromStdString(planned.summary.commit)})
                    .ok());
    return planned.summary.id;
  }

  // Plan, approve and start; waits for ready.
  std::string readyBuild(const std::string& name, const QString& intent = QStringLiteral("install")) {
    engine_.recipe(name);
    engine_.builds(name);
    const std::string build = planApproved(name, intent);
    EXPECT_TRUE(result(QStringLiteral("Start"), {QString::fromStdString(build)}).ok());
    EXPECT_TRUE(waitForState(build, holonight_packages_domain::BuildState::Ready));
    return build;
  }

  void connectSignal(const QString& name, BuildsSignalRecorder* recorder, QDBusConnection* connection = nullptr) {
    ASSERT_TRUE((connection != nullptr ? *connection : client_)
                    .connect(kRigService, kRigPath, kRigBuilds, name, recorder, SLOT(onMessage(QDBusMessage))));
  }

  BuildEngineRig engine_;
  BatchHostOptions batch_options_;  // aur-bulk-update: empty, no batch engine
  std::unique_ptr<BuildsInterface> builds_;
  std::atomic<bool> release_clone_{false};
  std::atomic<bool> clone_started_{false};
};

}  // namespace holonight_packages_testing
