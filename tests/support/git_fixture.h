#pragma once

#include "holonight_packages_build_runner/qt_process_runner.h"

#include <filesystem>
#include <fstream>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace holonight_packages_testing {

// aur-build-workflow DESIGN 10.1: file:// fixture AUR repositories made with the real git. Each pkgbase is a
// repository at <root>/aur/<pkgbase>.git, so the clone URL is the production shape `<base><pkgbase>.git`.
class GitFixture {
 public:
  explicit GitFixture(std::filesystem::path root) : root_(std::move(root)) {
    std::filesystem::create_directories(root_ / "aur");
    std::filesystem::create_directories(root_ / "fixture-home");
  }

  [[nodiscard]] std::string base() const { return "file://" + (root_ / "aur").string() + "/"; }
  [[nodiscard]] std::filesystem::path repository(const std::string& pkgbase) const {
    return root_ / "aur" / (pkgbase + ".git");
  }

  // Writes the files (nullopt deletes one), commits them and returns the new HEAD.
  std::string commit(const std::string& pkgbase, const std::map<std::string, std::optional<std::string>>& files,
                     const std::string& message = "fixture commit") {
    const auto repo = repository(pkgbase);
    if (!std::filesystem::exists(repo / ".git")) {
      std::filesystem::create_directories(repo);
      git(repo, {"init", "--quiet", "--initial-branch=master"});
    }
    for (const auto& [path, content] : files) {
      const auto file = repo / path;
      if (content) {
        std::filesystem::create_directories(file.parent_path());
        std::ofstream(file, std::ios::binary) << *content;
      } else {
        std::filesystem::remove(file);
      }
    }
    git(repo, {"add", "--all"});
    git(repo, {"commit", "--quiet", "--allow-empty", "-m", message});
    return head(pkgbase);
  }

  [[nodiscard]] std::string head(const std::string& pkgbase) {
    std::string out = git(repository(pkgbase), {"rev-parse", "HEAD"});
    while (!out.empty() && out.back() == '\n') {
      out.pop_back();
    }
    return out;
  }

  // A minimal .SRCINFO.
  [[nodiscard]] static std::string srcinfo(const std::string& pkgbase, const std::string& pkgver = "1.0",
                                           const std::string& arch = "x86_64",
                                           const std::vector<std::string>& extra = {},
                                           const std::vector<std::string>& pkgnames = {}) {
    std::string text = "pkgbase = " + pkgbase + "\n\tpkgver = " + pkgver + "\n\tpkgrel = 1\n\tarch = " + arch + "\n";
    for (const std::string& line : extra) {
      text += "\t" + line + "\n";
    }
    for (const std::string& name : pkgnames.empty() ? std::vector<std::string>{pkgbase} : pkgnames) {
      text += "\npkgname = " + name + "\n";
    }
    return text;
  }

  [[nodiscard]] static std::string pkgbuild(const std::string& pkgbase, const std::string& pkgver = "1.0") {
    return "pkgname=" + pkgbase + "\npkgver=" + pkgver + "\npkgrel=1\narch=(x86_64)\npackage() { :; }\n";
  }

  // A whole recipe: PKGBUILD and .SRCINFO.
  std::string recipe(const std::string& pkgbase, const std::string& pkgver = "1.0",
                     const std::vector<std::string>& extra = {}) {
    return commit(pkgbase,
                  {{"PKGBUILD", pkgbuild(pkgbase, pkgver)}, {".SRCINFO", srcinfo(pkgbase, pkgver, "x86_64", extra)}});
  }

 private:
  std::string git(const std::filesystem::path& repo, std::vector<std::string> arguments) {
    arguments.insert(arguments.begin(), {"/usr/bin/git", "-C", repo.string()});
    const auto result = runner_.run(
        holonight_packages_build::ProcessSpec{
            .arguments = std::move(arguments),
            .environment =
                {
                    "PATH=/usr/bin",
                    "HOME=" + (root_ / "fixture-home").string(),
                    "GIT_CONFIG_NOSYSTEM=1",
                    "GIT_CONFIG_GLOBAL=/dev/null",
                    "GIT_AUTHOR_NAME=Fixture",
                    "GIT_AUTHOR_EMAIL=fixture@example.invalid",
                    "GIT_COMMITTER_NAME=Fixture",
                    "GIT_COMMITTER_EMAIL=fixture@example.invalid",
                    "LC_ALL=C",
                },
            .working_directory = root_,
            .merge_channels = false,
        },
        holonight_packages_build::RunOptions{});
    if (!result.succeeded()) {
      throw std::runtime_error("fixture git failed: " + result.errors);
    }
    return result.output;
  }

  std::filesystem::path root_;
  holonight_packages_build_runner::QtProcessRunner runner_;
};

}  // namespace holonight_packages_testing
