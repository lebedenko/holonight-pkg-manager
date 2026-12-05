// external-sources-aur REQ-F-054, REQ-F-031 (DESIGN D-17): the offline re-evaluation of aur-status.json after a local
// package change. AurEngine runs on the test thread against a loopback server that must see no request.
#include "aur_fixtures.h"
#include "aur_test_support.h"
#include "holonight_packages_backends/alpm_version_compare.h"
#include "holonight_packages_backends/aur_source.h"
#include "holonight_packages_persistence/json_aur_status_store.h"
#include "loopback_feed_server.h"

#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <atomic>
#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>
#include <iterator>
#include <memory>
#include <string>

namespace holonight_packages_aur {
namespace {

namespace fs = std::filesystem;
using holonight_aur_testing::ClientRig;
using holonight_aur_testing::FakeForeignSource;
using holonight_news_testing::LoopbackFeedServer;
using holonight_packages_domain::AurClassification;
using holonight_packages_domain::AurEntry;
using holonight_packages_domain::AurStatus;
using holonight_packages_persistence::JsonAurStatusStore;

AurEntry entry(const std::string& name, AurClassification classification, const std::string& installed,
               const std::string& aur) {
  return {
      .name = name,
      .classification = classification,
      .installed_version = installed,
      .aur_version = aur,
      .package_base = {},
      .maintainer = "alice",
      .out_of_date = {},
      .last_lookup_at = 1'764'400'000,
      .last_error = {},
  };
}

std::string bytesOf(const fs::path& path) {
  std::ifstream file(path, std::ios::binary);
  return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

class AurReevaluateTest : public ::testing::Test {
 protected:
  void SetUp() override {
    ASSERT_TRUE(directory_.isValid());
    ASSERT_TRUE(server_.listening());
    fs::create_directories(statusFile().parent_path());
    // A stored AurUpdate tool 1.0-1 -> 1.1-1 beside an up-to-date other package.
    ASSERT_TRUE(store_->save(AurStatus{
        .link_templates = {},
        .entries =
            {
                entry("other", AurClassification::UpToDate, "2.0-1", "2.0-1"),
                entry("tool", AurClassification::AurUpdate, "1.0-1", "1.1-1"),
            },
    }));
    engine_ = std::make_unique<AurEngine>(AurEngineOptions{
        .client =
            {
                .base = {.url = server_.url(QStringLiteral("/rpc/v5/")), .rejection = {}},
                .info_timeout = std::chrono::milliseconds{300},
                .search_timeout = std::chrono::milliseconds{300},
                .limiter = rig_.limiter,
            },
        .lookup = {
            .foreign = foreign_,
            .store = store_,
            .compare = holonight_packages_backends::alpmVersionCompare,
            .enabled = [this] { return enabled_.load(); },
            .now = [] { return std::int64_t{1'764'500'000}; },
        },
    });
  }

  [[nodiscard]] fs::path statusFile() const { return fs::path(directory_.path().toStdString()) / "aur-status.json"; }
  [[nodiscard]] AurStatus stored() const {
    const auto loaded = store_->load();
    return loaded && loaded->status ? *loaded->status : AurStatus{};
  }

  QTemporaryDir directory_;
  LoopbackFeedServer server_;
  ClientRig rig_{AurBase{}};  // only its limiter is used
  std::atomic<bool> enabled_{true};
  std::shared_ptr<FakeForeignSource> foreign_ = std::make_shared<FakeForeignSource>();
  bool allow_write_ = true;
  std::shared_ptr<JsonAurStatusStore> store_ = std::make_shared<JsonAurStatusStore>(
      statusFile(),
      holonight_packages_persistence::JsonAurStatusStoreHooks{.before_rename = [this] { return allow_write_; }});
  std::unique_ptr<AurEngine> engine_;
};

TEST_F(AurReevaluateTest, SaveFailureKeepsThePublishedCounts) {
  foreign_->set({{.name = "other", .version = "2.0-1"}, {.name = "tool", .version = "1.1-1"}});
  const auto before = bytesOf(statusFile());
  allow_write_ = false;
  QSignalSpy reevaluated(engine_.get(), &AurEngine::reevaluated);
  engine_->reevaluate();
  ASSERT_EQ(reevaluated.count(), 1);
  const auto report = reevaluated.first().first().value<LookupReport>();
  EXPECT_FALSE(report.wrote);
  EXPECT_EQ(report.external_updates.at("aur"), 1U);
  EXPECT_NE(report.detail.find("cannot save"), std::string::npos);
  EXPECT_EQ(bytesOf(statusFile()), before);
}

TEST_F(AurReevaluateTest, ALocalUpgradeClearsTheUpdateWithoutARequest) {
  foreign_->set({{.name = "other", .version = "2.0-1"}, {.name = "tool", .version = "1.1-1"}});
  QSignalSpy reevaluated(engine_.get(), &AurEngine::reevaluated);

  engine_->reevaluate();

  ASSERT_EQ(reevaluated.count(), 1);
  const auto report = reevaluated.first().first().value<LookupReport>();
  EXPECT_TRUE(report.external_updates.empty());  // ExternalUpdates becomes an empty map
  EXPECT_TRUE(report.wrote);
  const AurStatus status = stored();
  ASSERT_EQ(status.entries.size(), 2U);
  EXPECT_EQ(status.entries[1].classification, AurClassification::UpToDate);
  EXPECT_EQ(status.entries[1].installed_version, "1.1-1");
  EXPECT_EQ(status.entries[1].last_lookup_at, 1'764'400'000);  // not a lookup
  QTest::qWait(50);
  EXPECT_TRUE(server_.requests().empty());
}

TEST_F(AurReevaluateTest, AnUninstalledPackageIsDroppedWithoutARequest) {
  foreign_->set({{.name = "other", .version = "2.0-1"}});
  QSignalSpy reevaluated(engine_.get(), &AurEngine::reevaluated);

  engine_->reevaluate();

  ASSERT_EQ(reevaluated.count(), 1);
  EXPECT_TRUE(reevaluated.first().first().value<LookupReport>().external_updates.empty());
  const AurStatus status = stored();
  ASSERT_EQ(status.entries.size(), 1U);
  EXPECT_EQ(status.entries[0].name, "other");
  EXPECT_TRUE(server_.requests().empty());
}

TEST_F(AurReevaluateTest, AnUnchangedSetWritesNothing) {
  foreign_->set({{.name = "other", .version = "2.0-1"}, {.name = "tool", .version = "1.0-1"}});
  const std::string before = bytesOf(statusFile());
  const auto modified = fs::last_write_time(statusFile());
  QSignalSpy reevaluated(engine_.get(), &AurEngine::reevaluated);

  engine_->reevaluate();

  EXPECT_EQ(reevaluated.count(), 0);
  EXPECT_EQ(bytesOf(statusFile()), before);
  EXPECT_EQ(fs::last_write_time(statusFile()), modified);
  EXPECT_EQ(foreign_->calls(), 1);
  EXPECT_TRUE(server_.requests().empty());
}

TEST_F(AurReevaluateTest, DisabledDoesNothing) {
  enabled_ = false;
  foreign_->set({{.name = "tool", .version = "1.1-1"}});
  const std::string before = bytesOf(statusFile());
  const auto modified = fs::last_write_time(statusFile());
  QSignalSpy reevaluated(engine_.get(), &AurEngine::reevaluated);

  engine_->reevaluate();

  EXPECT_EQ(reevaluated.count(), 0);
  EXPECT_EQ(foreign_->calls(), 0);  // no reclassification
  EXPECT_EQ(bytesOf(statusFile()), before);
  EXPECT_EQ(fs::last_write_time(statusFile()), modified);
  EXPECT_TRUE(server_.requests().empty());
}

TEST_F(AurReevaluateTest, AChangeDuringALookupIsReevaluatedOnceAfterIt) {
  server_.script({{.stall = true}});
  foreign_->set({{.name = "other", .version = "2.0-1"}, {.name = "tool", .version = "1.0-1"}});
  QSignalSpy finished(engine_.get(), &AurEngine::lookupFinished);
  QSignalSpy reevaluated(engine_.get(), &AurEngine::reevaluated);

  engine_->runLookup();
  ASSERT_TRUE(QTest::qWaitFor([&] { return server_.requests().size() == 1; }, 5000));
  foreign_->set({{.name = "other", .version = "2.0-1"}, {.name = "tool", .version = "1.1-1"}});
  engine_->reevaluate();
  EXPECT_EQ(reevaluated.count(), 0);  // deferred: the lookup saves its result first

  ASSERT_TRUE(QTest::qWaitFor([&] { return reevaluated.count() == 1; }, 5000));  // the stalled request times out
  EXPECT_EQ(finished.count(), 1);
  EXPECT_TRUE(reevaluated.first().first().value<LookupReport>().external_updates.empty());
  EXPECT_EQ(stored().entries[1].classification, AurClassification::UpToDate);
  EXPECT_EQ(server_.requests().size(), 1U);  // the reevaluation itself sent nothing
}

}  // namespace
}  // namespace holonight_packages_aur
