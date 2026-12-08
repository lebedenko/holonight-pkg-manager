// aur-build-workflow T-046 (REQ-F-041): the outputs of a ready build and their selection.
#include "BuildOutputModel.h"

#include <QSignalSpy>

#include <gtest/gtest.h>

namespace {

using holonight_packages_domain::BuildOutput;
using holonight_packages_domain::OutputKind;

BuildOutput output(const std::string& name, bool preselected, OutputKind kind = OutputKind::Regular) {
  return {
      .pkgname = name,
      .version = "1.0-1",
      .arch = "x86_64",
      .kind = kind,
      .preselected = preselected,
      .installed = false,
      .size = 10,
  };
}

TEST(BuildOutputModelTest, SplitPackageOutputsPreselectOnlyTheRequestedOne) {
  BuildOutputModel model;
  // The flow passes its selection: the service preselects the requested package only.
  model.setOutputs({output("tool", true), output("tool-docs", false), output("tool-debug", false, OutputKind::Debug)},
                   {"tool"});
  ASSERT_EQ(model.rowCount(), 3);
  EXPECT_EQ(model.selectedCount(), 1);
  EXPECT_TRUE(model.data(model.index(0), BuildOutputModel::SelectedRole).toBool());
  EXPECT_FALSE(model.data(model.index(1), BuildOutputModel::SelectedRole).toBool());
  EXPECT_FALSE(model.data(model.index(2), BuildOutputModel::SelectedRole).toBool());
  EXPECT_TRUE(model.data(model.index(2), BuildOutputModel::DebugRole).toBool());
}

TEST(BuildOutputModelTest, ToggleAsksTheFlowAndDoesNotChangeTheRow) {
  BuildOutputModel model;
  model.setOutputs({output("tool", true), output("tool-docs", false)}, {"tool"});
  QSignalSpy requested(&model, &BuildOutputModel::selectionRequested);
  model.setSelected(1, true);
  model.setSelected(7, true);  // out of range: ignored
  ASSERT_EQ(requested.count(), 1);
  EXPECT_EQ(requested.front().at(0).toString(), QStringLiteral("tool-docs"));
  EXPECT_TRUE(requested.front().at(1).toBool());
  EXPECT_EQ(model.selectedCount(), 1);  // the flow's answer arrives through setOutputs
  model.setOutputs({output("tool", true), output("tool-docs", false)}, {"tool", "tool-docs"});
  EXPECT_EQ(model.selectedCount(), 2);
}

}  // namespace
