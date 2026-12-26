#pragma once

// Fixture worlds of install-provider-choice (DESIGN 10): packages whose dependency resolution raises libalpm provider
// questions. They only add specs to a RepoBuilder of a FixtureRoot (temp dir, file:// repository; REQ-NF-004); the
// caller publishes the repository and writes pacman.conf.

#include "package_spec.h"
#include "repo_builder.h"

#include <cstddef>
#include <string>
#include <utility>
#include <vector>

namespace holonight_transaction_testing {

// A package with one file of exactly `installedBytes` bytes, so that its installed size is known.
inline PackageSpec sizedPackage(std::string name, std::size_t installedBytes, std::vector<std::string> depends = {},
                                std::vector<std::string> provides = {}) {
  PackageSpec spec;
  spec.files = {{"usr/share/" + name + "/payload", std::string(installedBytes, 'x')}};
  spec.name = std::move(name);
  spec.depends = std::move(depends);
  spec.provides = std::move(provides);
  return spec;
}

inline constexpr const char* kBackend = "qt6-multimedia-backend";
inline constexpr const char* kFfmpeg = "qt6-multimedia-ffmpeg";
inline constexpr const char* kGstreamer = "qt6-multimedia-gstreamer";

// okular needs the virtual qt6-multimedia-backend; ffmpeg and gstreamer provide it, added in that order. libalpm offers
// the candidates in database order, so ffmpeg is the first (pacman's default).
inline void addTwoProviderWorld(RepoBuilder& repo) {
  repo.add(sizedPackage("okular", 1000, {kBackend}))
      .add(sizedPackage(kFfmpeg, 500, {}, {kBackend}))
      .add(sizedPackage(kGstreamer, 700, {}, {kBackend}));
}

// tool needs editor (nano or vi); nano needs pager (less or most). Choosing nano raises a second provider question;
// choosing vi raises none.
inline void addNestedProviderWorld(RepoBuilder& repo) {
  repo.add(sizedPackage("tool", 10, {"editor"}))
      .add(sizedPackage("nano", 20, {"pager"}, {"editor"}))
      .add(sizedPackage("vi", 30, {}, {"editor"}))
      .add(sizedPackage("less", 40, {}, {"pager"}))
      .add(sizedPackage("most", 50, {}, {"pager"}));
}

}  // namespace holonight_transaction_testing
