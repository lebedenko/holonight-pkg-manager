#include "fixture_root.h"
#include "gpg_keyring.h"
#include "holonight_packages_transaction/alpm_transaction_engine.h"
#include "package_spec.h"
#include "repo_builder.h"

#include <filesystem>
#include <fstream>
#include <gmock/gmock.h>
#include <gtest/gtest.h>
#include <sstream>
#include <string>
#include <vector>

namespace holonight_packages_transaction {
namespace {

namespace fs = std::filesystem;
using holonight_packages_domain::ChangeKind;
using holonight_packages_domain::ExecutionOutcome;
using holonight_packages_domain::InstallReason;
using holonight_packages_domain::LocalInstall;
using holonight_packages_domain::LocalPackage;
using holonight_packages_domain::PlanAction;
using holonight_packages_domain::PlanRequest;
using holonight_packages_domain::ResolvedPlan;
using holonight_packages_domain::TransactionErrorCode;
using holonight_transaction_testing::ConfSpec;
using holonight_transaction_testing::FixtureRoot;
using holonight_transaction_testing::GpgKeyring;
using holonight_transaction_testing::PackageSpec;
using holonight_transaction_testing::RepoBuilder;
using holonight_transaction_testing::RepoConf;
using holonight_transaction_testing::writePackageFile;
using ::testing::ElementsAre;

PackageSpec spec(std::string name, std::string version, std::vector<std::string> depends = {}) {
  PackageSpec result;
  result.files = {{"usr/share/" + name + "/file", name + " " + version}};
  result.name = std::move(name);
  result.version = std::move(version);
  result.depends = std::move(depends);
  return result;
}

// aur-build-workflow T-006, REQ-F-047, REQ-F-052, REQ-F-056, REQ-C-008: local package plans and the dependency reason
// on a fixture root. The world requires signatures for repository packages and for local files, as a hardened system
// would; the local plan still installs an unsigned built file, and repository installs keep their checks.
class LocalInstallTest : public ::testing::Test {
 public:
  LocalInstallTest() : keyring_(world_.base() / "signing"), core_(world_, "core") {
    keyring_.trustIn(world_.gpgDir());
    core_.setSigner(keyring_.signer());
    fs::create_directories(staging());
  }

  void finish(const std::string& coreLevel = "Required DatabaseOptional") const {
    core_.publish();
    world_.writeConf(ConfSpec{
        .globalSigLevel = "Required DatabaseOptional",
        .extraOptions = {"LocalFileSigLevel = Required"},
        .repos = {RepoConf{.name = "core", .servers = {core_.serverUrl()}, .sigLevel = coreLevel}},
    });
  }

  [[nodiscard]] fs::path staging() const { return world_.base() / "staging"; }

  [[nodiscard]] LocalPackage stage(const PackageSpec& package) const {
    const auto built = writePackageFile(package, staging());
    return LocalPackage{
        .name = package.name,
        .base = package.name,
        .version = package.version,
        .arch = package.architecture,
        .sha256 = built.sha256,
        .staged = built.path,
    };
  }

  static PlanRequest localRequest(std::vector<LocalPackage> packages) {
    PlanRequest request{.action = PlanAction::InstallLocal, .names = {}};
    for (const auto& package : packages) {
      request.names.push_back(package.name);
    }
    request.local = LocalInstall{.build = std::string(32, 'a'), .packages = std::move(packages)};
    return request;
  }

  AlpmTransactionEngine engine() {
    return {world_.config(), [this](LogLevel, const std::string& line) { journal_.push_back(line); }};
  }

  // %REASON% in the local database: absent or 0 is explicit, 1 is dependency.
  [[nodiscard]] std::string reasonOf(const std::string& name, const std::string& version) const {
    std::ifstream desc(world_.localDbPath() / (name + "-" + version) / "desc");
    std::stringstream text;
    text << desc.rdbuf();
    const std::string body = text.str();
    const auto field = body.find("%REASON%\n");
    return field == std::string::npos ? "0" : body.substr(field + 9, 1);
  }

