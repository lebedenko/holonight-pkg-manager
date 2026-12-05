// external-sources-aur REQ-F-020, REQ-NF-003, REQ-C-006 (DESIGN 4.2, D-7): the aur-status.json store.
#include "holonight_packages_persistence/json_aur_status_store.h"

#include "holonight_packages_persistence/cache_locations.h"

#include <QTemporaryDir>

#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace holonight_packages_persistence {
namespace {

namespace fs = std::filesystem;
using holonight_packages_domain::AurClassification;
using holonight_packages_domain::AurEntry;
using holonight_packages_domain::AurFileState;
using holonight_packages_domain::AurStatus;
using holonight_packages_domain::kMaxErrorBytes;
using holonight_packages_domain::kMaxMaintainerBytes;
using holonight_packages_domain::kMaxStatusEntries;

constexpr std::int64_t kNow = 1764400000;

std::string slurp(const fs::path& path) {
  std::ifstream input(path, std::ios::binary);
  std::stringstream buffer;
  buffer << input.rdbuf();
  return buffer.str();
}

void spit(const fs::path& path, const std::string& content) {
  fs::create_directories(path.parent_path());
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  out << content;
}

class AurStatusStoreTest : public ::testing::Test {
 protected:
  void SetUp() override { ASSERT_TRUE(directory_.isValid()); }
  [[nodiscard]] fs::path file() const {
    return fs::path(directory_.path().toStdString()) / "cache" / std::string(kAurStatusFileName);
  }
  [[nodiscard]] AurFileState stateOf(const std::string& content) const {
    spit(file(), content);
    const auto loaded = JsonAurStatusStore(file()).load();
    EXPECT_TRUE(loaded.has_value());
    return loaded.has_value() ? loaded->state : AurFileState::Absent;
  }

