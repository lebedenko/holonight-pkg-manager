// external-sources-aur REQ-F-014..REQ-F-023, REQ-NF-002 (DESIGN 5.5, 6.1): the lookup of the foreign packages against
// a loopback server, merged into a real aur-status.json in a temporary cache directory.
#include "holonight_packages_backends/aur_lookup.h"

#include "aur_fixtures.h"
#include "aur_test_support.h"
#include "holonight_packages_backends/alpm_version_compare.h"
#include "holonight_packages_persistence/cache_locations.h"
#include "holonight_packages_persistence/json_aur_status_store.h"
#include "loopback_feed_server.h"

#include <QTemporaryDir>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace holonight_packages_aur {
namespace {

namespace fs = std::filesystem;
using holonight_aur_testing::aurRecord;
using holonight_aur_testing::ClientRig;
using holonight_aur_testing::FakeForeignSource;
using holonight_aur_testing::multiinfoOf;
using holonight_news_testing::LoopbackFeedServer;
using holonight_news_testing::ok;
using holonight_news_testing::ScriptedResponse;
using holonight_news_testing::status;
using holonight_packages_domain::AurClassification;
using holonight_packages_domain::AurEntry;
using holonight_packages_domain::AurFileState;
using holonight_packages_domain::AurStatus;
using holonight_packages_domain::ForeignPackage;
using holonight_packages_persistence::JsonAurStatusStore;

constexpr std::int64_t kNow = 1764400000;

std::vector<std::string> numberedNames(std::size_t count, const std::string& prefix = "pkg-") {
  std::vector<std::string> names;
  names.reserve(count);
  for (std::size_t index = 0; index < count; ++index) {
    names.push_back(prefix + std::to_string(10000 + index));
  }
  return names;
}

std::vector<ForeignPackage> foreignOf(const std::vector<std::string>& names, const std::string& version = "1.0-1") {
  std::vector<ForeignPackage> packages;
  packages.reserve(names.size());
  for (const std::string& name : names) {
    packages.push_back({.name = name, .version = version});
  }
  return packages;
}

std::string slurp(const fs::path& path) {
  std::ifstream input(path, std::ios::binary);
  std::stringstream buffer;
  buffer << input.rdbuf();
  return buffer.str();
}

class AurLookupTest : public ::testing::Test {
 protected:
  void SetUp() override {
    ASSERT_TRUE(directory_.isValid());
    ASSERT_TRUE(server_.listening());
  }

  [[nodiscard]] fs::path cacheDirectory() const { return fs::path(directory_.path().toStdString()) / "cache"; }
  [[nodiscard]] fs::path statusFile() const {
    return cacheDirectory() / std::string(holonight_packages_persistence::kAurStatusFileName);
  }

  AurLookupRunner makeRunner() {
    return AurLookupRunner(AurLookupOptions{
        .foreign = foreign_,
        .store = store_,
        .compare = holonight_packages_backends::alpmVersionCompare,
        .enabled = [this] { return enabled_; },
        .now = [] { return kNow; },
    });
  }