  FixtureRoot world_;
  GpgKeyring keyring_;
  RepoBuilder core_;
  std::vector<std::string> journal_;
};

TEST_F(LocalInstallTest, TheDependencyOptionRecordsReasonDependency) {
  core_.add(spec("cmake", "3.0-1", {"libcmake"})).add(spec("libcmake", "3.0-1")).add(spec("ninja", "1.0-1"));
  finish();
  PlanRequest request{.action = PlanAction::Install, .names = {"cmake", "ninja"}};
  request.reason = InstallReason::Dependency;
  const auto plan = engine().resolve(request);
  ASSERT_TRUE(plan.has_value());
  const auto result = engine().execute(request, *plan, {});
  ASSERT_EQ(result.outcome, ExecutionOutcome::Succeeded);
  EXPECT_EQ(reasonOf("cmake", "3.0-1"), "1");
  EXPECT_EQ(reasonOf("ninja", "1.0-1"), "1");
  EXPECT_EQ(reasonOf("libcmake", "3.0-1"), "1");

  // Without the option the target stays explicit.
  PlanRequest plain{.action = PlanAction::Install, .names = {}};
  core_.add(spec("make", "4.0-1"));
  core_.publish();
  plain.names = {"make"};
  const auto plainPlan = engine().resolve(plain);
  ASSERT_TRUE(plainPlan.has_value());
  ASSERT_EQ(engine().execute(plain, *plainPlan, {}).outcome, ExecutionOutcome::Succeeded);
  EXPECT_EQ(reasonOf("make", "4.0-1"), "0");
}

TEST_F(LocalInstallTest, AnUnsignedLocalPackageInstalls) {
  finish();
  const LocalPackage tool = stage(spec("tool", "1.0-1"));
  ASSERT_FALSE(fs::exists(tool.staged.string() + ".sig"));
  const PlanRequest request = localRequest({tool});
  const auto plan = engine().resolve(request);
  ASSERT_TRUE(plan.has_value()) << static_cast<int>(plan.error().code);
  ASSERT_EQ(plan->changes.size(), 1U);
  EXPECT_EQ(plan->action, PlanAction::InstallLocal);
  EXPECT_EQ(plan->changes.front().kind, ChangeKind::Target);
  EXPECT_EQ(plan->changes.front().new_version, "1.0-1");
  EXPECT_EQ(plan->changes.front().repository, "local");
  EXPECT_FALSE(world_.isInstalled("tool"));  // the preview changes nothing
  const auto result = engine().execute(request, *plan, {});
  ASSERT_EQ(result.outcome, ExecutionOutcome::Succeeded);
  EXPECT_EQ(world_.installedVersions().at("tool"), "1.0-1");
  EXPECT_EQ(world_.readFile("usr/share/tool/file"), "tool 1.0-1");
  EXPECT_EQ(reasonOf("tool", "1.0-1"), "0");
}

TEST_F(LocalInstallTest, AnUnsignedRepositoryPackageIsStillInsecureSigLevel) {
  core_.add(spec("app", "1.0-1"));
  finish("Never");
  const auto refused = engine().resolve(PlanRequest{.action = PlanAction::Install, .names = {"app"}});
  ASSERT_FALSE(refused.has_value());
  EXPECT_EQ(refused.error().code, TransactionErrorCode::InsecureSigLevel);
  // The same world accepts the local plan, which opens no sync database.
  const auto local = engine().resolve(localRequest({stage(spec("tool", "1.0-1"))}));
  EXPECT_TRUE(local.has_value());
}

TEST_F(LocalInstallTest, UpdateOverAnInstalledVersionReplacesIt) {
  finish();
  world_.installPackage(spec("tool", "1.0-1"));
  const PlanRequest request = localRequest({stage(spec("tool", "1.1-1"))});
  const auto plan = engine().resolve(request);
  ASSERT_TRUE(plan.has_value()) << static_cast<int>(plan.error().code);
  ASSERT_EQ(plan->changes.size(), 1U);
  EXPECT_EQ(plan->changes.front().old_version, "1.0-1");
  EXPECT_EQ(plan->changes.front().new_version, "1.1-1");
  ASSERT_EQ(engine().execute(request, *plan, {}).outcome, ExecutionOutcome::Succeeded);
  EXPECT_EQ(world_.installedVersions().at("tool"), "1.1-1");
  EXPECT_EQ(world_.readFile("usr/share/tool/file"), "tool 1.1-1");
}

TEST_F(LocalInstallTest, SplitPackagesInstallTogetherAndAMissingDependencyIsNamed) {
  finish();
  world_.installPackage(spec("libfoo", "1.0-1"));
  const auto plan = engine().resolve(
      localRequest({stage(spec("foo", "2.0-1", {"libfoo", "foo-data"})), stage(spec("foo-data", "2.0-1"))}));
  ASSERT_TRUE(plan.has_value()) << static_cast<int>(plan.error().code);
  EXPECT_EQ(plan->changes.size(), 2U);

  const auto missing = engine().resolve(localRequest({stage(spec("bar", "1.0-1", {"libbar"}))}));
  ASSERT_FALSE(missing.has_value());
  EXPECT_EQ(missing.error().code, TransactionErrorCode::PackageNotFound);
  EXPECT_THAT(missing.error().names, ElementsAre("libbar"));
}

TEST_F(LocalInstallTest, AStagedFileChangedAfterThePreviewIsDigestMismatchAndInstallsNothing) {
  finish();
  const LocalPackage tool = stage(spec("tool", "1.0-1"));
  const PlanRequest request = localRequest({tool});
  const auto plan = engine().resolve(request);
  ASSERT_TRUE(plan.has_value());
  std::ofstream(tool.staged, std::ios::binary | std::ios::app) << "tampered";
  const auto result = engine().execute(request, *plan, {});
  EXPECT_EQ(result.outcome, ExecutionOutcome::Failed);
  EXPECT_EQ(result.failure.code, TransactionErrorCode::DigestMismatch);
  EXPECT_FALSE(world_.isInstalled("tool"));
}

TEST_F(LocalInstallTest, AProtectedNameIsRefused) {
  core_.publish();
  world_.writeConf(ConfSpec{
      .globalSigLevel = "Required DatabaseOptional",
      .extraOptions = {"HoldPkg = tool"},
      .repos = {RepoConf{.name = "core", .servers = {core_.serverUrl()}, .sigLevel = std::nullopt}},
  });
  world_.installPackage(spec("tool", "1.0-1"));
  const auto refused = engine().resolve(localRequest({stage(spec("tool", "1.1-1"))}));
  ASSERT_FALSE(refused.has_value());
  EXPECT_EQ(refused.error().code, TransactionErrorCode::ProtectedPackage);
}

}  // namespace
}  // namespace holonight_packages_transaction