 private:
  QTemporaryDir directory_;
};

AurStatus sample() {
  AurStatus status;
  status.link_templates = {
      {.label = "View on AUR", .url = "https://aur.example/packages/{name}"},
      {.label = "View PKGBUILD", .url = "https://aur.example/cgit/aur.git/tree/PKGBUILD?h={base}"},
  };
  status.entries = {
      AurEntry{
          .name = "tool",
          .classification = AurClassification::AurUpdate,
          .installed_version = "1.0-1",
          .aur_version = "1.1-1",
          .maintainer = "alice",
          .out_of_date = 1764300000,
          .last_lookup_at = kNow,
      },
      AurEntry{
          .name = "gone",
          .classification = AurClassification::NotFound,
          .installed_version = "2.0-1",
          .last_lookup_at = kNow,
          .last_error = "HTTP 503",
      },
      AurEntry{
          .name = "split-a",
          .classification = AurClassification::UpToDate,
          .installed_version = "3.0-1",
          .aur_version = "3.0-1",
          .package_base = "split",
          .last_lookup_at = kNow,
      },
      AurEntry{.name = "fresh", .installed_version = "0.1-1", .last_error = "HTTP 500"},  // unknown
  };
  return status;
}

AurStatus sortedByName(AurStatus status) {
  std::ranges::sort(status.entries, {}, &AurEntry::name);
  return status;
}

std::string document(const std::string& packages, const std::string& extra = {}) {
  return R"({"schemaVersion":1,"linkTemplates":[],"packages":[)" + packages + "]" + extra + "}";
}

TEST_F(AurStatusStoreTest, AnAbsentFileLoadsAsAbsent) {
  const auto loaded = JsonAurStatusStore(file()).load();
  ASSERT_TRUE(loaded.has_value());
  EXPECT_EQ(loaded->state, AurFileState::Absent);
  EXPECT_FALSE(loaded->status.has_value());
}

TEST_F(AurStatusStoreTest, SaveThenLoadRoundTripsSortedByName) {
  JsonAurStatusStore store(file());
  ASSERT_TRUE(store.save(sample()).has_value());

  const auto loaded = store.load();
  ASSERT_TRUE(loaded.has_value());
  ASSERT_EQ(loaded->state, AurFileState::Valid);
  EXPECT_EQ(*loaded->status, sortedByName(sample()));
}

TEST_F(AurStatusStoreTest, OutputIsCompactSortedAndDeterministic) {
  JsonAurStatusStore store(file());
  ASSERT_TRUE(store.save(sample()).has_value());
  const std::string first = slurp(file());
  ASSERT_TRUE(store.save(sortedByName(sample())).has_value());

  EXPECT_EQ(slurp(file()), first);
  EXPECT_EQ(first.find('\n'), std::string::npos);
  const auto fresh = first.find(R"("name":"fresh")");
  const auto gone = first.find(R"("name":"gone")");
  const auto split = first.find(R"("name":"split-a")");
  const auto tool = first.find(R"("name":"tool")");
  EXPECT_LT(fresh, gone);
  EXPECT_LT(gone, split);
  EXPECT_LT(split, tool);
}

TEST_F(AurStatusStoreTest, UnsetOptionalKeysAreNotWritten) {
  AurStatus status;
  status.entries = {AurEntry{.name = "fresh", .installed_version = "0.1-1"}};
  ASSERT_TRUE(JsonAurStatusStore(file()).save(status).has_value());

  const std::string text = slurp(file());
  for (const char* key : {"classification", "aurVersion", "base", "maintainer", "outOfDate", "lastError"}) {
    EXPECT_EQ(text.find(key), std::string::npos) << key;
  }
  EXPECT_NE(text.find(R"("lastLookupAt":0)"), std::string::npos);
}

TEST_F(AurStatusStoreTest, FailureBeforeRenameLeavesThePreviousFileByteIdentical) {
  JsonAurStatusStore good(file());
  ASSERT_TRUE(good.save(sample()).has_value());
  const std::string before = slurp(file());

  JsonAurStatusStore failing(file(), {.before_rename = [] { return false; }});
  AurStatus changed = sample();
  changed.entries.front().last_error = "HTTP 429";
  EXPECT_FALSE(failing.save(changed).has_value());

  EXPECT_EQ(slurp(file()), before);
  EXPECT_EQ(good.load()->state, AurFileState::Valid);
  for (const auto& entry : fs::directory_iterator(file().parent_path())) {
    EXPECT_FALSE(entry.path().filename().string().starts_with(".aur-status-")) << entry.path();
  }
}

TEST_F(AurStatusStoreTest, OptOutAtReplacementLeavesThePreviousFileByteIdentical) {
  JsonAurStatusStore good(file());
  ASSERT_TRUE(good.save(sample()));
  const auto before = slurp(file());
  bool enabled = true;
  JsonAurStatusStore guarded(file(), {
                                         .before_rename =
                                             [&] {
                                               enabled = false;
                                               return true;
                                             },
                                         .enabled = [&] { return enabled; },
                                     });
  auto changed = sample();
  changed.entries.front().last_error = "HTTP 503";
  EXPECT_FALSE(guarded.save(changed));
  EXPECT_EQ(slurp(file()), before);
}

// REQ-NF-003: 1000 entries with 200-byte maintainer and error texts stay under 512 KiB once the texts are cut.
TEST_F(AurStatusStoreTest, ThousandEntriesWith200ByteTextsAreUnder512KiB) {
  AurStatus status = sample();
  status.entries.clear();
  for (int index = 0; index < 1000; ++index) {
    status.entries.push_back(AurEntry{
        .name = "package-name-" + std::to_string(index) + "-bin",
        .classification = AurClassification::AurUpdate,
        .installed_version = "1:12.34.56+r789.abcdef0-1",
        .aur_version = "1:12.34.57+r790.abcdef1-2",
        .package_base = "package-name-" + std::to_string(index),
        .maintainer = std::string(200, 'm'),
        .out_of_date = kNow,
        .last_lookup_at = kNow,
        .last_error = std::string(200, 'e'),
    });
  }
  JsonAurStatusStore store(file());
  ASSERT_TRUE(store.save(status).has_value());

  EXPECT_LT(fs::file_size(file()), 512U * 1024U);
  const auto loaded = store.load();
  ASSERT_EQ(loaded->state, AurFileState::Valid);
  ASSERT_EQ(loaded->status->entries.size(), 1000U);
  EXPECT_EQ(loaded->status->entries.front().maintainer->size(), kMaxMaintainerBytes);
  EXPECT_EQ(loaded->status->entries.front().last_error.size(), kMaxErrorBytes);
}

TEST_F(AurStatusStoreTest, TextsAreCutAtAUtf8Boundary) {
  AurStatus status;
  std::string maintainer(kMaxMaintainerBytes - 1, 'a');
  maintainer += "\xC3\xA9";  // a two-byte character straddling the limit
  status.entries = {
      AurEntry{
          .name = "tool",
          .classification = AurClassification::UpToDate,
          .installed_version = "1-1",
          .aur_version = "1-1",
          .maintainer = maintainer,
          .last_lookup_at = kNow,
      },
  };
  JsonAurStatusStore store(file());
  ASSERT_TRUE(store.save(status).has_value());

  const auto loaded = store.load();
  ASSERT_EQ(loaded->state, AurFileState::Valid);
  EXPECT_EQ(*loaded->status->entries.front().maintainer, std::string(kMaxMaintainerBytes - 1, 'a'));
}

TEST_F(AurStatusStoreTest, UnknownKeysAreIgnored) {
  EXPECT_EQ(stateOf(document(R"({"name":"a","installedVersion":"1-1","lastLookupAt":0,"future":true})",
                             R"(,"future":{"x":1})")),
            AurFileState::Valid);
}

TEST_F(AurStatusStoreTest, ACorruptFileLoadsAsInvalid) {
  EXPECT_EQ(stateOf("{not json"), AurFileState::Invalid);
  EXPECT_EQ(stateOf("[]"), AurFileState::Invalid);
  EXPECT_EQ(stateOf(""), AurFileState::Invalid);
}

TEST_F(AurStatusStoreTest, EveryMalformedShapeLoadsAsInvalid) {
  const std::string valid = R"({"name":"a","installedVersion":"1-1","lastLookupAt":0})";
  const std::vector<std::pair<const char*, std::string>> cases = {
      {"schema 2", R"({"schemaVersion":2,"linkTemplates":[],"packages":[]})"},
      {"schema string", R"({"schemaVersion":"1","linkTemplates":[],"packages":[]})"},
      {"no packages", R"({"schemaVersion":1,"linkTemplates":[]})"},
      {"no templates", R"({"schemaVersion":1,"packages":[]})"},
      {"template without url", R"({"schemaVersion":1,"linkTemplates":[{"label":"x"}],"packages":[]})"},
      {"duplicate name", document(valid + "," + valid)},
      {
          "unknown classification",
          document(R"({"name":"a","installedVersion":"1-1","lastLookupAt":0,"classification":"orphan"})"),
      },
      {"fractional time", document(R"({"name":"a","installedVersion":"1-1","lastLookupAt":1.5})")},
      {"string time", document(R"({"name":"a","installedVersion":"1-1","lastLookupAt":"0"})")},
      {
          "fractional out of date",
          document(R"({"name":"a","installedVersion":"1-1","lastLookupAt":0,"outOfDate":2.25})"),
      },
      {"missing name", document(R"({"installedVersion":"1-1","lastLookupAt":0})")},
      {"empty name", document(R"({"name":"","installedVersion":"1-1","lastLookupAt":0})")},
      {"missing installed version", document(R"({"name":"a","lastLookupAt":0})")},
      {"missing last lookup", document(R"({"name":"a","installedVersion":"1-1"})")},
      {"numeric aur version", document(R"({"name":"a","installedVersion":"1-1","lastLookupAt":0,"aurVersion":2})")},
      {
          "long maintainer",
          document(R"({"name":"a","installedVersion":"1-1","lastLookupAt":0,"maintainer":")" +
                   std::string(kMaxMaintainerBytes + 1, 'm') + R"("})"),
      },
      {
          "long error",
          document(R"({"name":"a","installedVersion":"1-1","lastLookupAt":0,"lastError":")" +
                   std::string(kMaxErrorBytes + 1, 'e') + R"("})"),
      },
      {"entry not an object", document("1")},
  };
  for (const auto& [label, content] : cases) {
    EXPECT_EQ(stateOf(content), AurFileState::Invalid) << label;
  }
}

