#pragma once

// Fixture trees for the advisor's collectors (deterministic-advisor DESIGN 12.1): procRoot, sysRoot, modulesRoot and
// srcRoot under one temporary directory. Never the host's /proc or /sys (REQ-C-004).
#include "holonight_packages_platform/fact_roots.h"

#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include <system_error>
#include <vector>

namespace holonight_advisor_testing {

class ProcTree {
 public:
  ProcTree() {
    std::random_device device;
    base_ = std::filesystem::temp_directory_path() / ("holonight-proc-tree-" + std::to_string(device()));
    for (const char* dir : {"proc", "sys/module", "modules", "src"}) {
      std::filesystem::create_directories(base_ / dir);
    }
  }
  ~ProcTree() {
    std::error_code error;
    std::filesystem::permissions(base_ / "sys/module", std::filesystem::perms::owner_all, error);
    std::filesystem::remove_all(base_, error);
  }
  ProcTree(const ProcTree&) = delete;
  ProcTree& operator=(const ProcTree&) = delete;
  ProcTree(ProcTree&&) = delete;
  ProcTree& operator=(ProcTree&&) = delete;

  [[nodiscard]] holonight_packages_platform::FactRoots roots() const {
    return {.proc = base_ / "proc", .sys = base_ / "sys", .modules = base_ / "modules", .src = base_ / "src"};
  }
  [[nodiscard]] const std::filesystem::path& base() const { return base_; }

  void write(const std::filesystem::path& relative, const std::string& text) const {
    std::filesystem::create_directories((base_ / relative).parent_path());
    std::ofstream(base_ / relative) << text;
  }

  // A process directory: status with the real uid, stat with `start_ticks` as field 22, comm, and maps lines for the
  // given paths ("(deleted)" appended for the deleted ones). `with_maps` false leaves maps out.
  void process(int pid, unsigned uid, const std::string& name, const std::vector<std::string>& mapped,
               const std::vector<std::string>& deleted = {}, bool with_maps = true, unsigned long start = 1000) const {
    const std::string dir = "proc/" + std::to_string(pid) + "/";
    write(dir + "status", "Name:\t" + name + "\nUmask:\t0022\nUid:\t" + std::to_string(uid) + "\t" +
                              std::to_string(uid) + "\t" + std::to_string(uid) + "\t" + std::to_string(uid) + "\n");
    std::string stat = std::to_string(pid) + " (" + name + ") S";
    for (int field = 4; field < 22; ++field) {
      stat += " 0";
    }
    write(dir + "stat", stat + " " + std::to_string(start) + " 0 0\n");
    write(dir + "comm", name + "\n");
    if (!with_maps) {
      return;
    }
    std::string maps = "7f00-7f01 r--p 00000000 00:00 0                          [heap]\n";
    for (const auto& path : mapped) {
      maps += "7f01-7f02 r-xp 00000000 08:01 1234                       /" + path + "\n";
    }
    for (const auto& path : deleted) {
      maps += "7f02-7f03 r-xp 00000000 08:01 1235                       /" + path + " (deleted)\n";
    }
    write(dir + "maps", maps);
  }

 private:
  std::filesystem::path base_;
};

}  // namespace holonight_advisor_testing
