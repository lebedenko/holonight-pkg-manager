// aur-build-workflow T-049 (REQ-F-019, REQ-F-020, REQ-F-061): the review pages in the compiled module and both
// styles. No pointer or focus input (REQ-C-010).
#include "runtime_builds.h"

#include <QQuickItem>
#include <QTextDocument>

#include <string>
#include <vector>

namespace {

using holonight_packages_domain::BuildReviewTextReply;
using holonight_packages_domain::ReviewFileInfo;
using holonight_packages_domain::ReviewKind;
using holonight_runtime_testing::RuntimeBuilds;
using holonight_runtime_testing::visualObject;

class RuntimeBuildsReview : public RuntimeBuilds {
 protected:
  // The delegate of the list row `row`.
  QQuickItem* row(int index) {
    auto* list = find("reviewFileList");
    QQuickItem* found = nullptr;
    EXPECT_TRUE(QTest::qWaitFor(
        [&] {
          QMetaObject::invokeMethod(list, "itemAtIndex", Q_RETURN_ARG(QQuickItem*, found), Q_ARG(int, index));
          return found != nullptr;
        },
        2000));
    return found;
  }
  QString rowPath(int index) {
    auto* found = row(index);
    return found != nullptr ? visualObject(*found, QStringLiteral("reviewFilePath"))->property("text").toString()
                            : QString();
  }
};

// REQ-F-019.
TEST_F(RuntimeBuildsReview, TheFirstEntriesAndTheBinaryLineShowInBothStyles) {
  loadBuilds(QStringLiteral("installed"));
  ReviewFileInfo binary = file("logo.png", "binary");
  binary.size = 2048;
  binary.sha256 = std::string(64, 'e');
  toReview(QStringLiteral("foo"), QStringLiteral("install"),
           {file("foo.install"), file("PKGBUILD"), file(".SRCINFO"), file("z.patch"), binary});

  ASSERT_NE(shown("reviewFileList"), nullptr);
  EXPECT_EQ(rowPath(0), QStringLiteral("foo.install"));
  EXPECT_EQ(rowPath(1), QStringLiteral("PKGBUILD"));
  EXPECT_EQ(rowPath(2), QStringLiteral(".SRCINFO"));
  EXPECT_EQ(rowPath(4), QStringLiteral("logo.png"));
  auto* binary_line = visualObject(*row(4), QStringLiteral("reviewFileBinary"));
  ASSERT_NE(binary_line, nullptr);
  EXPECT_TRUE(binary_line->isVisible());
  EXPECT_EQ(binary_line->property("text").toString(),
            QStringLiteral("Binary file, 2048 bytes, SHA-256 %1").arg(QString(64, QLatin1Char('e'))));
  EXPECT_FALSE(visualObject(*row(0), QStringLiteral("reviewFileBinary"))->isVisible());

  // The first entry is shown at once; the binary one is never asked for, even when chosen.
  EXPECT_EQ(pipeline_.callsStartingWith("GetReviewText " + std::string(kBuild) + " 0 file"), 1U);
  EXPECT_FALSE(row(4)->isEnabled());
  ASSERT_TRUE(click(row(4)));
  deliver();
  EXPECT_EQ(pipeline_.callsStartingWith("GetReviewText " + std::string(kBuild) + " 4"), 0U);
  EXPECT_EQ(builds_.reviewIndex(), 0);
}

TEST_F(RuntimeBuildsReview, ClosingTheReviewUsesCancellation) {
  loadBuilds(QStringLiteral("installed"));
  toReview(QStringLiteral("foo"), QStringLiteral("install"), {file("PKGBUILD")});
  auto* popup = view()->rootObject()->findChild<QObject*>(QStringLiteral("buildDialog"));
  ASSERT_NE(popup, nullptr);
  ASSERT_TRUE(QMetaObject::invokeMethod(popup, "close"));
  ASSERT_TRUE(QTest::qWaitFor(
      [&] {
        deliver();
        return pipeline_.callsStartingWith("Cancel " + std::string(kBuild)) == 1;
      },
      3000));
  EXPECT_EQ(pipeline_.callsStartingWith("Approve "), 0U);
}

// REQ-F-061.
TEST_F(RuntimeBuildsReview, MarkupIsShownLiterally) {
  loadBuilds(QStringLiteral("installed"));
  const QString markup = QStringLiteral("<b>bold</b> <a href=\"https://example.invalid/\">link</a>");
  toReview(QStringLiteral("foo"), QStringLiteral("install"), {file("PKGBUILD")}, ReviewKind::Full,
           markup.toStdString());

  auto* text = shown("reviewText");
  ASSERT_NE(text, nullptr);
  EXPECT_EQ(text->property("textFormat").toInt(), static_cast<int>(Qt::PlainText));
  EXPECT_EQ(text->property("text").toString(), markup);
  // A rich document would hold only "bold link"; the plain one holds every character of the markup.
  EXPECT_EQ(text->property("length").toInt(), markup.size());
  EXPECT_TRUE(text->property("readOnly").toBool());
}

// REQ-F-020.
TEST_F(RuntimeBuildsReview, ADiffReviewShowsTheChangedFileFirst) {
  loadBuilds(QStringLiteral("installed"),
             holonight_packages_domain::AurStatus{
                 .link_templates = {},
                 .entries =
                     {
                         holonight_packages_domain::AurEntry{
                             .name = "foo",
                             .classification = holonight_packages_domain::AurClassification::AurUpdate,
                             .installed_version = "1.0-1",
                             .aur_version = "1.1-1",
                             .package_base = {},
                             .maintainer = {},
                             .out_of_date = {},
                             .last_lookup_at = 0,
                             .last_error = {},
                         },
                     },
             });
  toReview(QStringLiteral("foo"), QStringLiteral("update"),
           {file("foo.install"), file("PKGBUILD", "text", "modified"), file(".SRCINFO"), file("z.patch")},
           ReviewKind::Diff, "-pkgver=1.0\n+pkgver=1.1\n");

  EXPECT_EQ(rowPath(0), QStringLiteral("PKGBUILD"));
  EXPECT_EQ(rowPath(1), QStringLiteral("foo.install"));
  EXPECT_TRUE(visualObject(*row(0), QStringLiteral("reviewFileChange"))->isVisible());
  EXPECT_FALSE(visualObject(*row(1), QStringLiteral("reviewFileChange"))->isVisible());
  EXPECT_EQ(pipeline_.callsStartingWith("GetReviewText " + std::string(kBuild) + " 1 diff"), 1U);
  EXPECT_EQ(textOf("reviewTextMode"), QStringLiteral("Changes since the approved commit"));
  EXPECT_EQ(textOf("reviewText"), QStringLiteral("-pkgver=1.0\n+pkgver=1.1\n"));

  pipeline_.review_text_replies.emplace_back(
      BuildReviewTextReply{.result = {}, .text = "pkgname=foo\npkgver=1.1\n", .truncated = false, .total = 0});
  ASSERT_TRUE(press("reviewFullTextButton"));
  EXPECT_EQ(pipeline_.callsStartingWith("GetReviewText " + std::string(kBuild) + " 1 file"), 1U);
  EXPECT_EQ(textOf("reviewTextMode"), QStringLiteral("Full text"));
  EXPECT_EQ(textOf("reviewText"), QStringLiteral("pkgname=foo\npkgver=1.1\n"));
}

}  // namespace