TEST_F(AurStatusStoreTest, TooManyEntriesLoadAsInvalid) {
  std::string rows;
  for (std::size_t index = 0; index <= kMaxStatusEntries; ++index) {
    rows += (index == 0 ? "" : ",") + std::string(R"({"name":"p)") + std::to_string(index) +
            R"(","installedVersion":"1","lastLookupAt":0})";
  }
  EXPECT_EQ(stateOf(document(rows)), AurFileState::Invalid);
}

TEST_F(AurStatusStoreTest, AFileOverTwoMiBLoadsAsInvalid) {
  const std::string padding(static_cast<std::size_t>(JsonAurStatusStore::kMaxFileBytes), ' ');
  EXPECT_EQ(stateOf(document("", R"(,"pad":")" + padding + R"(")")), AurFileState::Invalid);
}

TEST_F(AurStatusStoreTest, ADirectoryInPlaceOfTheFileLoadsAsInvalid) {
  fs::create_directories(file());
  const auto loaded = JsonAurStatusStore(file()).load();
  ASSERT_TRUE(loaded.has_value());
  EXPECT_EQ(loaded->state, AurFileState::Invalid);
}

TEST(AurStatusFileNameTest, SitsNextToTheSnapshot) {
  EXPECT_EQ(kAurStatusFileName, "aur-status.json");
  EXPECT_NE(kAurStatusFileName, kSnapshotFileName);
}

}  // namespace
}  // namespace holonight_packages_persistence
