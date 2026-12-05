// external-sources-aur REQ-F-048, REQ-F-049, REQ-F-050, REQ-NF-005 (DESIGN 5.4, OQ-A1, D-18): the strict RPC parser.
#include "holonight_packages_backends/aur_rpc_parser.h"

#include <QByteArray>
#include <QFile>
#include <QString>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <gtest/gtest.h>
#include <string>
#include <utility>
#include <vector>

namespace holonight_packages_aur {
namespace {

using Kind = AurParseError::Kind;

QByteArray fixture(const char* name) {
  QFile file(QStringLiteral(HOLONIGHT_TEST_FIXTURES_DIR "/aur/") + QString::fromLatin1(name));
  EXPECT_TRUE(file.open(QIODevice::ReadOnly)) << name;
  return file.readAll();
}

TEST(AurParserTest, ParsesEveryTypedFieldOfAMultiinfoRecord) {
  const auto parsed = parseAurResponse(fixture("multiinfo-small.json"), AurResponseType::MultiInfo);

  ASSERT_TRUE(parsed.has_value()) << parsed.error().text;
  ASSERT_EQ(parsed->packages.size(), 2U);
  EXPECT_EQ(parsed->dropped, 0U);
  const AurPackage& tool = parsed->packages[0];
  EXPECT_EQ(tool, (AurPackage{
                      .name = "tool",
                      .version = "1.1-1",
                      .package_base = "tool",
                      .description = "A tool",
                      .upstream_url = "https://tool.example",
                      .maintainer = "alice",
                      .num_votes = 42,
                      .popularity = 1.25,
                      .out_of_date = std::nullopt,
                      .first_submitted = 1600000000,
                      .last_modified = 1764000000,
                      .licenses = {"MIT"},
                      .depends = {"glibc"},
                      .make_depends = {"cmake"},
                      .opt_depends = {"bash: completion"},
                  }));
}

TEST(AurParserTest, NullIsNotSet) {
  const auto parsed = parseAurResponse(fixture("multiinfo-small.json"), AurResponseType::MultiInfo);

  ASSERT_TRUE(parsed.has_value());
  const AurPackage& split = parsed->packages[1];
  EXPECT_EQ(split.name, "split-a");
  EXPECT_EQ(split.package_base, "split");
  EXPECT_FALSE(split.description.has_value());
  EXPECT_FALSE(split.upstream_url.has_value());
  EXPECT_FALSE(split.maintainer.has_value());  // orphan
  EXPECT_EQ(split.out_of_date, 1764300000);
  EXPECT_TRUE(split.depends.empty());

  const auto record = toAurRecord(split);
  EXPECT_EQ(record.name, "split-a");
  EXPECT_EQ(record.package_base, "split");
  EXPECT_EQ(record.version, "3.0-1");
  EXPECT_FALSE(record.maintainer.has_value());
  EXPECT_EQ(record.out_of_date, 1764300000);
}

TEST(AurParserTest, ParsesASearchResponse) {
  const auto parsed = parseAurResponse(fixture("search-small.json"), AurResponseType::Search);

  ASSERT_TRUE(parsed.has_value()) << parsed.error().text;
  ASSERT_EQ(parsed->packages.size(), 2U);
  EXPECT_EQ(parsed->packages[1].name, "tool-git");
}

// REQ-F-048: the stored status is the lookup's concern; here every shape is rejected and names its field.
TEST(AurParserTest, RejectsEveryMalformedShapeAndKeepsTheStatus) {
  struct Case {
    const char* label;
    QByteArray body;
    const char* field;
  };
  const std::array cases = {
      Case{
          .label = "top-level array",
          .body = fixture("array-top-level.json"),
          .field = "not a JSON object",
      },
      Case{
          .label = "unknown type",
          .body = fixture("type-unknown.json"),
          .field = "type",
      },
      Case{
          .label = "resultcount string",
          .body = fixture("resultcount-string.json"),
          .field = "resultcount",
      },
      Case{
          .label = "Version number",
          .body = fixture("version-number.json"),
          .field = "Version",
      },
      Case{
          .label = "not JSON",
          .body = "<html>busy</html>",
          .field = "not a JSON object",
      },
      Case{
          .label = "empty body",
          .body = "",
          .field = "not a JSON object",
      },
      Case{
          .label = "rpc version 4",
          .body = R"({"version":4,"type":"multiinfo","resultcount":0,"results":[]})",
          .field = "version",
      },
      Case{
          .label = "results object",
          .body = R"({"version":5,"type":"multiinfo","resultcount":0,"results":{}})",
          .field = "results",
      },
      Case{
          .label = "record not an object",
          .body = R"({"version":5,"type":"multiinfo","resultcount":1,"results":["tool"]})",
          .field = "results",
      },
      Case{
          .label = "NumVotes string",
          .body =
              R"({"version":5,"type":"multiinfo","resultcount":1,"results":[{"Name":"a","Version":"1","NumVotes":"3"}]})",
          .field = "NumVotes",
      },
      Case{
          .label = "OutOfDate fractional",
          .body =
              R"({"version":5,"type":"multiinfo","resultcount":1,"results":[{"Name":"a","Version":"1","OutOfDate":1.5}]})",
          .field = "OutOfDate",
      },
      Case{
          .label = "Depends element number",
          .body =
              R"({"version":5,"type":"multiinfo","resultcount":1,"results":[{"Name":"a","Version":"1","Depends":[1]}]})",
          .field = "Depends",
      },
      Case{
          .label = "Maintainer number",
          .body =
              R"({"version":5,"type":"multiinfo","resultcount":1,"results":[{"Name":"a","Version":"1","Maintainer":7}]})",
          .field = "Maintainer",
      },
      Case{
          .label = "error not a string",
          .body = R"({"version":5,"type":"error","resultcount":0,"results":[],"error":1})",
          .field = "error",
      },
  };
  for (const Case& test : cases) {
    const auto parsed = parseAurResponse(test.body, AurResponseType::MultiInfo);
    ASSERT_FALSE(parsed.has_value()) << test.label;
    EXPECT_EQ(parsed.error().kind, Kind::Rejected) << test.label;
    EXPECT_EQ(parsed.error().text, std::string("malformed response: ") + test.field) << test.label;
  }
}

TEST(AurParserTest, AResponseOfTheOtherTypeIsRejected) {
  const auto parsed = parseAurResponse(fixture("search-small.json"), AurResponseType::MultiInfo);
  ASSERT_FALSE(parsed.has_value());
  EXPECT_EQ(parsed.error().text, "malformed response: type");
}

TEST(AurParserTest, ErrorResponseSurfacesTheAurMessage) {
  const auto parsed = parseAurResponse(fixture("error-incorrect-api.json"), AurResponseType::Search);

  ASSERT_FALSE(parsed.has_value());
  EXPECT_EQ(parsed.error().kind, Kind::AurError);
  EXPECT_NE(parsed.error().text.find("Incorrect API version"), std::string::npos);
}

TEST(AurParserTest, ALongAurErrorIsCutTo160Bytes) {
  const QByteArray body =
      R"({"version":5,"type":"error","resultcount":0,"results":[],"error":")" + QByteArray(400, 'x') + R"("})";
  const auto parsed = parseAurResponse(body, AurResponseType::Search);
  ASSERT_FALSE(parsed.has_value());
  EXPECT_EQ(parsed.error().text.size(), 160U);
}

TEST(AurParserTest, DropsRecordsWithoutVersionAndCountsThem) {
  const auto parsed = parseAurResponse(fixture("missing-version.json"), AurResponseType::MultiInfo);

  ASSERT_TRUE(parsed.has_value()) << parsed.error().text;
  ASSERT_EQ(parsed->packages.size(), 2U);
  EXPECT_EQ(parsed->packages[0].name, "a");
  EXPECT_EQ(parsed->packages[1].name, "c");
  EXPECT_EQ(parsed->dropped, 1U);
}

TEST(AurParserTest, NullOrEmptyNameDropsTheRecord) {
  const QByteArray body = R"({"version":5,"type":"multiinfo","resultcount":2,"results":[)"
                          R"({"Name":null,"Version":"1"},{"Name":"","Version":"1"}]})";
  const auto parsed = parseAurResponse(body, AurResponseType::MultiInfo);
  ASSERT_TRUE(parsed.has_value());
  EXPECT_TRUE(parsed->packages.empty());
  EXPECT_EQ(parsed->dropped, 2U);
}

TEST(AurParserTest, UnknownKeysAreIgnored) {
  const QByteArray body = R"({"version":5,"type":"multiinfo","resultcount":1,"future":[1],"results":[)"
                          R"({"Name":"a","Version":"1","CoMaintainers":["bob"],"Groups":null,"Submitter":3}]})";
  const auto parsed = parseAurResponse(body, AurResponseType::MultiInfo);
  ASSERT_TRUE(parsed.has_value()) << parsed.error().text;
  EXPECT_EQ(parsed->packages.size(), 1U);
}

// A realistic multiinfo body of at most `bytes` bytes (DESIGN 11.1: lookup-4mib.json is generated at test time).
QByteArray lookupBody(std::size_t bytes) {
  QByteArray body = R"({"version":5,"type":"multiinfo","resultcount":0,"results":[)";
  const QByteArray tail = "]}";
  for (int index = 0;; ++index) {
    const QByteArray name = "package-" + QByteArray::number(index);
    const QByteArray record =
        QByteArray(index == 0 ? "" : ",") + R"({"ID":)" + QByteArray::number(index) + R"(,"Name":")" + name +
        R"(","PackageBaseID":)" + QByteArray::number(index) + R"(,"PackageBase":")" + name +
        R"(","Version":"1.2.3-1","Description":"A package description that is about as long as a typical one.",)"
        R"("URL":"https://upstream.example/)" +
        name +
        R"(","NumVotes":17,"Popularity":0.123456,"OutOfDate":null,"Maintainer":"someone","Submitter":"someone",)"
        R"("FirstSubmitted":1500000000,"LastModified":1764000000,"URLPath":"/cgit/aur.git/snapshot/)" +
        name +
        R"(.tar.gz","Depends":["glibc","gcc-libs","zlib"],"MakeDepends":["cmake","ninja"],)"
        R"("OptDepends":["bash-completion: completion"],"License":["MIT"],"Keywords":["tool","cli"]})";
    if (std::cmp_greater(body.size() + record.size() + tail.size(), bytes)) {
      break;
    }
    body += record;
  }
  return body + tail;
}

TEST(AurParserPerfTest, Parse4MiBMedianUnder200ms) {
  constexpr std::size_t kFourMiB = 4'194'304;
  const QByteArray body = lookupBody(kFourMiB);
  ASSERT_GT(body.size(), static_cast<qsizetype>(kFourMiB - 1'024));
  ASSERT_LE(body.size(), static_cast<qsizetype>(kFourMiB));

  std::vector<std::chrono::nanoseconds> times;
  std::size_t packages = 0;
  for (int run = 0; run < 5; ++run) {
    const auto start = std::chrono::steady_clock::now();
    const auto parsed = parseAurResponse(body, AurResponseType::MultiInfo);
    times.push_back(std::chrono::steady_clock::now() - start);
    ASSERT_TRUE(parsed.has_value()) << parsed.error().text;
    packages = parsed->packages.size();
  }
  std::ranges::sort(times);
  const auto median = std::chrono::duration_cast<std::chrono::milliseconds>(times[2]);
  RecordProperty("median_ms", static_cast<int>(median.count()));
  RecordProperty("packages", static_cast<int>(packages));
  EXPECT_LE(median.count(), 200) << "median " << median.count() << " ms for " << packages << " records";
}

}  // namespace
}  // namespace holonight_packages_aur
