// external-sources-aur REQ-F-001, REQ-F-022, REQ-F-024, REQ-F-029..REQ-F-031, REQ-C-006 (DESIGN 5.6, 6.1, 7): the AUR
// lookup of holonight-packaged, one per started check, isolated from the repository result, and off while disabled.
#include "packaged_sources_rig.h"

#include <QDBusArgument>
#include <QDBusMessage>
#include <QElapsedTimer>
#include <QThread>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <set>
#include <string>

namespace holonight_packages_testing {
namespace {

using holonight_aur_testing::aurRecord;
using holonight_aur_testing::multiinfoOf;
using holonight_news_testing::ok;
using holonight_news_testing::status;
using holonight_packages_application::CheckOrigin;

std::string readAll(const std::filesystem::path& file) {
  std::ifstream input(file, std::ios::binary);
  return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}

class PackagedAurTest : public PackagedSourcesRig {
 protected:
  // One repository check from `origin`, then the lookup it started.
  void runCheck(CheckOrigin origin, int lookups_after) {
    checker_->enqueue(rigSnapshot(2));
    if (origin == CheckOrigin::OnDemand) {
      const QDBusMessage reply = call(kRigCheck, QStringLiteral("CheckNow"));
      ASSERT_EQ(reply.type(), QDBusMessage::ReplyMessage) << reply.errorMessage().toStdString();
    } else {
      check_->requestCheck(origin);
    }
    finishCheck();
    ASSERT_TRUE(QTest::qWaitFor([&] { return lookups_ == lookups_after; }, kRigWaitMs)) << lookups_;
    check_clock_->advance(std::chrono::hours{1});  // past the cooldown of the next check
  }
};

TEST_F(PackagedAurTest, OnePeriodicCheckAndOneCheckNowEachMakeOneInfoRequestWithTheForeignNames) {
  foreign_->set({{.name = "paru", .version = "2.0-1"}, {.name = "yay", .version = "12.0-1"}});
  const QByteArray body = multiinfoOf({aurRecord("paru", "2.0-1"), aurRecord("yay", "12.0-1")});
  server_.script({ok(body), ok(body)});
  build();

  runCheck(CheckOrigin::Automatic, 1);
  ASSERT_EQ(server_.requests().size(), 1U);
  runCheck(CheckOrigin::OnDemand, 2);
  ASSERT_EQ(server_.requests().size(), 2U);
  for (const auto& request : server_.requests()) {
    EXPECT_TRUE(request.target.contains("/rpc/v5/info?")) << request.target.toStdString();
    EXPECT_TRUE(request.target.contains("arg%5B%5D=paru")) << request.target.toStdString();
    EXPECT_TRUE(request.target.contains("arg%5B%5D=yay")) << request.target.toStdString();
  }
}

TEST_F(PackagedAurTest, AStalledAurDoesNotDelayTheCheckResultBeyond500ms) {
  foreign_->set({{.name = "yay", .version = "12.0-1"}});
  server_.script({{.stall = true}});
  build();

  checker_->enqueue(rigSnapshot(2));
  QElapsedTimer timer;
  timer.start();
  check_->requestCheck(CheckOrigin::Automatic);
  ASSERT_TRUE(QTest::qWaitFor([&] { return !check_->status().checking; }, kRigWaitMs));
  EXPECT_LT(timer.elapsed(), 500);
  ASSERT_TRUE(QTest::qWaitFor([&] { return server_.requests().size() == 1; }, kRigWaitMs));
  EXPECT_EQ(lookups_, 0);  // the lookup still waits for the AUR
  EXPECT_TRUE(check_->status().lastCheckSucceeded);
  ASSERT_TRUE(
      QTest::qWaitFor([&] { return property(kRigUpdates, QStringLiteral("Count")).toUInt() == 2U; }, kRigWaitMs));
}

TEST_F(PackagedAurTest, A500FromTheAurLeavesCountAndStatusEqualToDisabled) {
  foreign_->set({{.name = "yay", .version = "12.0-1"}});
  server_.script({holonight_news_testing::status(500, "Internal Server Error")});
  build({.config = std::string("[aur]\nenabled = true\n")});

  const auto observe = [this] {
    return std::tuple{
        property(kRigUpdates, QStringLiteral("Count")).toUInt(),
        property(kRigUpdates, QStringLiteral("State")).toString(),
        property(kRigCheck, QStringLiteral("LastCheckSucceeded")).toBool(),
        property(kRigCheck, QStringLiteral("LastCheckError")).toString(),
    };
  };
  runCheck(CheckOrigin::Automatic, 1);
  ASSERT_TRUE(QTest::qWaitFor([&] { return monitor_->status().updateCount == 2; }, kRigWaitMs));
  const auto failed_aur = observe();

  writeConfig("[aur]\nenabled = false\n");
  ASSERT_TRUE(QTest::qWaitFor([&] { return !settings_->aurEnabled(); }, kRigWaitMs));
  runCheck(CheckOrigin::Automatic, 2);
  const auto disabled = observe();

  EXPECT_EQ(failed_aur, disabled);
  EXPECT_EQ(std::get<0>(disabled), 2U);
  EXPECT_TRUE(std::get<2>(disabled));
  EXPECT_EQ(server_.requests().size(), 1U);
}

TEST_F(PackagedAurTest, DisabledMakesNoRequestOnCheckCheckNowSearchOrDetails) {
  foreign_->set({{.name = "yay", .version = "12.0-1"}});
  build({.config = std::string("[aur]\nenabled = false\n")});

  runCheck(CheckOrigin::Automatic, 1);
  runCheck(CheckOrigin::OnDemand, 2);
  const QDBusMessage search =
      call(kRigSources, QStringLiteral("Search"), {QStringLiteral("aur"), QStringLiteral("yay")});
  EXPECT_EQ(search.errorName(), QStringLiteral("org.holonight.Packages1.Error.Disabled"));
  EXPECT_EQ(search.errorMessage(), QStringLiteral("AUR is disabled"));
  const QDBusMessage details =
      call(kRigSources, QStringLiteral("Details"), {QStringLiteral("aur"), QStringLiteral("yay")});
  EXPECT_EQ(details.errorName(), QStringLiteral("org.holonight.Packages1.Error.Disabled"));

  EXPECT_TRUE(server_.requests().empty());
  EXPECT_EQ(foreign_->calls(), 0);
  EXPECT_FALSE(std::filesystem::exists(statusFile()));
}

TEST_F(PackagedAurTest, ADisabledCheckLeavesTheStatusFileByteIdentical) {
  foreign_->set({{.name = "yay", .version = "12.0-1"}});
  server_.script({ok(multiinfoOf({aurRecord("yay", "12.1-1")}))});
  build({.config = std::string("[aur]\nenabled = true\n")});
  runCheck(CheckOrigin::Automatic, 1);
  ASSERT_TRUE(std::filesystem::exists(statusFile()));
  const std::string before = readAll(statusFile());
  const auto written_at = std::filesystem::last_write_time(statusFile());

  writeConfig("[aur]\nenabled = false\n");
  ASSERT_TRUE(QTest::qWaitFor([&] { return !settings_->aurEnabled(); }, kRigWaitMs));
  runCheck(CheckOrigin::Automatic, 2);

  EXPECT_EQ(readAll(statusFile()), before);
  EXPECT_EQ(std::filesystem::last_write_time(statusFile()), written_at);
  EXPECT_EQ(server_.requests().size(), 1U);
}

TEST_F(PackagedAurTest, OptOutDiscardsTheFinalLookupAndRefusesWaitingInteractiveWork) {
  foreign_->set({{.name = "yay", .version = "12.0-1"}});
  server_.script({
      ok(multiinfoOf({aurRecord("yay", "12.1-1")})),
      {.stall = true},
      ok(R"({"version":5,"type":"search","resultcount":0,"results":[]})"),
  });
  build();
  runCheck(CheckOrigin::Automatic, 1);
  const auto before = readAll(statusFile());

  checker_->enqueue(rigSnapshot(2));
  check_->requestCheck(CheckOrigin::Automatic);
  finishCheck();
  ASSERT_TRUE(QTest::qWaitFor([&] { return server_.requests().size() == 2; }, kRigWaitMs));

  const auto search = [this](const QString& text) {
    return callAsync(kRigSources, QStringLiteral("Search"), {QStringLiteral("aur"), text});
  };
  auto first = search(QStringLiteral("yay"));
  ASSERT_TRUE(QTest::qWaitFor([&] { return first.isFinished(); }, kRigWaitMs));
  ASSERT_FALSE(first.isError());
  EXPECT_EQ(lookups_, 1);
  auto waiting = search(QStringLiteral("paru"));
  ASSERT_EQ(call(kRigSources, QStringLiteral("ListSources")).type(), QDBusMessage::ReplyMessage);
  ASSERT_FALSE(waiting.isFinished());
  writeConfig("[aur]\nenabled = false\n");
  ASSERT_TRUE(QTest::qWaitFor([&] { return !settings_->aurEnabled(); }, kRigWaitMs));
  ASSERT_TRUE(server_.releaseStalled(ok(multiinfoOf({aurRecord("yay", "12.0-1")}))));
  ASSERT_TRUE(QTest::qWaitFor([&] { return waiting.isFinished() && lookups_ == 2; }, kRigWaitMs));

  EXPECT_EQ(waiting.error().name(), QStringLiteral("org.holonight.Packages1.Error.Disabled"));
  EXPECT_EQ(server_.requests().size(), 3U);
  EXPECT_EQ(readAll(statusFile()), before);
  const auto counts = property(kRigUpdates, QStringLiteral("ExternalUpdates"));
  ASSERT_EQ(counts.metaType(), QMetaType::fromType<QDBusArgument>());
  EXPECT_TRUE((qdbus_cast<QMap<QString, uint>>(counts.value<QDBusArgument>()).isEmpty()));
}

TEST_F(PackagedAurTest, AnEmptyConfigurationMakesOneLookup) {
  foreign_->set({{.name = "yay", .version = "12.0-1"}});
  server_.script({ok(multiinfoOf({aurRecord("yay", "12.0-1")}))});
  build({.config = std::string()});
  runCheck(CheckOrigin::Automatic, 1);
  EXPECT_EQ(server_.requests().size(), 1U);
  EXPECT_TRUE(std::filesystem::exists(statusFile()));
}

TEST_F(PackagedAurTest, TheFullFeatureAddsExactlyAurStatusJsonToTheStateDirectory) {
  foreign_->set({{.name = "yay", .version = "12.0-1"}});
  server_.script({
      ok(multiinfoOf({aurRecord("yay", "12.1-1")})),
      ok(R"({"version":5,"type":"search","resultcount":1,"results":[{"Name":"yay","Version":"12.1-1"}]})"),
      ok(multiinfoOf({aurRecord("yay", "12.1-1")})),
  });
  build();
  runCheck(CheckOrigin::Automatic, 1);
  EXPECT_EQ(call(kRigSources, QStringLiteral("Search"), {QStringLiteral("aur"), QStringLiteral("yay")}).type(),
            QDBusMessage::ReplyMessage);
  EXPECT_EQ(call(kRigSources, QStringLiteral("Details"), {QStringLiteral("aur"), QStringLiteral("yay")}).type(),
            QDBusMessage::ReplyMessage);

  std::set<std::string> names;
  for (const auto& entry : std::filesystem::directory_iterator(cacheDir())) {
    names.insert(entry.path().filename().string());
  }
  EXPECT_EQ(names, (std::set<std::string>{"aur-status.json"}));
}

// aur-build-workflow T-033 (DESIGN 5.6): the build engine's info lookup goes through the same client and limiter as the
// 4a lookup, and answers on the caller's loop.
TEST_F(PackagedAurTest, LookupInfoAnswersOnTheCallersLoopAndSharesTheLimiter) {
  server_.script({
      ok(multiinfoOf({aurRecord("tool", "1.0-1", R"(,"PackageBase":"tool-base")"), aurRecord("lib", "2.0-1")})),
      status(429, "Too Many Requests", {{"Retry-After", "3600"}}),
  });
  build();

  std::optional<std::expected<std::vector<holonight_packages_domain::AurInfoPort::Record>, std::string>> answer;
  QThread* answered_on = nullptr;
  aur_->lookup({"tool", "lib"}, [&](auto result) {
    answered_on = QThread::currentThread();
    answer = std::move(result);
  });
  EXPECT_FALSE(answer.has_value());  // never inline
  ASSERT_TRUE(QTest::qWaitFor([&] { return answer.has_value(); }, kRigWaitMs));
  EXPECT_EQ(answered_on, QThread::currentThread());
  ASSERT_TRUE(answer->has_value()) << answer->error();
  using Record = holonight_packages_domain::AurInfoPort::Record;
  EXPECT_EQ(**answer, (std::vector<Record>{{.name = "tool", .package_base = "tool-base", .version = "1.0-1"},
                                           {.name = "lib", .package_base = "lib", .version = "2.0-1"}}));
  ASSERT_EQ(server_.requests().size(), 1U);
  EXPECT_TRUE(server_.requests().front().target.contains("/rpc/v5/info?"));
  EXPECT_TRUE(server_.requests().front().target.contains("arg%5B%5D=tool"));

  // A 429 to the build's lookup backs off the 4a lookup too: no further request reaches the AUR.
  answer.reset();
  aur_->lookup({"tool"}, [&](auto result) { answer = std::move(result); });
  ASSERT_TRUE(QTest::qWaitFor([&] { return answer.has_value(); }, kRigWaitMs));
  EXPECT_FALSE(answer->has_value());
  ASSERT_EQ(server_.requests().size(), 2U);
  foreign_->set({{.name = "tool", .version = "1.0-1"}});
  runCheck(CheckOrigin::Automatic, 1);
  EXPECT_EQ(server_.requests().size(), 2U);
  answer.reset();
  aur_->lookup({"lib"}, [&](auto result) { answer = std::move(result); });
  ASSERT_TRUE(QTest::qWaitFor([&] { return answer.has_value(); }, kRigWaitMs));
  EXPECT_FALSE(answer->has_value());
  EXPECT_EQ(server_.requests().size(), 2U);
}

}  // namespace
}  // namespace holonight_packages_testing