  LookupReport lookup() {
    AurLookupRunner runner = makeRunner();
    std::optional<LookupReport> report;
    runner.run(rig_.client, [&report](LookupReport result) { report = std::move(result); });
    EXPECT_TRUE(QTest::qWaitFor([&report] { return report.has_value(); }, 20'000));
    return report.value_or(LookupReport{});
  }

  [[nodiscard]] AurStatus stored() const {
    const auto loaded = store_->load();
    EXPECT_TRUE(loaded.has_value());
    EXPECT_EQ(loaded->state, AurFileState::Valid);
    return loaded->status.value_or(AurStatus{});
  }

  [[nodiscard]] std::optional<AurEntry> entry(const std::string& name) const {
    const AurStatus current = stored();
    const auto found = std::ranges::find(current.entries, name, &AurEntry::name);
    if (found == current.entries.end()) {
      return std::nullopt;
    }
    return *found;
  }

  QTemporaryDir directory_;
  LoopbackFeedServer server_;
  ClientRig rig_{AurBase{.url = server_.url(QStringLiteral("/rpc/v5/")), .rejection = {}}};
  std::shared_ptr<FakeForeignSource> foreign_ = std::make_shared<FakeForeignSource>();
  std::shared_ptr<JsonAurStatusStore> store_ = std::make_shared<JsonAurStatusStore>(statusFile());
  bool enabled_ = true;
};

TEST_F(AurLookupTest, FourHundredNamesMakeBatchesOf150150And100UnderEightKiB) {
  const auto names = numberedNames(400, "a-reasonably-long-package-name-");
  const auto batches = AurLookupRunner::batches(names);

  ASSERT_EQ(batches.size(), 3U);
  EXPECT_EQ(batches[0].size(), 150U);
  EXPECT_EQ(batches[1].size(), 150U);
  EXPECT_EQ(batches[2].size(), 100U);
  const QUrl production(QString::fromLatin1(kAurRpcBase.data(), static_cast<qsizetype>(kAurRpcBase.size())));
  for (const auto& batch : batches) {
    EXPECT_LT(infoRequestUrl(production, batch).toEncoded().size(), 8192);
  }
}

TEST_F(AurLookupTest, LongNamesAreSplitByTheUrlLimitBefore150) {
  const auto names = numberedNames(150, std::string(70, 'n') + "-");
  const auto batches = AurLookupRunner::batches(names);

  ASSERT_GT(batches.size(), 1U);
  const QUrl production(QString::fromLatin1(kAurRpcBase.data(), static_cast<qsizetype>(kAurRpcBase.size())));
  std::size_t total = 0;
  for (const auto& batch : batches) {
    EXPECT_LE(infoRequestUrl(production, batch).toEncoded().size(), 8192 - 256);
    total += batch.size();
  }
  EXPECT_EQ(total, 150U);
}

TEST_F(AurLookupTest, OneHundredFiftyNamesMakeOneRequest) {
  foreign_->set(foreignOf(numberedNames(150)));
  server_.script({ok(multiinfoOf({}))});

  const LookupReport report = lookup();

  EXPECT_EQ(server_.requests().size(), 1U);
  EXPECT_TRUE(report.wrote);
}

TEST_F(AurLookupTest, FourThousandNamesMake27Requests) {
  foreign_->set(foreignOf(numberedNames(4000)));
  server_.script({ok(multiinfoOf({}))});

  lookup();

  EXPECT_EQ(server_.requests().size(), 27U);
  EXPECT_EQ(stored().entries.size(), 4000U);
}

TEST_F(AurLookupTest, DevelopmentNamesAreSentAndKeepTheirMetadata) {
  foreign_->set({{.name = "tool-git", .version = "r10.abc-1"}});
  server_.script(
      {ok(multiinfoOf({aurRecord("tool-git", "r20.def-1", R"(,"Maintainer":"alice","OutOfDate":1764300000)")}))});

  const LookupReport report = lookup();

  ASSERT_EQ(server_.requests().size(), 1U);
  EXPECT_TRUE(server_.requests().front().target.contains("tool-git"));
  const auto tool = entry("tool-git");
  ASSERT_TRUE(tool.has_value());
  EXPECT_EQ(tool->classification, AurClassification::Development);
  EXPECT_EQ(tool->maintainer, "alice");
  EXPECT_EQ(tool->out_of_date, 1764300000);
  EXPECT_EQ(tool->aur_version, "r20.def-1");
  EXPECT_TRUE(report.external_updates.empty());  // REQ-F-015: never counted
}

TEST_F(AurLookupTest, ClassificationUsesTheRealComparison) {
  // A string comparison gets both wrong: "1:1.0-1" < "2.0-1" and "1.0rc1-1" > "1.0-1".
  foreign_->set({{.name = "epoch", .version = "1:1.0-1"}, {.name = "pre", .version = "1.0rc1-1"}});
  server_.script({ok(multiinfoOf({aurRecord("epoch", "2.0-1"), aurRecord("pre", "1.0-1")}))});

  const LookupReport report = lookup();

  EXPECT_EQ(entry("epoch")->classification, AurClassification::InstalledNewer);
  EXPECT_EQ(entry("pre")->classification, AurClassification::AurUpdate);
  EXPECT_EQ(report.external_updates, (std::map<std::string, std::uint32_t>{{"aur", 1}}));
}

TEST_F(AurLookupTest, A503AfterASuccessKeepsTheUpdateMarksItStaleAndNames503) {
  foreign_->set({{.name = "tool", .version = "1.0-1"}});
  server_.script({ok(multiinfoOf({aurRecord("tool", "1.1-1")})), status(503, "Service Unavailable")});
  ASSERT_EQ(lookup().external_updates, (std::map<std::string, std::uint32_t>{{"aur", 1}}));

  const LookupReport report = lookup();

  const auto tool = entry("tool");
  ASSERT_TRUE(tool.has_value());
  EXPECT_EQ(tool->classification, AurClassification::AurUpdate);
  EXPECT_EQ(tool->last_lookup_at, kNow);
  EXPECT_NE(tool->last_error.find("503"), std::string::npos);                              // stale
  EXPECT_EQ(report.external_updates, (std::map<std::string, std::uint32_t>{{"aur", 1}}));  // not zero (REQ-F-019)
}

TEST_F(AurLookupTest, AFirstFailureIsUnknownAndHasNoCount) {
  foreign_->set({{.name = "tool", .version = "1.0-1"}});
  server_.script({status(500, "Internal Server Error")});

  const LookupReport report = lookup();

  const auto tool = entry("tool");
  ASSERT_TRUE(tool.has_value());
  EXPECT_FALSE(tool->classification.has_value());
  EXPECT_EQ(tool->last_error, "HTTP 500");
  EXPECT_TRUE(report.external_updates.empty());
  EXPECT_TRUE(report.wrote);
}

TEST_F(AurLookupTest, ARepeatedOutageDoesNotRewriteTheFile) {
  foreign_->set({{.name = "tool", .version = "1.0-1"}});
  server_.script({status(500, "Internal Server Error")});
  ASSERT_TRUE(lookup().wrote);
  const std::string before = slurp(statusFile());

  const LookupReport report = lookup();

  EXPECT_FALSE(report.wrote);
  EXPECT_EQ(slurp(statusFile()), before);
}

TEST_F(AurLookupTest, OneLookupCreatesOnlyAurStatusJsonNextToTheSnapshot) {
  fs::create_directories(cacheDirectory());
  std::ofstream(cacheDirectory() / std::string(holonight_packages_persistence::kSnapshotFileName)) << "{}";
  foreign_->set({{.name = "tool", .version = "1.0-1"}});
  server_.script({ok(multiinfoOf({aurRecord("tool", "1.1-1")}))});

  lookup();

  std::set<std::string> files;
  for (const auto& item : fs::recursive_directory_iterator(fs::path(directory_.path().toStdString()))) {
    files.insert(fs::relative(item.path(), fs::path(directory_.path().toStdString())).string());
  }
  EXPECT_EQ(files, (std::set<std::string>{"cache", "cache/update-snapshot.json", "cache/aur-status.json"}));
  EXPECT_EQ(stored().link_templates.size(), 2U);
}

TEST_F(AurLookupTest, AnUninstalledPackageIsDroppedOnASuccessfulLookup) {
  foreign_->set({{.name = "kept", .version = "1.0-1"}, {.name = "removed", .version = "1.0-1"}});
  server_.script({
      ok(multiinfoOf({aurRecord("kept", "1.0-1"), aurRecord("removed", "1.0-1")})),
      ok(multiinfoOf({aurRecord("kept", "1.0-1")})),
  });
  lookup();
  ASSERT_TRUE(entry("removed").has_value());

  foreign_->set({{.name = "kept", .version = "1.0-1"}});
  lookup();

  EXPECT_TRUE(entry("kept").has_value());
  EXPECT_FALSE(entry("removed").has_value());
}

TEST_F(AurLookupTest, APackageDroppedByTheAurBecomesNotFound) {
  foreign_->set({{.name = "tool", .version = "1.0-1"}});
  server_.script({ok(multiinfoOf({aurRecord("tool", "1.1-1")})), ok(multiinfoOf({}))});
  lookup();
  ASSERT_EQ(entry("tool")->classification, AurClassification::AurUpdate);

  const LookupReport report = lookup();

  EXPECT_EQ(entry("tool")->classification, AurClassification::NotFound);
  EXPECT_TRUE(entry("tool")->last_error.empty());
  EXPECT_TRUE(report.external_updates.empty());
}

TEST_F(AurLookupTest, AnEmptyForeignListMakesNoRequestAndClearsTheEntries) {
  foreign_->set({{.name = "tool", .version = "1.0-1"}});
  server_.script({ok(multiinfoOf({aurRecord("tool", "1.1-1")}))});
  lookup();

  foreign_->set({});
  lookup();

  EXPECT_EQ(server_.requests().size(), 1U);
  EXPECT_TRUE(stored().entries.empty());
}

TEST_F(AurLookupTest, SaveFailurePublishesCountsFromTheRetainedFile) {
  foreign_->set(foreignOf({"tool"}));
  server_.script({ok(multiinfoOf({aurRecord("tool", "2-1")}))});
  ASSERT_TRUE(lookup().wrote);
  const auto before = slurp(statusFile());
  store_ = std::make_shared<JsonAurStatusStore>(
      statusFile(), holonight_packages_persistence::JsonAurStatusStoreHooks{.before_rename = [] { return false; }});
  server_.script({ok(multiinfoOf({aurRecord("tool", "1.0-1")}))});

  const auto report = lookup();
  EXPECT_FALSE(report.wrote);
  EXPECT_EQ(report.external_updates.at("aur"), 1U);
  EXPECT_NE(report.detail.find("cannot save"), std::string::npos);
  EXPECT_EQ(slurp(statusFile()), before);
}

TEST_F(AurLookupTest, DisabledMakesNoRequestAndNoWrite) {
  enabled_ = false;
  foreign_->set({{.name = "tool", .version = "1.0-1"}});

  const LookupReport report = lookup();

  EXPECT_TRUE(server_.requests().empty());
  EXPECT_FALSE(report.wrote);
  EXPECT_TRUE(report.external_updates.empty());
  EXPECT_FALSE(fs::exists(statusFile()));
  EXPECT_EQ(foreign_->calls(), 0);
}

TEST_F(AurLookupTest, ARefusalFailsTheRemainingBatchesWithoutARequest) {
  foreign_->set(foreignOf(numberedNames(400)));
  server_.script({status(429, "Too Many Requests", {{"Retry-After", "60"}})});

  lookup();

  EXPECT_EQ(server_.requests().size(), 1U);
  const AurStatus status_after = stored();
  ASSERT_EQ(status_after.entries.size(), 400U);
  for (const AurEntry& item : status_after.entries) {
    ASSERT_NE(item.last_error.find("429"), std::string::npos) << item.name;
  }
}

TEST_F(AurLookupTest, AFailedForeignListMakesNoRequestAndNoWrite) {
  foreign_->fail("database locked");

  const LookupReport report = lookup();

  EXPECT_TRUE(server_.requests().empty());
  EXPECT_FALSE(report.wrote);
  EXPECT_NE(report.detail.find("database locked"), std::string::npos);
}

TEST_F(AurLookupTest, LoadStoredReadsTheCountsWithoutARequest) {
  foreign_->set({{.name = "tool", .version = "1.0-1"}});
  server_.script({ok(multiinfoOf({aurRecord("tool", "1.1-1")}))});
  lookup();

  const AurLookupRunner runner = makeRunner();
  EXPECT_EQ(runner.loadStored().external_updates, (std::map<std::string, std::uint32_t>{{"aur", 1}}));
  enabled_ = false;
  EXPECT_TRUE(runner.loadStored().external_updates.empty());
  EXPECT_EQ(server_.requests().size(), 1U);
}

}  // namespace
}  // namespace holonight_packages_aur
