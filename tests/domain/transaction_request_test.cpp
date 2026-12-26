#include "holonight_packages_domain/transaction_request.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace holonight_packages_domain {
namespace {

using ::testing::ElementsAre;
using ::testing::IsEmpty;

TEST(PackageNameTest, AcceptsTheArchGrammar) {
  for (const char* name : {"lib32-foo", "g++", "python3.12", "a@b", "gtk3", "x_y", "a", "0ad"}) {
    EXPECT_TRUE(isValidPackageName(name)) << name;
  }
}

TEST(PackageNameTest, RejectsWhatTheGrammarForbids) {
  for (const char* name : {"-foo", ".foo", "Foo", "foo bar", "foo!", "", "fo\\o", "föö"}) {
    EXPECT_FALSE(isValidPackageName(name)) << name;
  }
  EXPECT_FALSE(isValidPackageName(std::string(256, 'a')));
  EXPECT_TRUE(isValidPackageName(std::string(255, 'a')));
}

TEST(PackageNameTest, NamesCannotBeReadAsFilesOrUrls) {
  for (const char* name : {
           "/tmp/x.pkg.tar.zst",
           "https://example.org/a",
           "file:///x",
           "../foo",
           "foo/bar",
           "foo.pkg.tar.zst",
           "foo.pkg.tar",
       }) {
    EXPECT_FALSE(isValidPackageName(name)) << name;
  }
}

TEST(OffendingValueTest, IsTruncatedAndStripsControlCharacters) {
  EXPECT_EQ(sanitizeOffendingValue("a\nb\tc\x01"), "a?b?c?");
  EXPECT_EQ(sanitizeOffendingValue(std::string(1000, 'x')).size(), 256U);
  EXPECT_EQ(sanitizeOffendingValue("plain"), "plain");
}

TEST(ValidateRequestTest, BuildsARequestFromValidInput) {
  const auto request = validateRequest("install", {"app", "lib"}, {});
  ASSERT_TRUE(request.has_value());
  EXPECT_EQ(request->action, PlanAction::Install);
  EXPECT_THAT(request->names, ElementsAre("app", "lib"));
  const auto removal = validateRequest("remove", {"app"}, {});
  ASSERT_TRUE(removal.has_value());
  EXPECT_EQ(removal->action, PlanAction::Remove);
}

TEST(ValidateRequestTest, UnknownActionsAreInvalid) {
  const auto upgrade = validateRequest("upgrade", {"app"}, {});
  ASSERT_FALSE(upgrade.has_value());
  EXPECT_EQ(upgrade.error().code, TransactionErrorCode::InvalidArgument);
  EXPECT_THAT(upgrade.error().names, ElementsAre("upgrade"));
  EXPECT_FALSE(validateRequest("", {"app"}, {}).has_value());
  EXPECT_FALSE(validateRequest("Install", {"app"}, {}).has_value());
}

TEST(ValidateRequestTest, AnyOtherOptionKeyIsInvalid) {
  for (const char* key : {"noconfirm", "SigLevel", "force"}) {
    const auto request = validateRequest("install", {"app"}, {PlanOption{.key = key, .value = "dependency"}});
    ASSERT_FALSE(request.has_value()) << key;
    EXPECT_EQ(request.error().code, TransactionErrorCode::InvalidArgument);
    EXPECT_THAT(request.error().names, ElementsAre(key));
  }
}

// ---- aur-build-workflow REQ-F-047, REQ-C-002: the install_reason option ----

TEST(ValidateRequestTest, ValidateRequestAcceptsReasonDependencyOnlyForInstall) {
  const PlanOption reason{.key = "install_reason", .value = "dependency"};
  const auto install = validateRequest("install", {"cmake", "ninja"}, {reason});
  ASSERT_TRUE(install.has_value());
  EXPECT_EQ(install->reason, InstallReason::Dependency);
  EXPECT_THAT(install->names, ElementsAre("cmake", "ninja"));

  const auto removal = validateRequest("remove", {"cmake"}, {reason});
  ASSERT_FALSE(removal.has_value());
  EXPECT_EQ(removal.error().code, TransactionErrorCode::InvalidArgument);
  EXPECT_THAT(removal.error().names, ElementsAre("install_reason"));

  const auto plain = validateRequest("install", {"cmake"}, {});
  ASSERT_TRUE(plain.has_value());
  EXPECT_EQ(plain->reason, InstallReason::Explicit);
}

TEST(ValidateRequestTest, AnyOtherReasonValueOrANonStringValueIsInvalid) {
  for (const std::optional<std::string>& value : {
           std::optional<std::string>("explicit"),
           std::optional<std::string>("Dependency"),
           std::optional<std::string>(""),
           std::optional<std::string>(),
       }) {
    const auto request = validateRequest("install", {"app"}, {PlanOption{.key = "install_reason", .value = value}});
    ASSERT_FALSE(request.has_value());
    EXPECT_THAT(request.error().names, ElementsAre("install_reason"));
  }
}

TEST(ValidateRequestTest, UnknownOptionKeyIsRefusedEvenBesideTheReason) {
  const auto request = validateRequest(
      "install", {"app"},
      {PlanOption{.key = "install_reason", .value = "dependency"}, PlanOption{.key = "overwrite\n", .value = "x"}});
  ASSERT_FALSE(request.has_value());
  EXPECT_EQ(request.error().code, TransactionErrorCode::InvalidArgument);
  EXPECT_THAT(request.error().names, ElementsAre("overwrite?"));
}

// ---- install-provider-choice REQ-F-001, REQ-F-006 (a) to (d): the providers option ----

PlanOption providers(std::map<std::string, std::string> entries) {
  return PlanOption{.key = "providers", .value = std::nullopt, .map = std::move(entries)};
}

TEST(ValidateRequestTest, ProvidersWithInstallReasonIsAccepted) {
  const std::vector<PlanOption> options{
      PlanOption{.key = "install_reason", .value = "dependency", .map = std::nullopt},
      providers({{"qt6-multimedia-backend", "qt6-multimedia-gstreamer"}}),
  };
  const auto request = validateRequest("install", {"okular"}, options);
  ASSERT_TRUE(request.has_value());
  EXPECT_EQ(request->reason, InstallReason::Dependency);
  EXPECT_EQ(request->providers,
            (std::map<std::string, std::string>{{"qt6-multimedia-backend", "qt6-multimedia-gstreamer"}}));
}

TEST(ValidateRequestTest, ProvidersIsRefusedForRemove) {
  const auto request = validateRequest("remove", {"okular"}, {providers({{"backend", "one"}})});
  ASSERT_FALSE(request.has_value());
  EXPECT_EQ(request.error().code, TransactionErrorCode::InvalidArgument);
  EXPECT_THAT(request.error().names, ElementsAre("providers"));
}

TEST(ValidateRequestTest, ProvidersMustBeAMap) {
  for (const std::optional<std::string>& value : {
           std::optional<std::string>("backend=one"),
           std::optional<std::string>(),
       }) {
    const auto request =
        validateRequest("install", {"okular"}, {PlanOption{.key = "providers", .value = value, .map = std::nullopt}});
    ASSERT_FALSE(request.has_value());
    EXPECT_THAT(request.error().names, ElementsAre("providers"));
  }
}

TEST(ValidateRequestTest, ProvidersOver32EntriesIsRefused) {
  std::map<std::string, std::string> entries;
  for (int index = 0; index < 32; ++index) {
    entries.emplace("dep" + std::to_string(index), "pkg" + std::to_string(index));
  }
  const auto accepted = validateRequest("install", {"app"}, {providers(entries)});
  ASSERT_TRUE(accepted.has_value());
  EXPECT_EQ(accepted->providers.size(), 32U);

  entries.emplace("dep32", "pkg32");
  const auto refused = validateRequest("install", {"app"}, {providers(entries)});
  ASSERT_FALSE(refused.has_value());
  EXPECT_EQ(refused.error().code, TransactionErrorCode::InvalidArgument);
  EXPECT_THAT(refused.error().names, ElementsAre("providers"));
}

TEST(ValidateRequestTest, ProvidersEmptyOrInvalidNameIsRefused) {
  const auto emptyKey = validateRequest("install", {"app"}, {providers({{"", "one"}})});
  ASSERT_FALSE(emptyKey.has_value());
  EXPECT_THAT(emptyKey.error().names, ElementsAre(""));

  const auto emptyValue = validateRequest("install", {"app"}, {providers({{"backend", ""}})});
  ASSERT_FALSE(emptyValue.has_value());
  EXPECT_THAT(emptyValue.error().names, ElementsAre(""));

  const auto badValue = validateRequest("install", {"app"}, {providers({{"backend", "../evil"}})});
  ASSERT_FALSE(badValue.has_value());
  EXPECT_THAT(badValue.error().names, ElementsAre("../evil"));

  const auto badKey = validateRequest("install", {"app"}, {providers({{"Backend\n", "one"}})});
  ASSERT_FALSE(badKey.has_value());
  EXPECT_THAT(badKey.error().names, ElementsAre("Backend?"));
}

TEST(ValidateRequestTest, ARepeatedProvidersOptionIsRefused) {
  const auto request =
      validateRequest("install", {"app"}, {providers({{"backend", "one"}}), providers({{"backend", "two"}})});
  ASSERT_FALSE(request.has_value());
  EXPECT_THAT(request.error().names, ElementsAre("providers"));
}

TEST(ValidateRequestTest, NoProvidersOptionLeavesTheMapEmpty) {
  const auto request = validateRequest("install", {"app"}, {});
  ASSERT_TRUE(request.has_value());
  EXPECT_THAT(request->providers, IsEmpty());
}

// ---- aur-build-workflow REQ-F-050, REQ-F-066: PrepareLocalPlan arguments ----

LocalPackage localPackage(std::string name) {
  return LocalPackage{
      .name = std::move(name),
      .base = "tool",
      .version = "1:1.2.3-1",
      .arch = "x86_64",
      .sha256 = std::string(64, 'a'),
      .staged = "/caller/chose/this",
  };
}

constexpr std::string_view kBuild = "0123456789abcdef0123456789abcdef";

TEST(ValidateLocalRequestTest, AValidRequestIsAnInstallLocalPlanWithClearedStagedPaths) {
  const auto request =
      validateLocalRequest(kBuild, {localPackage("tool"), localPackage("tool-libs")}, {"tool-libs", "tool"}, {});
  ASSERT_TRUE(request.has_value());
  EXPECT_EQ(request->action, PlanAction::InstallLocal);
  EXPECT_THAT(request->names, ElementsAre("tool", "tool-libs"));
  ASSERT_TRUE(request->local.has_value());
  EXPECT_EQ(request->local->build, kBuild);
  ASSERT_EQ(request->local->packages.size(), 2U);
  EXPECT_TRUE(request->local->packages.front().staged.empty());
  EXPECT_EQ(planActionName(PlanAction::InstallLocal), "install_local");
}

TEST(ValidateLocalRequestTest, ABadBuildIdOrAnyOptionIsInvalid) {
  for (const std::string_view build :
       {std::string_view("0123"), std::string_view("0123456789ABCDEF0123456789ABCDEF"), std::string_view("")}) {
    EXPECT_FALSE(validateLocalRequest(build, {localPackage("tool")}, {"tool"}, {}).has_value()) << build;
  }
  const auto withOption = validateLocalRequest(kBuild, {localPackage("tool")}, {"tool"}, {"install_reason"});
  ASSERT_FALSE(withOption.has_value());
  EXPECT_THAT(withOption.error().names, ElementsAre("install_reason"));
}

TEST(ValidateLocalRequestTest, BadIdentityFieldsNameThePackage) {
  auto badVersion = localPackage("tool");
  badVersion.version = "1.0";  // no pkgrel
  auto badHash = localPackage("tool");
  badHash.sha256 = std::string(64, 'G');
  auto badBase = localPackage("tool");
  badBase.base = "../tool";
  auto badArch = localPackage("tool");
  badArch.arch = "x86 64";
  for (const LocalPackage& package : {badVersion, badHash, badBase, badArch}) {
    const auto request = validateLocalRequest(kBuild, {package}, {"tool"}, {});
    ASSERT_FALSE(request.has_value());
    EXPECT_THAT(request.error().names, ElementsAre("tool"));
  }
}

TEST(ValidateLocalRequestTest, TheSelectionMustEqualTheFiles) {
  EXPECT_FALSE(validateLocalRequest(kBuild, {localPackage("tool"), localPackage("tool-libs")}, {"tool"}, {}));
  const auto extra = validateLocalRequest(kBuild, {localPackage("tool")}, {"tool", "other"}, {});
  ASSERT_FALSE(extra.has_value());
  EXPECT_THAT(extra.error().names, ElementsAre("other"));
  EXPECT_FALSE(validateLocalRequest(kBuild, {localPackage("tool")}, {"tool", "tool"}, {}));
  EXPECT_FALSE(validateLocalRequest(kBuild, {localPackage("tool"), localPackage("tool")}, {"tool"}, {}));
}

TEST(ValidateLocalRequestTest, ZeroOrMoreThanSixteenFilesAreInvalid) {
  EXPECT_FALSE(validateLocalRequest(kBuild, {}, {}, {}).has_value());
  std::vector<LocalPackage> many;
  std::vector<std::string> names;
  for (int i = 0; i < 17; ++i) {
    many.push_back(localPackage("tool" + std::to_string(i)));
    names.push_back("tool" + std::to_string(i));
  }
  EXPECT_FALSE(validateLocalRequest(kBuild, many, names, {}).has_value());
  many.pop_back();
  names.pop_back();
  EXPECT_TRUE(validateLocalRequest(kBuild, many, names, {}).has_value());
}

TEST(ValidateRequestTest, ZeroTooManyOrDuplicateNamesAreInvalid) {
  EXPECT_FALSE(validateRequest("install", {}, {}).has_value());
  EXPECT_THAT(validateRequest("install", {}, {}).error().names, IsEmpty());
  EXPECT_FALSE(validateRequest("install", std::vector<std::string>(65, "a"), {}).has_value());
  std::vector<std::string> sixtyFour;
  sixtyFour.reserve(64);
  for (int i = 0; i < 64; ++i) {
    sixtyFour.push_back("pkg" + std::to_string(i));
  }
  EXPECT_TRUE(validateRequest("install", sixtyFour, {}).has_value());
  const auto duplicate = validateRequest("install", {"app", "lib", "app"}, {});
  ASSERT_FALSE(duplicate.has_value());
  EXPECT_THAT(duplicate.error().names, ElementsAre("app"));
}

TEST(ValidateRequestTest, ReportsEveryOffendingName) {
  const auto request =
      validateRequest("install", {"ok", "/tmp/x.pkg.tar.zst", "https://example.org/a", "file:///x", "../foo"}, {});
  ASSERT_FALSE(request.has_value());
  EXPECT_EQ(request.error().code, TransactionErrorCode::InvalidArgument);
  EXPECT_THAT(request.error().names, ElementsAre("/tmp/x.pkg.tar.zst", "https://example.org/a", "file:///x", "../foo"));
}

TEST(ValidateRequestTest, OffendingValuesAreSanitized) {
  const auto request = validateRequest("install", {"bad\nname"}, {});
  ASSERT_FALSE(request.has_value());
  EXPECT_THAT(request.error().names, ElementsAre("bad?name"));
}

// ---- system-upgrade REQ-F-002: PrepareUpgrade takes an empty options map only ----

TEST(UpgradeRequestTest, AnEmptyOptionsMapIsAnUpgradeRequest) {
  const auto request = validateUpgradeRequest({});
  ASSERT_TRUE(request.has_value());
  EXPECT_EQ(request->action, PlanAction::Upgrade);
  EXPECT_TRUE(request->names.empty());
  EXPECT_EQ(planActionName(PlanAction::Upgrade), "upgrade");
}

TEST(UpgradeRequestTest, AnyOptionKeyIsInvalidArgument) {
  for (const auto& keys : {std::vector<std::string>{"noconfirm"}, std::vector<std::string>{"IgnorePkg"}}) {
    const auto request = validateUpgradeRequest(keys);
    ASSERT_FALSE(request.has_value());
    EXPECT_EQ(request.error().code, TransactionErrorCode::InvalidArgument);
    EXPECT_EQ(request.error().names, keys);
  }
}

TEST(UpgradeRequestTest, PreparePlanRefusesTheUpgradeAction) {
  const auto request = validateRequest("upgrade", {"app"}, {});
  ASSERT_FALSE(request.has_value());
  EXPECT_EQ(request.error().code, TransactionErrorCode::InvalidArgument);
}

}  // namespace
}  // namespace holonight_packages_domain
