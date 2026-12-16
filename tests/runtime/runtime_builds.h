#pragma once

// aur-build-workflow DESIGN 10.1, T-048..T-054: the workspace with the build view-model over a scripted
// FakeBuildsClient and the real TransactionController over a FakeTransactionService, on top of the external-sources
// fixture (MockPackageSource and the real presentation and filter models). Replies are delivered by the test; buttons
// are activated by emitting their clicked() signal. No pointer or focus input (REQ-C-010).
#include "BuildsController.h"
#include "TransactionController.h"
#include "fake_builds_client.h"
#include "fake_package_list_refresh.h"
#include "fake_transaction_service.h"
#include "runtime_external_sources.h"

#include <QQuickItem>
#include <QTest>

#include <string>
#include <utility>
#include <vector>

namespace holonight_runtime_testing {

// A fixture descriptor text: the dialog must show this, never a text of its own (REQ-F-022).
inline constexpr const char* kFixtureNotice = "Fixture notice: recipes are user-written; install runs as root.";

class RuntimeBuilds : public RuntimeExternalSources {
 protected:
  static constexpr const char* kBuild = "0123456789abcdef0123456789abcdef";

  RuntimeBuilds() {
    transactions_.setLocalInstallNotice([] { return QString::fromLatin1(kFixtureNotice); });
  }

  // The AUR descriptor can install, with the fixture notice.
  static std::vector<holonight_packages_domain::SourceDescriptor> buildDescriptors() {
    auto descriptors = holonight_packages_testing::listSourcesFixture();
    descriptors.back().can_install = true;
    descriptors.back().install_note.clear();
    descriptors.back().trust_notice = kFixtureNotice;
    return descriptors;
  }

  // The workspace on `page` with the sources, the AUR status and the build view-model.
  void loadBuilds(const QString& page, holonight_packages_domain::AurStatus status = {},
                  holonight_packages_domain::ExploreSnapshot snapshot = {}) {
    client_.setDescriptors(buildDescriptors());
    presenter_.setStatus(status);
    external_.setStatus(status);
    builds_.setAurStatus(status);
    service_.setVersion(helper_version_);
    QVariantMap properties{
        {QStringLiteral("currentPage"), page},
        {QStringLiteral("exploreSources"), QVariant::fromValue(&controller_)},
        {QStringLiteral("externalUpdates"), QVariant::fromValue(&external_)},
        {QStringLiteral("linkOpener"), QVariant::fromValue(&opener_)},
        {QStringLiteral("transactionController"), QVariant::fromValue(&transactions_)},
        {QStringLiteral("buildsController"), QVariant::fromValue(&builds_)},
    };
    properties.insert(extra_properties_);  // aur-bulk-update: the batch view-model
    loadWorkspace(properties, std::move(snapshot));
    deliver();  // the startup ListBuilds: nothing to reattach
  }

  // Every scripted reply, the helper probes, and the bindings they change.
  virtual void deliver() {
    pipeline_.deliver();
    service_.completeProbes();
    pipeline_.deliver();
    QCoreApplication::processEvents();
  }

  // An item of the workspace or of a popup (the dialogs live in the overlay, outside the root object).
  QQuickItem* find(const char* name) { return visualObject(*view()->contentItem(), QString::fromLatin1(name)); }
  // A list creates its delegates at polish time: wait for the item before judging it.
  QQuickItem* shown(const char* name) {
    QQuickItem* found = nullptr;
    (void)QTest::qWaitFor(
        [&] {
          found = find(name);
          return found != nullptr && found->isVisible();
        },
        2000);
    EXPECT_NE(found, nullptr) << name;
    EXPECT_TRUE(found == nullptr || found->isVisible()) << name;
    return found;
  }
  // A popup of the workspace (a Popup is no item) is open.
  bool popupOpen(const char* name) {
    auto* popup = view()->rootObject()->findChild<QObject*>(QString::fromLatin1(name));
    EXPECT_NE(popup, nullptr) << name;
    return popup != nullptr && popup->property("opened").toBool();
  }
  // A visible label under `container` shows `text`, once the layout has settled.
  bool showsLabel(const char* container, const QString& text) {
    return QTest::qWaitFor(
        [&] {
          auto* root = find(container);
          return root != nullptr && root->isVisible() && root->width() > 0 &&
                 visibleLabelsContaining(*root, text).size() == 1U;
        },
        2000);
  }
  QString textOf(const char* name) {
    auto* found = find(name);
    return found != nullptr && found->isVisible() ? found->property("text").toString() : QString();
  }
  bool press(const char* name) {
    auto* button = find(name);
    EXPECT_NE(button, nullptr) << name;
    EXPECT_TRUE(button == nullptr || (button->isVisible() && button->isEnabled())) << name;
    const bool sent = click(button);
    deliver();
    return sent;
  }

