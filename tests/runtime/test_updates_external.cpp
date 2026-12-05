// external-sources-aur T-039 (REQ-F-012, REQ-F-017): the informational external-update groups of the Updates page,
// in the compiled module and both styles.
#include "runtime_external_sources.h"

#include <string>

namespace {

using holonight_packages_domain::AurClassification;
using holonight_packages_domain::AurEntry;
using holonight_packages_domain::AurStatus;
using holonight_packages_testing::listSourcesFixture;
using holonight_runtime_testing::RuntimeExternalSources;
using holonight_runtime_testing::visualObject;

AurEntry update(const std::string& name) {
  return {
      .name = name,
      .classification = AurClassification::AurUpdate,
      .installed_version = "1.0-1",
      .aur_version = "1.1-1",
      .package_base = {},
      .maintainer = "alice",
      .out_of_date = {},
      .last_lookup_at = 1'764'400'000,
      .last_error = {},
  };
}

class RuntimeUpdatesExternal : public RuntimeExternalSources {
 protected:
  void loadUpdates() {
    client_.setDescriptors(listSourcesFixture());
    updateStatus().setValues(true, 0, QStringLiteral("ready"));
    updateStatus().setExternalUpdates({{QStringLiteral("aur"), 2U}});
    external_.setStatus(AurStatus{.link_templates = {}, .entries = {update("one"), update("two")}});
    load(QStringLiteral("updates"));
    group_ = item("externalUpdateGroup_aur");
    ASSERT_NE(group_, nullptr);
  }

  QQuickItem* group_ = nullptr;
};

TEST_F(RuntimeUpdatesExternal, GroupShowsTheCountAndTheDescriptorNote) {
  loadUpdates();

  EXPECT_TRUE(group_->isVisible());
  EXPECT_EQ(visualObject(*group_, QStringLiteral("externalUpdateGroupTitle"))->property("text").toString(),
            QStringLiteral("AUR updates: 2"));
  auto* note = visualObject(*group_, QStringLiteral("externalUpdateGroupNote"));
  ASSERT_NE(note, nullptr);
  EXPECT_TRUE(note->isVisible());
  EXPECT_EQ(note->property("text").toString(),
            QStringLiteral("Not part of Update system…. Update these with an AUR helper such as yay."));
  EXPECT_FALSE(visibleLabelsContaining(*group_, QStringLiteral("one  1.0-1 → 1.1-1")).empty());
  EXPECT_FALSE(visibleLabelsContaining(*group_, QStringLiteral("two  1.0-1 → 1.1-1")).empty());
  EXPECT_EQ(updateStatus().badgeText(), QString());  // the repository badge ignores the AUR count
}

TEST_F(RuntimeUpdatesExternal, GroupHasNoButton) {
  loadUpdates();

  std::vector<QQuickItem*> buttons;
  collect(
      *group_, [](QQuickItem& candidate) { return candidate.metaObject()->indexOfSignal("clicked()") >= 0; }, buttons);
  EXPECT_TRUE(buttons.empty());
}

TEST_F(RuntimeUpdatesExternal, NoExternalCountShowsNoGroup) {
  client_.setDescriptors(listSourcesFixture());
  load(QStringLiteral("updates"));

  EXPECT_EQ(maybeItem("externalUpdateGroup_aur"), nullptr);
}

}  // namespace
