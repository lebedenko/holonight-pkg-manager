// aur-build-workflow T-044 (REQ-F-006, REQ-F-065, REQ-NF-001, REQ-NF-002): DBusBuildsClient against
// holonight-packaged's real Builds interface on a private bus, with the engine rig behind it.
#include "DBusBuildsClient.h"
#include "DBusOwnerTracker.h"
#include "DBusTransactionService.h"
#include "packaged_builds_rig.h"

#include <QElapsedTimer>
#include <QTimer>

#include <expected>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <unistd.h>
#include <utility>
#include <vector>

namespace holonight_packages_testing {
namespace {

using holonight_packages_domain::BuildKind;
using holonight_packages_domain::BuildPlanReply;
using holonight_packages_domain::BuildResult;
using holonight_packages_domain::BuildState;
using holonight_packages_domain::BuildStateChange;
using holonight_packages_domain::InstallOutcome;
using holonight_packages_domain::PipelineFailure;

template <typename T>
using Reply = std::expected<T, PipelineFailure>;

struct SentCall {
  QString member;
  int timeout_ms = 0;
  bool auto_start = false;
};

// Waits for one reply of the client.
template <typename T>
class Await {
 public:
  [[nodiscard]] holonight_packages_domain::BuildPipelinePort::Done<T> done() {
    return [this](Reply<T> reply) { reply_.emplace(std::move(reply)); };
  }
  [[nodiscard]] bool wait(int timeout_ms = kRigWaitMs) {
    return QTest::qWaitFor([this] { return reply_.has_value(); }, timeout_ms);
  }
  [[nodiscard]] const Reply<T>& get() const { return *reply_; }
  [[nodiscard]] bool arrived() const { return reply_.has_value(); }

 private:
  std::optional<Reply<T>> reply_;
};

class DBusBuildsClientTest : public PackagedBuildsDbusTest {
 protected:
  std::unique_ptr<DBusBuildsClient> makeClient(DBusBuildsClient::Timeouts timeouts = {}) {
    auto tracker = std::make_shared<DBusOwnerTracker>(client_, kRigService);
    auto client = std::make_unique<DBusBuildsClient>(
        std::move(tracker),
        [this](const QDBusMessage& message, int timeout_ms) {
          sent_.push_back(
              {.member = message.member(), .timeout_ms = timeout_ms, .auto_start = message.autoStartService()});
          if (message.autoStartService()) {
            // Never sent: the rig's --session bus reads the standard service directories and would activate an
            // installed holonight-packaged. The bus answer without an activatable service is ServiceUnknown.
            return QDBusPendingCall::fromError(
                QDBusError(QDBusError::ServiceUnknown, QStringLiteral("not activatable in the test")));
          }
          return client_.asyncCall(message, timeout_ms);
        },
        timeouts);
    (void)client->listen({
        .state_changed = [this](const BuildStateChange& change) { changes_.push_back(change); },
        .log_line = {},
        .availability_changed = {},
    });
    return client;
  }

  static bool waitAvailable(const DBusBuildsClient& client) {
    return QTest::qWaitFor([&] { return client.available(); }, kRigWaitMs);
  }

  [[nodiscard]] std::map<QString, int> timeoutsByMember() const {
    std::map<QString, int> timeouts;
    for (const SentCall& sent : sent_) {
      timeouts[sent.member] = sent.timeout_ms;
    }
    return timeouts;
  }

