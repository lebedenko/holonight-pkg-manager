// aur-bulk-update T-039 (REQ-NF-001, REQ-C-005, REQ-F-033): DBusBatchesClient against holonight-packaged's real
// Batches interface on a private bus, with the engine rig behind it.
#include "DBusBatchesClient.h"
#include "DBusOwnerTracker.h"
#include "packaged_batches_rig.h"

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

using holonight_packages_domain::BatchBeginReply;
using holonight_packages_domain::BatchSummary;
using holonight_packages_domain::BuildReason;
using holonight_packages_domain::BuildResult;
using holonight_packages_domain::PipelineFailure;

template <typename T>
using Reply = std::expected<T, PipelineFailure>;

struct SentCall {
  QString member;
  int timeout_ms = 0;
  bool auto_start = false;
};

template <typename T>
class Await {
 public:
  [[nodiscard]] holonight_packages_domain::BatchPipelinePort::Done<T> done() {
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

class DBusBatchesClientTest : public PackagedBatchesDbusTest {
 protected:
  // `version`: the ProtocolVersion that GetAll answers instead of the service; nullopt sends GetAll to the service.
  std::unique_ptr<DBusBatchesClient> makeClient(std::optional<uint> version = std::nullopt) {
    auto tracker = std::make_shared<DBusOwnerTracker>(client_, kRigService);
    auto client = std::make_unique<DBusBatchesClient>(std::move(tracker), [this, version](const QDBusMessage& message,
                                                                                          int timeout_ms) {
      sent_.push_back({.member = message.member(), .timeout_ms = timeout_ms, .auto_start = message.autoStartService()});
      if (message.autoStartService()) {
        // Never sent: the rig's --session bus would activate an installed holonight-packaged.
        return QDBusPendingCall::fromError(
            QDBusError(QDBusError::ServiceUnknown, QStringLiteral("not activatable in the test")));
      }
      if (version && message.member() == u"GetAll") {
        const QVariantMap properties{{QStringLiteral("ProtocolVersion"), QVariant::fromValue(*version)}};
        return QDBusPendingCall::fromCompletedCall(message.createReply(QVariant::fromValue(properties)));
      }
      return client_.asyncCall(message, timeout_ms);
    });
    client->setEvents({
        .batch_changed = [this](const BatchSummary& batch) { changes_.push_back(batch); },
        .availability_changed = {},
    });
    return client;
  }

  static bool waitAvailable(const DBusBatchesClient& client) {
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
  std::vector<BatchSummary> changes_;
};

// DESIGN 5.1: the four timeout classes.
TEST_F(DBusBatchesClientTest, TheTimeoutClassesHaveTheirValues) {
  const DBusBatchesClient::Timeouts defaults;
  EXPECT_EQ(defaults.status_ms, 10'000);
  EXPECT_EQ(defaults.begin_ms, 120'000);
  EXPECT_EQ(defaults.call_ms, 30'000);
  EXPECT_EQ(defaults.cancel_ms, 60'000);

  batchService();
  auto client = makeClient();
  ASSERT_TRUE(waitAvailable(*client));
  const std::string unknown(32, 'e');
  Await<std::vector<holonight_packages_domain::CandidateSummary>> listed;
  Await<BatchBeginReply> begun;
  Await<BuildResult> planned;
  Await<BuildResult> skipped;
  Await<BuildResult> cancelled;
  Await<holonight_packages_domain::BatchGetReply> got;
  client->listCandidates(listed.done());
  client->begin({"unknown"}, begun.done());
  client->plan(unknown, planned.done());
  client->skip(unknown, skipped.done());
  client->cancel(unknown, cancelled.done());
  client->get(unknown, got.done());
  ASSERT_TRUE(listed.wait() && begun.wait() && planned.wait() && skipped.wait() && cancelled.wait() && got.wait());
  ASSERT_TRUE(begun.get().has_value());  // a refusal is a normal reply
  EXPECT_EQ(begun.get()->result.reason, BuildReason::NotCandidate);

  const auto timeouts = timeoutsByMember();
  EXPECT_EQ(timeouts.at(QStringLiteral("ListCandidates")), 10'000);
  EXPECT_EQ(timeouts.at(QStringLiteral("Begin")), 120'000);
  EXPECT_EQ(timeouts.at(QStringLiteral("Plan")), 30'000);
  EXPECT_EQ(timeouts.at(QStringLiteral("Skip")), 60'000);
  EXPECT_EQ(timeouts.at(QStringLiteral("Cancel")), 60'000);
  EXPECT_EQ(timeouts.at(QStringLiteral("Get")), 10'000);
}

// REQ-NF-001: a service that does not answer leaves the GUI loop free.
TEST_F(DBusBatchesClientTest, ASilentServiceKeepsTheLoopWithin100Ms) {
  member("one");
  batchService();
  stallClones();
  auto client = makeClient();
  ASSERT_TRUE(waitAvailable(*client));
  Await<BatchBeginReply> begun;
  client->begin({"one"}, begun.done());
  ASSERT_TRUE(begun.wait());
  ASSERT_TRUE(begun.get().has_value() && begun.get()->result.ok());
  Await<BuildResult> planned;
  client->plan(begun.get()->batch, planned.done());
  ASSERT_TRUE(planned.wait());
  ASSERT_TRUE(QTest::qWaitFor([&] { return clone_started_.load(); }, kRigWaitMs));

  Await<BatchBeginReply> second;  // waits for the build thread, which the clone holds
  client->begin({"one"}, second.done());
  QElapsedTimer clock;
  clock.start();
  qint64 fired_at = -1;
  QTimer::singleShot(50, [&] { fired_at = clock.elapsed(); });
  ASSERT_TRUE(QTest::qWaitFor([&] { return fired_at >= 0; }, 1000));
  EXPECT_LT(fired_at, 150);  // due at 50 ms
  EXPECT_FALSE(second.arrived());

  release_clone_ = true;
  ASSERT_TRUE(second.wait(20'000));
  ASSERT_TRUE(second.get().has_value());
  EXPECT_EQ(second.get()->result.reason, BuildReason::BatchRunning);
}

// DESIGN 5.1: only ListCandidates, the first call of the user's action, may start the service.
TEST_F(DBusBatchesClientTest, OnlyListCandidatesMayStartTheService) {
  auto client = makeClient();
  Await<std::vector<BatchSummary>> listed;
  client->list(listed.done());
  ASSERT_TRUE(listed.wait());
  EXPECT_EQ(listed.get().error(), PipelineFailure::Unavailable);
  EXPECT_TRUE(sent_.empty());  // nothing is sent while no service exists

  Await<std::vector<holonight_packages_domain::CandidateSummary>> rows;
  client->listCandidates(rows.done());
  ASSERT_EQ(sent_.size(), 1U);
  EXPECT_EQ(sent_.front().member, QStringLiteral("ListCandidates"));
  EXPECT_TRUE(sent_.front().auto_start);
  ASSERT_TRUE(rows.wait());
  EXPECT_EQ(rows.get().error(), PipelineFailure::Unavailable);

  batchService();
  ASSERT_TRUE(waitAvailable(*client));
  Await<std::vector<holonight_packages_domain::CandidateSummary>> again;
  client->listCandidates(again.done());
  Await<std::vector<BatchSummary>> listed_again;
  client->list(listed_again.done());
  ASSERT_TRUE(again.wait() && listed_again.wait());
  ASSERT_TRUE(again.get().has_value());
  for (std::size_t index = 1; index < sent_.size(); ++index) {
    EXPECT_FALSE(sent_[index].auto_start) << sent_[index].member.toStdString();
  }
}

// REQ-C-005: another protocol version, or no Batches interface, means no batches.
TEST_F(DBusBatchesClientTest, AnotherProtocolVersionMakesBatchesUnavailable) {
  batchService();
  auto newer = makeClient(2U);
  ASSERT_TRUE(QTest::qWaitFor([&] { return !sent_.empty(); }, kRigWaitMs));
  QTest::qWait(300);
  EXPECT_FALSE(newer->available());
  Await<BatchBeginReply> begun;
  newer->begin({"one"}, begun.done());
  ASSERT_TRUE(begun.wait());
  EXPECT_EQ(begun.get().error(), PipelineFailure::Unavailable);
  auto current = makeClient(1U);
  EXPECT_TRUE(waitAvailable(*current));
}

TEST_F(DBusBatchesClientTest, AServiceWithoutBatchesIsUnavailable) {
  build();
  auto client = makeClient();
  ASSERT_TRUE(QTest::qWaitFor([&] { return !sent_.empty(); }, kRigWaitMs));
  QTest::qWait(300);
  EXPECT_FALSE(client->available());
  ASSERT_EQ(sent_.size(), 1U);
  EXPECT_EQ(sent_.front().member, QStringLiteral("GetAll"));
}

// REQ-F-033: BatchChanged reaches the client's events, and the whole batch rides along.
TEST_F(DBusBatchesClientTest, BatchChangedCarriesTheWholeBatch) {
  member("one");
  member("two");
  batchService();
  auto client = makeClient();
  ASSERT_TRUE(waitAvailable(*client));
  Await<BatchBeginReply> begun;
  client->begin({"one", "two"}, begun.done());
  ASSERT_TRUE(begun.wait());
  ASSERT_TRUE(begun.get().has_value() && begun.get()->result.ok());
  const std::string batch = begun.get()->batch;
  Await<BuildResult> planned;
  client->plan(batch, planned.done());
  ASSERT_TRUE(planned.wait());
  ASSERT_TRUE(QTest::qWaitFor(
      [&] {
        return std::ranges::any_of(changes_, [&](const BatchSummary& change) {
          return change.id == batch && change.state == holonight_packages_domain::BatchState::Reviewing;
        });
      },
      60'000));
  EXPECT_EQ(changes_.back().members.size(), 2U);
  Await<std::vector<BatchSummary>> listed;
  client->list(listed.done());
  ASSERT_TRUE(listed.wait());
  ASSERT_TRUE(listed.get().has_value());
  ASSERT_EQ(listed.get()->size(), 1U);
  EXPECT_EQ(listed.get()->front().id, batch);
}

// DESIGN 5.1: the install of a built batch hands out descriptors the GUI owns, never a path.
TEST_F(DBusBatchesClientTest, ABuiltBatchHandsOutOwnedDescriptors) {
  member("one");
  batchService();
  const std::string batch = built({QStringLiteral("one")});
  ASSERT_EQ(get(batch).state, holonight_packages_domain::BatchState::Built);
  auto client = makeClient();
  ASSERT_TRUE(waitAvailable(*client));
  Await<holonight_packages_domain::BuildBeginInstallReply> begun;
  client->beginInstall(batch, {"one"}, begun.done());
  ASSERT_TRUE(begun.wait());
  ASSERT_TRUE(begun.get().has_value());
  ASSERT_TRUE(begun.get()->result.ok()) << begun.get()->result.text;
  ASSERT_EQ(begun.get()->files.size(), 1U);
  const auto& file = begun.get()->files.front();
  EXPECT_EQ(file.pkgname, "one");
  ASSERT_NE(file.descriptor, nullptr);
  std::string content(16, '\0');
  const auto read = ::pread(file.descriptor->get(), content.data(), content.size(), 0);
  EXPECT_GT(read, 0);
  Await<BuildResult> ended;
  client->endInstall(batch, holonight_packages_domain::BatchInstallEnd::Dismissed, ended.done());
  ASSERT_TRUE(ended.wait());
  ASSERT_TRUE(ended.get().has_value());
  EXPECT_TRUE(ended.get()->ok());
  EXPECT_EQ(get(batch).state, holonight_packages_domain::BatchState::Built);
}

}  // namespace
}  // namespace holonight_packages_testing
