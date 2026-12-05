#pragma once

// external-sources-aur (DESIGN 11): the workspace with the GUI objects of the external sources over a
// FakeSourcesClient, a recording link opener and a fixture AUR status. States and selections are set through the
// controller and model APIs; buttons are activated by emitting their clicked() signal. No pointer or focus input
// (REQ-C-009).
#include "ExploreSourcesController.h"
#include "ExternalUpdatesModel.h"
#include "ForeignStatusPresenter.h"
#include "LinkOpener.h"
#include "fake_sources_client.h"
#include "runtime_workspace.h"

#include <QMetaObject>
#include <QQuickItem>
#include <QTest>

#include <chrono>
#include <functional>
#include <vector>

namespace holonight_runtime_testing {

class RuntimeExternalSources : public RuntimeControls {
 protected:
  RuntimeExternalSources()
      : opener_([this](const QUrl& url) {
          opened_.push_back(url);
          return true;
        }),
        controller_(&client_, &opener_,
                    ExploreSourcesController::Timing{
                        .search_debounce = std::chrono::milliseconds{10},
                        .details_delay = std::chrono::milliseconds{10},
                    }),
        presenter_(controller_.sources()),
        external_(&updateStatus(), controller_.sources()) {}

  void SetUp() override {}  // each suite loads the workspace with its own page

  // The view goes first: its bindings reference the objects of this fixture.
  void TearDown() override {
    view()->setSource(QUrl());
    RuntimeControls::TearDown();
  }

  void prepareInstalled(InstalledPackagesModel& model) override {
    model.setForeignStatus(&presenter_);
    QObject::connect(&model, &InstalledPackagesModel::statusChanged, &controller_,
                     [this, &model] { controller_.results()->setLocalForeignNames(model.foreignNames()); });
  }

  void load(const QString& page, holonight_packages_domain::ExploreSnapshot snapshot = {}) {
    loadWorkspace(
        {
            {QStringLiteral("currentPage"), page},
            {QStringLiteral("exploreSources"), QVariant::fromValue(&controller_)},
            {QStringLiteral("externalUpdates"), QVariant::fromValue(&external_)},
            {QStringLiteral("linkOpener"), QVariant::fromValue(&opener_)},
        },
        std::move(snapshot));
  }

  QQuickItem* item(const char* name) {
    auto* found = visualObject(*view()->rootObject(), QString::fromLatin1(name));
    EXPECT_NE(found, nullptr) << name;
    return found;
  }
  QQuickItem* maybeItem(const char* name) { return visualObject(*view()->rootObject(), QString::fromLatin1(name)); }
  // Every item in the subtree of `root` that satisfies `match`.
  static void collect(QQuickItem& root, const std::function<bool(QQuickItem&)>& match,
                      std::vector<QQuickItem*>& found) {
    if (match(root)) {
      found.push_back(&root);
    }
    for (auto* child : root.childItems()) {
      collect(*child, match, found);
    }
  }
  // The visible labels of the subtree whose plain text contains `text`.
  static std::vector<QQuickItem*> visibleLabelsContaining(QQuickItem& root, const QString& text) {
    std::vector<QQuickItem*> found;
    collect(
        root,
        [&](QQuickItem& candidate) {
          return candidate.isVisible() && candidate.property("rawText").toString().contains(text);
        },
        found);
    return found;
  }
  static bool click(QObject* button) {
    const bool sent = button != nullptr && QMetaObject::invokeMethod(button, "clicked");
    QCoreApplication::processEvents();
    return sent;
  }

  holonight_packages_testing::FakeSourcesClient client_;
  std::vector<QUrl> opened_;
  LinkOpener opener_;
  ExploreSourcesController controller_;
  ForeignStatusPresenter presenter_;
  ExternalUpdatesModel external_;
};

}  // namespace holonight_runtime_testing