  std::vector<SentCall> sent_;
  std::vector<BuildStateChange> changes_;
};

// REQ-NF-002.
TEST_F(DBusBuildsClientTest, TheThreeTimeoutClassesHaveTheirValues) {
  const DBusBuildsClient::Timeouts defaults;
  EXPECT_EQ(defaults.status_ms, 10'000);
  EXPECT_EQ(defaults.plan_ms, 120'000);
  EXPECT_EQ(defaults.review_ms, 30'000);
  EXPECT_EQ(defaults.start_ms, 120'000);
  EXPECT_EQ(defaults.cancel_ms, 60'000);
  // The install call of plan (b) is the helper's Execute: at least one hour.
  EXPECT_GE(DBusTransactionService::Timeouts{}.execute_ms, 3'600'000);

  buildService();
  auto client = makeClient();
  ASSERT_TRUE(waitAvailable(*client));
  const std::string unknown(32, 'e');
  Await<std::vector<holonight_packages_domain::BuildSummary>> listed;
  Await<BuildPlanReply> planned;
  Await<holonight_packages_domain::BuildReviewFilesReply> files;
  Await<BuildResult> started;
  Await<BuildResult> cancelled;
  client->list(listed.done());
  client->plan("Not a name", BuildKind::Install, planned.done());
  client->reviewFiles(unknown, files.done());
  client->start(unknown, started.done());
  client->cancel(unknown, cancelled.done());
  ASSERT_TRUE(listed.wait() && planned.wait() && files.wait() && started.wait() && cancelled.wait());
  EXPECT_TRUE(planned.get().has_value());  // a refusal is a normal reply

  const auto timeouts = timeoutsByMember();
  EXPECT_EQ(timeouts.at(QStringLiteral("ListBuilds")), 10'000);
  EXPECT_EQ(timeouts.at(QStringLiteral("Plan")), 120'000);
  EXPECT_EQ(timeouts.at(QStringLiteral("GetReviewFiles")), 30'000);
  EXPECT_EQ(timeouts.at(QStringLiteral("Start")), 120'000);
  EXPECT_EQ(timeouts.at(QStringLiteral("Cancel")), 60'000);
}

// REQ-NF-001: a service that does not answer leaves the GUI loop free.
TEST_F(DBusBuildsClientTest, ASilentServiceKeepsTheLoopWithin100Ms) {
  buildService();
  stallClones();
  engine_.recipe("tool");
  auto client = makeClient();
  ASSERT_TRUE(waitAvailable(*client));
  Await<BuildPlanReply> planned;
  client->plan("tool", BuildKind::Install, planned.done());
  ASSERT_TRUE(QTest::qWaitFor([&] { return clone_started_.load(); }, kRigWaitMs));

  QElapsedTimer clock;
  clock.start();
  qint64 fired_at = -1;
  QTimer::singleShot(50, [&] { fired_at = clock.elapsed(); });
  ASSERT_TRUE(QTest::qWaitFor([&] { return fired_at >= 0; }, 1000));
  EXPECT_LT(fired_at, 150);  // due at 50 ms
  EXPECT_FALSE(planned.arrived());

  release_clone_ = true;
  ASSERT_TRUE(planned.wait(20'000));
  ASSERT_TRUE(planned.get().has_value());
}

// REQ-NF-002: a reply slower than the short status class, inside its own class, is a reply and not a timeout; the
// same reply past its class is Timeout, an unknown outcome.
TEST_F(DBusBuildsClientTest, ASlowInstallReplyIsNotATimeout) {
  buildService();
  stallClones();
  engine_.recipe("tool");
  auto slow = makeClient({.status_ms = 300, .plan_ms = 120'000, .review_ms = 300, .start_ms = 300, .cancel_ms = 300});
  auto hasty = makeClient({.status_ms = 300, .plan_ms = 300, .review_ms = 300, .start_ms = 300, .cancel_ms = 300});
  ASSERT_TRUE(waitAvailable(*slow) && waitAvailable(*hasty));

  Await<BuildPlanReply> timed_out;
  hasty->plan("tool", BuildKind::Install, timed_out.done());
  ASSERT_TRUE(timed_out.wait(5000));
  ASSERT_FALSE(timed_out.get().has_value());
  EXPECT_EQ(timed_out.get().error(), PipelineFailure::Timeout);
  release_clone_ = true;  // the stalled plan ends; its record is cancelled below
  ASSERT_TRUE(
      QTest::qWaitFor([&] { return list().size() == 1 && list().front().state == BuildState::Reviewing; }, 20'000));
  release_clone_ = false;
  clone_started_ = false;
  ASSERT_TRUE(result(QStringLiteral("Cancel"), {QString::fromStdString(list().front().id)}).ok());

  Await<BuildPlanReply> planned;
  slow->plan("tool", BuildKind::Install, planned.done());
  ASSERT_TRUE(QTest::qWaitFor([&] { return clone_started_.load(); }, kRigWaitMs));
  QTimer::singleShot(1000, [this] { release_clone_ = true; });  // three times the status class
  ASSERT_TRUE(planned.wait(20'000));
  ASSERT_TRUE(planned.get().has_value()) << static_cast<int>(planned.get().error());
  EXPECT_TRUE(planned.get()->result.ok()) << planned.get()->result.text;
}

// REQ-F-065, DESIGN 5.7: only the activating call may start the service.
TEST_F(DBusBuildsClientTest, OnlyTheActivatingCallStartsTheService) {
  auto client = makeClient();
  Await<std::vector<holonight_packages_domain::BuildSummary>> listed;
  client->list(listed.done());
  ASSERT_TRUE(listed.wait());
  EXPECT_EQ(listed.get().error(), PipelineFailure::Unavailable);
  EXPECT_TRUE(sent_.empty());  // nothing is sent while no service exists

  Await<std::vector<std::string>> missing;
  client->checkToolchain(missing.done());
  ASSERT_EQ(sent_.size(), 1U);
  EXPECT_EQ(sent_.front().member, QStringLiteral("CheckToolchain"));
  EXPECT_TRUE(sent_.front().auto_start);
  ASSERT_TRUE(missing.wait());
  EXPECT_EQ(missing.get().error(), PipelineFailure::Unavailable);

  buildService();
  ASSERT_TRUE(waitAvailable(*client));
  Await<std::vector<std::string>> again;
  client->checkToolchain(again.done());
  ASSERT_TRUE(again.wait());
  ASSERT_TRUE(again.get().has_value());
  for (std::size_t index = 1; index < sent_.size(); ++index) {
    EXPECT_FALSE(sent_[index].auto_start) << sent_[index].member.toStdString();
  }
}

// REQ-C-005: a service without the Builds interface has no builds and no error text.
TEST_F(DBusBuildsClientTest, AServiceWithoutBuildsIsUnavailable) {
  build();
  auto client = makeClient();
  ASSERT_TRUE(QTest::qWaitFor([&] { return !sent_.empty(); }, kRigWaitMs));
  QTest::qWait(300);
  EXPECT_FALSE(client->available());
  ASSERT_EQ(sent_.size(), 1U);
  EXPECT_EQ(sent_.front().member, QStringLiteral("GetAll"));
  Await<BuildPlanReply> planned;
  client->plan("tool", BuildKind::Install, planned.done());
  ASSERT_TRUE(planned.wait());
  EXPECT_EQ(planned.get().error(), PipelineFailure::Unavailable);
}

// DESIGN 5.1: the whole pipeline through the client, ending with descriptors the GUI owns.
TEST_F(DBusBuildsClientTest, AReadyBuildHandsOutOwnedDescriptors) {
  buildService();
  engine_.recipe("tool");
  engine_.builds("tool");
  auto client = makeClient();
  ASSERT_TRUE(waitAvailable(*client));

  Await<BuildPlanReply> planned;
  client->plan("tool", BuildKind::Install, planned.done());
  ASSERT_TRUE(planned.wait(20'000));
  ASSERT_TRUE(planned.get().has_value());
  const auto& summary = planned.get()->summary;
  ASSERT_EQ(summary.state, BuildState::Reviewing);
  Await<BuildResult> approved;
  client->approve(summary.id, summary.commit, approved.done());
  ASSERT_TRUE(approved.wait() && approved.get().has_value() && approved.get()->ok());
  Await<BuildResult> started;
  client->start(summary.id, started.done());
  ASSERT_TRUE(started.wait(20'000) && started.get().has_value() && started.get()->ok());
  ASSERT_TRUE(QTest::qWaitFor(
      [&] {
        return std::ranges::any_of(changes_, [&](const BuildStateChange& change) {
          return change.build == summary.id && change.state == BuildState::Ready;
        });
      },
      20'000));

  Await<holonight_packages_domain::BuildBeginInstallReply> begun;
  client->beginInstall(summary.id, {"tool"}, begun.done());
  ASSERT_TRUE(begun.wait());
  ASSERT_TRUE(begun.get().has_value());
  ASSERT_EQ(begun.get()->files.size(), 1U);
  const auto& file = begun.get()->files.front();
  EXPECT_EQ(file.pkgname, "tool");
  ASSERT_NE(file.descriptor, nullptr);
  ASSERT_TRUE(file.descriptor->valid());
  std::string content(64, '\0');
  const auto read = ::pread(file.descriptor->get(), content.data(), content.size(), 0);
  ASSERT_GT(read, 0);
  content.resize(static_cast<std::size_t>(read));
  EXPECT_EQ(content, "package tool 1.0-1");

  Await<BuildResult> ended;
  client->endInstall(summary.id, InstallOutcome::Busy, ended.done());
  ASSERT_TRUE(ended.wait() && ended.get().has_value() && ended.get()->ok());
  EXPECT_EQ(this->summary(summary.id)->state, BuildState::Ready);  // busy keeps the artifact
}

}  // namespace
}  // namespace holonight_packages_testing
