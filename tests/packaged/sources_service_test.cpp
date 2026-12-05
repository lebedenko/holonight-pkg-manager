// external-sources-aur REQ-F-002, REQ-F-025 (DESIGN 5.6): SourcesService without D-Bus.
#include "SourceRegistry.h"
#include "SourcesService.h"
#include "fake_remote_source.h"
#include "holonight_packages_application/update_check_runtime.h"

#include <QTest>

#include <gtest/gtest.h>
#include <memory>
#include <optional>

namespace {

using holonight_packages_application::SearchOutcome;
using holonight_packages_domain::ExternalRecord;
using holonight_packages_domain::ExternalSearchResult;
using holonight_packages_domain::SourceDescriptor;
using holonight_packages_domain::SourceErrorCode;
using holonight_packages_domain::SourceTrust;
using holonight_packages_testing::FakeRemoteSource;

constexpr int kWaitMs = 5000;

SourceDescriptor fake() {
  return {
      .id = "fake",
      .label = "Fake",
      .available = true,
      .unavailable_reason = {},
      .trust = SourceTrust::Community,
      .remote = true,
      .has_details = true,
      .can_install = false,
      .trust_notice = {},
      .updates_note = {},
      .install_note = {},
  };
}

class SourcesServiceTest : public ::testing::Test {
 protected:
  void build(holonight_packages_application::InteractivePolicy policy = {}) {
    source_ = std::make_shared<FakeRemoteSource>(fake(), policy);
    registry_.add(source_);
    service_ = std::make_unique<SourcesService>(
        &registry_, [] { return std::make_unique<holonight_packages_application::QtOneShotTimer>(); });
  }

  SourceRegistry registry_;
  std::shared_ptr<FakeRemoteSource> source_;
  std::unique_ptr<SourcesService> service_;
};

TEST_F(SourcesServiceTest, SearchReturnsWithoutAReplyAndRepliesFromTheCompletion) {
  build();
  std::optional<SearchOutcome> replied;
  service_->search("fake", QStringLiteral("tool"), [&](SearchOutcome outcome) { replied = std::move(outcome); });
  EXPECT_FALSE(replied.has_value());  // the call returned; the reply is delayed
  ASSERT_EQ(source_->searches().size(), 1U);

  const ExternalRecord record{.name = "tool", .id = "tool", .version = "1.0-1", .trust = SourceTrust::Community};
  ASSERT_TRUE(source_->completeSearch(ExternalSearchResult{.records = {record}, .dropped = 0}));
  EXPECT_FALSE(replied.has_value());  // the completion is queued, never delivered inside the call
  ASSERT_TRUE(QTest::qWaitFor([&] { return replied.has_value(); }, kWaitMs));
  ASSERT_TRUE(replied->has_value());
  EXPECT_EQ((*replied)->records.front().name, "tool");
}

TEST_F(SourcesServiceTest, ShortQueryMakesNoRequest) {
  build({.min_spacing = std::chrono::milliseconds{1000}, .min_query_length = 2});
  for (const QString& query : {QString(), QStringLiteral("a"), QStringLiteral("  a  ")}) {
    std::optional<SearchOutcome> replied;
    service_->search("fake", query, [&](SearchOutcome outcome) { replied = std::move(outcome); });
    ASSERT_TRUE(replied.has_value()) << query.toStdString();
    ASSERT_FALSE(replied->has_value());
    EXPECT_EQ(replied->error().code, SourceErrorCode::InvalidArgument);
  }
  EXPECT_TRUE(source_->searches().empty());

  std::optional<SearchOutcome> replied;
  service_->search("fake", QStringLiteral(" ab "), [&](SearchOutcome outcome) { replied = std::move(outcome); });
  ASSERT_EQ(source_->searches().size(), 1U);
  EXPECT_EQ(source_->searches().front(), "ab");  // trimmed
}

}  // namespace
