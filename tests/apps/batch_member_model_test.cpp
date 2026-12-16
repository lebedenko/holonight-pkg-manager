// aur-bulk-update T-040: the members of the batch shown, with the building member, the install checks and the
// members a rejected preview named.
#include "BatchMemberModel.h"

#include <QSignalSpy>

#include <gtest/gtest.h>
#include <string>
#include <vector>

namespace {

using holonight_packages_domain::BatchState;
using holonight_packages_domain::BatchSummary;
using holonight_packages_domain::MemberState;
using holonight_packages_domain::MemberSummary;

MemberSummary member(const std::string& pkgbase, MemberState state, std::string reason_text = {}) {
  return {
      .pkgbase = pkgbase,
      .pkgnames = {pkgbase},
      .build = {},
      .state = state,
      .reason = {},
      .reason_text = std::move(reason_text),
      .installed_version = "1.0-1",
      .new_version = "1.1-1",
  };
}

BatchSummary batchOf(std::vector<MemberSummary> members, std::string current = {}) {
  return {
      .id = std::string(32, 'b'),
      .state = BatchState::Building,
      .reason = {},
      .reason_text = {},
      .current = std::move(current),
      .created_at = 1,
      .ended_at = 0,
      .members = std::move(members),
      .build_only = {},
  };
}

TEST(BatchMemberModelTest, TheCurrentMemberAndTheReasonsAreShown) {
  BatchMemberModel model;
  model.setMembers(batchOf(
                       {
                           member("one", MemberState::Built),
                           member("two", MemberState::Building),
                           member("three", MemberState::Failed, "the build failed"),
                       },
                       "two"),
                   {}, {});
  ASSERT_EQ(model.count(), 3);
  EXPECT_FALSE(model.data(model.index(0), BatchMemberModel::CurrentRole).toBool());
  EXPECT_TRUE(model.data(model.index(1), BatchMemberModel::CurrentRole).toBool());
  EXPECT_EQ(model.data(model.index(1), BatchMemberModel::StateRole).toString(), QStringLiteral("building"));
  EXPECT_EQ(model.data(model.index(2), BatchMemberModel::ReasonTextRole).toString(),
            QStringLiteral("the build failed"));
  EXPECT_EQ(model.data(model.index(2), BatchMemberModel::NewVersionRole).toString(), QStringLiteral("1.1-1"));
}

TEST(BatchMemberModelTest, ChecksAndFlagsFollowTheFlowAndARowCheckIsARequest) {
  BatchMemberModel model;
  const auto batch = batchOf({member("one", MemberState::Built), member("two", MemberState::Built)});
  model.setMembers(batch, {"one", "two"}, {"two"});
  EXPECT_TRUE(model.data(model.index(0), BatchMemberModel::CheckedRole).toBool());
  EXPECT_FALSE(model.data(model.index(0), BatchMemberModel::FlaggedRole).toBool());
  EXPECT_TRUE(model.data(model.index(1), BatchMemberModel::FlaggedRole).toBool());

  QSignalSpy requested(&model, &BatchMemberModel::checkRequested);
  model.setChecked(1, false);
  ASSERT_EQ(requested.count(), 1);
  EXPECT_EQ(requested.front().at(0).toString(), QStringLiteral("two"));
  EXPECT_FALSE(requested.front().at(1).toBool());
  EXPECT_TRUE(model.data(model.index(1), BatchMemberModel::CheckedRole).toBool());  // the flow decides

  QSignalSpy changed(&model, &QAbstractItemModel::dataChanged);
  model.setMembers(batch, {"one"}, {"two"});
  EXPECT_EQ(changed.count(), 1);
  EXPECT_FALSE(model.data(model.index(1), BatchMemberModel::CheckedRole).toBool());
  for (const QByteArray& role : model.roleNames()) {
    EXPECT_FALSE(role.toLower().contains("size")) << role.toStdString();
  }
}

}  // namespace