  static holonight_packages_domain::BuildSummary summary(const std::string& name,
                                                         holonight_packages_domain::BuildState state) {
    holonight_packages_domain::BuildSummary result;
    result.id = kBuild;
    result.pkgname = name;
    result.pkgbase = name;
    result.state = state;
    result.commit = std::string(40, 'c');
    return result;
  }

  static holonight_packages_domain::ReviewFileInfo file(std::string path, std::string kind = "text",
                                                        std::string change = "unchanged") {
    return {
        .path = std::move(path),
        .kind = std::move(kind),
        .change = std::move(change),
        .size = 120,
        .sha256 = {},
        .detail = {},
    };
  }

  // begin(name, intent) up to the review with `files` and the first text `text`.
  void toReview(const QString& name, const QString& intent,
                std::vector<holonight_packages_domain::ReviewFileInfo> files,
                holonight_packages_domain::ReviewKind kind = holonight_packages_domain::ReviewKind::Full,
                std::string text = "pkgname=fixture\n") {
    holonight_packages_domain::BuildPlanReply planned;
    planned.summary = summary(name.toStdString(), holonight_packages_domain::BuildState::Reviewing);
    planned.review_kind = kind;
    pipeline_.plan_replies.emplace_back(planned);
    pipeline_.review_files_replies.emplace_back(
        holonight_packages_domain::BuildReviewFilesReply{.result = {}, .files = std::move(files)});
    pipeline_.review_text_replies.emplace_back(holonight_packages_domain::BuildReviewTextReply{
        .result = {},
        .text = std::move(text),
        .truncated = false,
        .total = 0,
    });
    ASSERT_TRUE(builds_.begin(name, intent));
    deliver();
    ASSERT_EQ(builds_.state(), QStringLiteral("notice"));
    ASSERT_TRUE(press("buildContinueButton"));
    ASSERT_EQ(builds_.state(), QStringLiteral("reviewing"));
  }

  // From the review to a running build.
  void toBuilding() {
    ASSERT_TRUE(press("buildApproveButton"));
    ASSERT_EQ(builds_.state(), QStringLiteral("building"));
  }

  // From a running build to the ready page with `outputs`.
  void toReady(std::vector<holonight_packages_domain::BuildOutput> outputs) {
    pipeline_.artifacts_replies.emplace_back(
        holonight_packages_domain::BuildArtifactsReply{.result = {}, .outputs = std::move(outputs)});
    pipeline_.emitState(
        {.build = kBuild, .state = holonight_packages_domain::BuildState::Ready, .reason = {}, .reason_text = {}});
    deliver();
    ASSERT_EQ(builds_.state(), QStringLiteral("ready"));
  }

  void ready(const QString& name, std::vector<holonight_packages_domain::BuildOutput> outputs) {
    toReview(name, QStringLiteral("install"), {file("PKGBUILD")});
    toBuilding();
    toReady(std::move(outputs));
  }

  static holonight_packages_domain::BuildOutput output(const std::string& name, bool preselected,
                                                       bool installed = false) {
    return {
        .pkgname = name,
        .version = "1.1-1",
        .arch = "x86_64",
        .kind = holonight_packages_domain::OutputKind::Regular,
        .preselected = preselected,
        .installed = installed,
        .size = 4096,
    };
  }

  static holonight_packages_domain::BuiltFileHandle handle(const std::string& name) {
    return {
        .pkgname = name,
        .pkgbase = name,
        .version = "1.1-1",
        .arch = "x86_64",
        .sha256 = std::string(64, 'f'),
        .descriptor = std::make_shared<const holonight_packages_domain::FileDescriptor>(),
    };
  }

  // The helper preview of plan (b) for `names`, as the confirmation shows it.
  static holonight_packages_domain::ResolvedPlan localPlan(const std::vector<std::string>& names) {
    holonight_packages_domain::ResolvedPlan plan;
    plan.action = holonight_packages_domain::PlanAction::InstallLocal;
    for (const std::string& name : names) {
      plan.changes.push_back(holonight_packages_domain::PlannedChange{
          .name = name,
          .kind = holonight_packages_domain::ChangeKind::Target,
          .old_version = "",
          .new_version = "1.1-1",
          .repository = "",
      });
    }
    return plan;
  }

  std::uint32_t helper_version_ = 4;
  QVariantMap extra_properties_;
  holonight_packages_testing::FakeBuildsClient pipeline_;
  holonight_packages_testing::FakeTransactionService service_;
  holonight_packages_testing::FakePackageListRefresh refresh_;
  TransactionController transactions_{service_, refresh_};
  BuildsController builds_{pipeline_, transactions_, [] { return std::string(kFixtureNotice); }};
};

}  // namespace holonight_runtime_testing
