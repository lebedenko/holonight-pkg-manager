// external-sources-aur REQ-F-009, REQ-F-029 (DESIGN 5.6, 6.4, D-10): `[aur] enabled` is re-read on every watcher event,
// and one edit produces one sourcesChanged.
#include "SourceRegistry.h"
#include "SourceSettings.h"
#include "fake_clock.h"
#include "holonight_packages_application/request_limiter.h"
#include "holonight_packages_backends/aur_source.h"

#include <QTemporaryDir>
#include <QTest>

#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>
#include <memory>
#include <string>

namespace {

constexpr int kWaitMs = 5000;

class SourceSettingsTest : public ::testing::Test {
 protected:
  void SetUp() override { ASSERT_TRUE(dir_.isValid()); }

  [[nodiscard]] std::filesystem::path config() const {
    return std::filesystem::path(dir_.path().toStdString()) / "packages.toml";
  }
  void write(const std::string& contents) const { std::ofstream(config(), std::ios::trunc) << contents; }

  QTemporaryDir dir_;
};

TEST_F(SourceSettingsTest, TogglingEnabledEmitsExactlyOneSourcesChanged) {
  write("[aur]\nenabled = true\n");
  SourceSettings settings(config(), std::chrono::milliseconds{20});
  // The real AurSource over an engine that is never asked for a request; only its descriptor is read.
  holonight_packages_aur::AurEngine engine(holonight_packages_aur::AurEngineOptions{
      .client =
          {
              .base = {},
              .limiter = std::make_shared<holonight_packages_application::RequestLimiter>(
                  std::make_shared<holonight_packages_testing::FakeClock>()),
          },
      .lookup = {},
  });
  SourceRegistry registry;
  registry.add(std::make_shared<holonight_packages_aur::AurSource>(&engine, settings.aurEnabledSnapshot(), &engine));
  QObject::connect(&settings, &SourceSettings::changed, &registry, &SourceRegistry::refresh);
  int emitted = 0;
  std::vector<holonight_packages_domain::SourceDescriptor> last;
  QObject::connect(&registry, &SourceRegistry::sourcesChanged, &registry,
                   [&](const std::vector<holonight_packages_domain::SourceDescriptor>& list) {
                     ++emitted;
                     last = list;
                   });
  settings.start();
  ASSERT_TRUE(settings.aurEnabled());

  write("[aur]\nenabled = false\n");
  ASSERT_TRUE(QTest::qWaitFor([&] { return emitted == 1; }, kWaitMs));
  QTest::qWait(300);
  EXPECT_EQ(emitted, 1);
  ASSERT_EQ(last.size(), 2U);
  EXPECT_FALSE(last[1].available);
  EXPECT_EQ(last[1].unavailable_reason, "AUR is disabled");

  write("[aur]\nenabled = false\n# an edit that keeps the value\n");
  QTest::qWait(300);
  EXPECT_EQ(emitted, 1);

  write("[aur]\nenabled = true\n");
  ASSERT_TRUE(QTest::qWaitFor([&] { return emitted == 2; }, kWaitMs));
  EXPECT_TRUE(last[1].available);
}

TEST_F(SourceSettingsTest, TheProbeReadsTheFileOnEveryCall) {
  write("[aur]\nenabled = true\n");
  SourceSettings settings(config(), std::chrono::milliseconds{20});
  const auto probe = settings.aurEnabledProbe();
  EXPECT_TRUE(probe());
  write("[aur]\nenabled = false\n");
  EXPECT_FALSE(probe());  // without waiting for the watcher (D-10)
}

}  // namespace
