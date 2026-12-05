// external-sources-aur T-035 (REQ-F-025, REQ-F-026): the Explore page's search field drives a remote source through
// the controller's 400 ms debounce. The text is set on the real search field; no key or pointer input.
#include "ExploreModel.h"
#include "ExploreSourcesController.h"
#include "fake_explore_source.h"
#include "fake_sources_client.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQmlError>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTest>
#include <QtQml/qqml.h>

#include <gtest/gtest.h>
#include <memory>

namespace {

using holonight_packages_testing::FakeExploreSource;
using holonight_packages_testing::FakeSourcesClient;
using holonight_packages_testing::listSourcesFixture;

class ExploreSourcesViewTest : public ::testing::Test {
 protected:
  static void SetUpTestSuite() {
    qmlRegisterUncreatableType<ExploreModel>("HolonightPackages", 1, 0, "ExploreModel",
                                             QStringLiteral("Provided by the test"));
  }

  void SetUp() override {
    QObject::connect(&engine_, &QQmlEngine::warnings, &engine_, [](const QList<QQmlError>& errors) {
      for (const auto& error : errors) {
        ADD_FAILURE() << qPrintable(error.toString());
      }
    });
    source_->enqueue({});
    model_ = std::make_unique<ExploreModel>(source_);
    ASSERT_TRUE(QTest::qWaitFor([this] { return !model_->loading(); }, 2000));
    client_.setDescriptors(listSourcesFixture());
    QQmlComponent component(&engine_,
                            QUrl::fromLocalFile(QStringLiteral(HOLONIGHT_QML_SOURCE_DIR) + "/explore/ExploreView.qml"));
    ASSERT_EQ(component.status(), QQmlComponent::Ready) << component.errorString().toStdString();
    view_.reset(qobject_cast<QQuickItem*>(component.createWithInitialProperties({
        {QStringLiteral("exploreModel"), QVariant::fromValue(model_.get())},
        {QStringLiteral("sourcesController"), QVariant::fromValue(&controller_)},
    })));
    ASSERT_NE(view_, nullptr);
    view_->setParentItem(window_.contentItem());
    window_.resize(1300, 800);
    view_->setSize(QSizeF(1300, 800));
    window_.show();
    ASSERT_TRUE(QTest::qWaitForWindowExposed(&window_));
    controller_.select(QStringLiteral("aur"));
    field_ = view_->findChild<QQuickItem*>(QStringLiteral("exploreSearchField"));
    ASSERT_NE(field_, nullptr);
  }

  void TearDown() override { view_.reset(); }

  void setText(const QString& text) const {
    ASSERT_TRUE(field_->setProperty("text", text));
    QCoreApplication::processEvents();
  }

  QQmlEngine engine_;
  QQuickWindow window_;
  std::shared_ptr<FakeExploreSource> source_ = std::make_shared<FakeExploreSource>();
  std::unique_ptr<ExploreModel> model_;
  FakeSourcesClient client_;
  ExploreSourcesController controller_{&client_, nullptr};  // the production timing: 400 ms
  std::unique_ptr<QQuickItem> view_;
  QQuickItem* field_ = nullptr;
};

TEST_F(ExploreSourcesViewTest, FiveChangesWithin300msMakeOneSearchWithTheFinalQuery) {
  QElapsedTimer timer;
  timer.start();
  for (const char* text : {"ya", "yay", "yay-", "yay-b", "yay-bin"}) {
    setText(QString::fromLatin1(text));
    QTest::qWait(50);
  }
  ASSERT_LT(timer.elapsed(), 300 + 100);  // the five changes are well inside one debounce window
  EXPECT_TRUE(client_.searches().empty());

  ASSERT_TRUE(QTest::qWaitFor([&] { return !client_.searches().empty(); }, 2000));
  QTest::qWait(600);
  ASSERT_EQ(client_.searches().size(), 1U);
  EXPECT_EQ(client_.searches().front().source, QStringLiteral("aur"));
  EXPECT_EQ(client_.searches().front().argument, QStringLiteral("yay-bin"));
}

TEST_F(ExploreSourcesViewTest, OneChangeMakesOneSearchAfter500ms) {
  QElapsedTimer timer;
  timer.start();
  setText(QStringLiteral("paru"));
  QTest::qWait(200);
  EXPECT_TRUE(client_.searches().empty());  // still inside the debounce

  QTest::qWait(300);
  ASSERT_GE(timer.elapsed(), 500);
  ASSERT_EQ(client_.searches().size(), 1U);
  EXPECT_EQ(client_.searches().front().argument, QStringLiteral("paru"));
}

TEST_F(ExploreSourcesViewTest, OneCharacterShowsTheTooShortTextAndSearchesNothing) {
  setText(QStringLiteral("p"));
  QTest::qWait(600);

  EXPECT_TRUE(client_.searches().empty());
  EXPECT_EQ(controller_.state(), ExploreSourcesController::State::TooShort);
}

TEST_F(ExploreSourcesViewTest, OpeningThePageActivatesTheSources) { EXPECT_GE(client_.activations(), 1); }

}  // namespace
