#pragma once

// external-sources-aur (DESIGN 11.1): helpers shared by the AUR client tests. No test reaches the internet (REQ-C-007).
#include "fake_clock.h"
#include "holonight_packages_backends/aur_client.h"

#include <QByteArray>
#include <QDir>
#include <QTest>
#include <QUrl>

#include <gtest/gtest.h>
#include <memory>
#include <optional>
#include <string>
#include <utility>

namespace holonight_aur_testing {

inline QUrl fixtureDirectoryUrl() {
  return QUrl::fromLocalFile(QDir(QStringLiteral(HOLONIGHT_TEST_FIXTURES_DIR "/aur/file-base")).absolutePath() + u'/');
}

inline QByteArray multiinfoBody(const QByteArray& records = R"({"Name":"tool","Version":"1.1-1"})") {
  return R"({"version":5,"type":"multiinfo","resultcount":1,"results":[)" + records + "]}";
}

inline QByteArray searchBody() {
  return R"({"version":5,"type":"search","resultcount":1,"results":[{"Name":"tool","Version":"1.1-1"}]})";
}

// A valid multiinfo body padded with whitespace to exactly `bytes` bytes.
inline QByteArray paddedBody(qsizetype bytes, const char* type = "multiinfo") {
  QByteArray body = R"({"version":5,"type":")" + QByteArray(type) + R"(","resultcount":0,"results":[])";
  body += QByteArray(bytes - body.size() - 1, ' ');
  return body + "}";
}

// Runs `call(done)` and spins the event loop until `done` ran, or 10 s passed.
template <typename Call>
std::optional<holonight_packages_aur::AurResult> await(Call call) {
  std::optional<holonight_packages_aur::AurResult> result;
  call([&result](holonight_packages_aur::AurResult outcome) { result = std::move(outcome); });
  EXPECT_FALSE(result.has_value()) << "done ran inside the call";
  EXPECT_TRUE(QTest::qWaitFor([&result] { return result.has_value(); }, 10'000)) << "done never ran";
  return result;
}

struct ClientRig {
  explicit ClientRig(holonight_packages_aur::AurBase base, std::chrono::milliseconds timeout = std::chrono::seconds{5})
      : clock(std::make_shared<holonight_packages_testing::FakeClock>()),
        limiter(std::make_shared<holonight_packages_application::RequestLimiter>(clock)),
        client(holonight_packages_aur::AurClientOptions{
            .base = std::move(base),
            .info_timeout = timeout,
            .search_timeout = timeout,
            .limiter = limiter,
        }) {}

  std::shared_ptr<holonight_packages_testing::FakeClock> clock;
  std::shared_ptr<holonight_packages_application::RequestLimiter> limiter;
  holonight_packages_aur::AurClient client;
};

}  // namespace holonight_aur_testing
