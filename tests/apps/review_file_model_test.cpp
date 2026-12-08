// aur-build-workflow T-046 (REQ-F-019, REQ-F-061): the review file list.
#include "ReviewFileModel.h"

#include <QSignalSpy>

#include <gtest/gtest.h>

namespace {

using holonight_packages_domain::ReviewFileInfo;

ReviewFileInfo file(const std::string& path, const std::string& kind = "text", const std::string& change = "added") {
  return {.path = path, .kind = kind, .change = change, .size = 4, .sha256 = {}, .detail = {}};
}

TEST(ReviewFileModelTest, KeepsServiceOrder) {
  ReviewFileModel model;
  QSignalSpy count(&model, &ReviewFileModel::countChanged);
  // The service puts install files and the PKGBUILD first; the model does not sort.
  model.setFiles({file("tool.install"), file("PKGBUILD"), file("a.patch"), file("icon.png", "binary", "unchanged")});
  ASSERT_EQ(model.rowCount(), 4);
  EXPECT_EQ(count.count(), 1);
  QStringList paths;
  for (int row = 0; row < model.rowCount(); ++row) {
    paths << model.data(model.index(row), ReviewFileModel::PathRole).toString();
  }
  EXPECT_EQ(paths, (QStringList{"tool.install", "PKGBUILD", "a.patch", "icon.png"}));
  EXPECT_TRUE(model.data(model.index(3), ReviewFileModel::BinaryRole).toBool());
  EXPECT_FALSE(model.data(model.index(3), ReviewFileModel::ChangedRole).toBool());
  EXPECT_TRUE(model.data(model.index(0), ReviewFileModel::ChangedRole).toBool());
}

TEST(ReviewFileModelTest, MarkupInAPathStaysText) {
  ReviewFileModel model;
  model.setFiles({file("<b>x</b>.sh")});
  EXPECT_EQ(model.data(model.index(0), Qt::DisplayRole).toString(), QStringLiteral("<b>x</b>.sh"));
  EXPECT_EQ(model.roleNames().value(ReviewFileModel::PathRole), QByteArray("path"));
}

}  // namespace
