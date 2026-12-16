#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>

// Every number of the build workflow in one place (aur-build-workflow DESIGN 4.6 and 5.4). The defaults are the
// production values; tests inject smaller ones.
namespace holonight_packages_build {

inline constexpr std::uint64_t kKiB = 1024;
inline constexpr std::uint64_t kMiB = 1024 * kKiB;
inline constexpr std::uint64_t kGiB = 1024 * kMiB;

struct BuildLimits {
  // Git (DESIGN 5.3): a 300 s timer, and git's own low-speed abort below 17 bytes per second for 60 s (1 kB / 60 s).
  std::chrono::seconds git_timeout{300};
  std::uint32_t git_low_speed_limit = 17;
  std::uint32_t git_low_speed_time = 60;
  std::chrono::seconds kill_grace{5};  // SIGTERM, then SIGKILL after this

  // The build (DESIGN 5.4).
  std::chrono::milliseconds build_timeout{std::chrono::hours(2)};  // milliseconds, so tests can inject 200 ms
  std::chrono::seconds unit_runtime_max{7260};  // RuntimeMaxSec: the backstop 60 s after the service's own timer
  std::chrono::seconds unit_stop_timeout{30};   // TimeoutStopSec
  std::uint64_t memory_max = 8 * kGiB;
  std::uint32_t cpu_quota_percent_per_cpu = 75;
  std::uint32_t cpu_quota_minimum_percent = 100;
  std::uint32_t tasks_max = 4096;
  int nice = 10;
  std::uint64_t free_space = 2 * kGiB;

  // The sandbox probe.
  std::chrono::seconds probe_timeout{20};
  std::chrono::seconds probe_cache{600};
  std::uint32_t probe_max_processes = 16;

  // Logs (DESIGN 4.6, 4.7).
  std::uint64_t log_file_max = 50 * kMiB;
  std::size_t logs_kept = 10;
  std::uint64_t logs_total_max = 50 * kMiB;
  std::size_t buffer_lines = 5000;
  std::uint64_t buffer_bytes = 1 * kMiB;
  std::size_t line_max_bytes = 4 * kKiB;

  // Artifacts.
  std::uint64_t artifact_store_max = 5 * kGiB;
  std::size_t artifact_files_max = 16;
  std::chrono::hours artifact_lifetime{24 * 7};
  std::chrono::hours artifact_sweep_interval{6};

  // Review.
  std::size_t review_files_max = 1000;
  std::uint64_t review_text_max = 256 * kKiB;
  std::uint64_t review_hash_max = 64 * kMiB;
  std::uint64_t clone_size_max = 256 * kMiB;
  std::size_t binary_probe_bytes = 8000;
  std::chrono::milliseconds review_idle_timeout{std::chrono::hours(1)};

  // Batch updates (aur-bulk-update DESIGN 4.4): the helper's local-package request limit, which is also the system
  // bus limit of descriptors in one message (REQ-F-045). The review idle timeout above restarts at every review action.
  std::size_t batch_members_max = 16;
  std::size_t batch_files_max = 16;
  std::size_t batches_kept = 10;

  // Records.
  std::size_t records_kept = 10;
  std::size_t approvals_per_pkgbase = 5;
  std::size_t srcinfo_packages_max = 64;
  std::uint64_t record_file_max = 256 * kKiB;
};

}  // namespace holonight_packages_build
