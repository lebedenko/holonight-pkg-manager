#include "holonight_packages_platform/host_facts_collector.h"
#include "text_files.h"

#include <algorithm>
#include <charconv>
#include <deque>
#include <memory>
#include <sstream>
#include <system_error>
#include <unordered_map>

namespace holonight_packages_platform {
namespace {

using holonight_packages_advisor::ProcessEntry;
using holonight_packages_advisor::ProcessTable;

constexpr std::string_view kDeleted = " (deleted)";
constexpr int kStartTimeField = 22;  // proc_pid_stat(5): starttime

std::optional<std::uint32_t> realUid(std::string_view status) {
  const auto offset = status.find("\nUid:");
  if (offset == std::string_view::npos) {
    return std::nullopt;
  }
  const std::string_view rest = trimmed(status.substr(offset + 5, status.find('\n', offset + 1) - offset - 5));
  std::uint32_t uid = 0;
  const auto parsed = std::from_chars(rest.data(), std::to_address(rest.end()), uid);
  return parsed.ec == std::errc{} ? std::optional(uid) : std::nullopt;
}

std::uint64_t startTicks(std::string_view stat) {
  const auto close = stat.rfind(')');  // the name may contain spaces and parentheses
  if (close == std::string_view::npos) {
    return 0;
  }
  std::istringstream fields{std::string(stat.substr(close + 1))};
  std::string field;
  for (int number = 3; number <= kStartTimeField; ++number) {
    if (!(fields >> field)) {
      return 0;
    }
  }
  std::uint64_t ticks = 0;
  std::from_chars(field.data(), std::to_address(field.end()), ticks);
  return ticks;
}

// The pathname of a maps line: what follows the five fixed fields, when it is an absolute path.
std::optional<std::string_view> mappedPath(std::string_view line) {
  std::size_t offset = 0;
  for (int field = 0; field < 5; ++field) {
    offset = line.find_first_not_of(' ', offset);
    offset = offset == std::string_view::npos ? offset : line.find(' ', offset);
    if (offset == std::string_view::npos) {
      return std::nullopt;
    }
  }
  const std::string_view path = trimmed(line.substr(offset));
  if (!path.starts_with('/')) {
    return std::nullopt;
  }
  return path;
}

class Interner {
 public:
  std::uint32_t intern(std::string_view path) {
    if (const auto found = ids_.find(path); found != ids_.end()) {
      return found->second;
    }
    store_.emplace_back(path);
    const auto fresh = static_cast<std::uint32_t>(store_.size() - 1);
    ids_.emplace(store_.back(), fresh);
    return fresh;
  }
  // Moves the paths into the table sorted, and remaps the processes' ids.
  void finish(ProcessTable& table) {
    std::vector<std::uint32_t> order(store_.size());
    for (std::uint32_t i = 0; i < order.size(); ++i) {
      order[i] = i;
    }
    std::ranges::sort(order, [this](std::uint32_t left, std::uint32_t right) { return store_[left] < store_[right]; });
    std::vector<std::uint32_t> remap(store_.size());
    for (std::uint32_t rank = 0; rank < order.size(); ++rank) {
      remap[order[rank]] = rank;
      table.paths.push_back(std::move(store_[order[rank]]));
    }
    for (ProcessEntry& process : table.processes) {
      for (auto* ids : {&process.mapped, &process.deleted}) {
        for (auto& path_id : *ids) {
          path_id = remap[path_id];
        }
        std::ranges::sort(*ids);
      }
    }
  }

 private:
  std::deque<std::string> store_;
  std::unordered_map<std::string_view, std::uint32_t> ids_;
};

// The current user's processes and the files they map (REQ-F-017, REQ-F-025, REQ-F-037). Before the transaction every
// mapped path is kept; for the baseline and after the transaction only deleted maps are (DESIGN D-21).
class ProcessCollector final : public FactCollector {
 public:
  ProcessCollector(std::filesystem::path proc_root, std::uint32_t uid) : proc_root_(std::move(proc_root)), uid_(uid) {}

  [[nodiscard]] std::string_view id() const noexcept override { return "processes"; }
  [[nodiscard]] bool wanted(CollectPurpose /*purpose*/) const noexcept override { return true; }

  [[nodiscard]] std::expected<void, CollectorError> collect(CollectContext& context) override {
    const bool all_maps = context.purpose == CollectPurpose::PreReport;
    ProcessTable& table = context.host->processes;
    table =
        ProcessTable{.collected = true, .mapped_collected = all_maps, .paths = {}, .processes = {}, .not_inspected = 0};
    std::error_code error;
    std::filesystem::directory_iterator entries(proc_root_, error);
    if (error) {
      table.collected = false;
      return std::unexpected(CollectorError{.message = "The running processes could not be listed."});
    }
    Interner interner;
    for (const auto& entry : entries) {
      if (context.stop.stop_requested()) {
        table = ProcessTable{};
        return std::unexpected(CollectorError{.message = "cancelled"});
      }
      const std::string name = entry.path().filename().string();
      std::int32_t pid = 0;
      if (std::from_chars(name.data(), std::to_address(name.end()), pid).ec != std::errc{} || pid <= 0) {
        continue;
      }
      inspect(entry.path(), pid, all_maps, interner, table);
    }
    interner.finish(table);
    if (table.not_inspected > 0) {
      context.host->coverage.push_back(
          {.source = "processes", .text = std::to_string(table.not_inspected) + " processes not inspected."});
    }
    return {};
  }

 private:
  void inspect(const std::filesystem::path& directory, std::int32_t pid, bool all_maps, Interner& interner,
               ProcessTable& table) const {
    const auto status = readText(directory / "status");
    if (!status) {
      return;  // vanished before it could be identified: not ours to count
    }
    if (realUid("\n" + *status) != uid_) {
      return;  // another user's process is never inspected
    }
    const auto start = startTicks(readText(directory / "stat").value_or(""));
    const auto maps = readText(directory / "maps");
    if (!maps) {
      ++table.not_inspected;  // vanished, or not dumpable
      return;
    }
    const auto end = startTicks(readText(directory / "stat").value_or(""));
    if (!all_maps && start != end) {
      ++table.not_inspected;
      return;
    }
    ProcessEntry process{
        .pid = pid,
        .start_ticks = end,
        .name = std::string(trimmed(readText(directory / "comm").value_or(""))),
        .mapped = {},
        .deleted = {},
    };
    bool any_file = false;
    std::istringstream lines(*maps);
    for (std::string line; std::getline(lines, line);) {
      auto path = mappedPath(line);
      if (!path) {
        continue;
      }
      any_file = true;
      const bool deleted = path->ends_with(kDeleted);
      if (deleted) {
        path = path->substr(0, path->size() - kDeleted.size());
      }
      const std::uint32_t path_id = interner.intern(path->substr(1));
      if (deleted && std::ranges::find(process.deleted, path_id) == process.deleted.end()) {
        process.deleted.push_back(path_id);
      }
      if (all_maps && std::ranges::find(process.mapped, path_id) == process.mapped.end()) {
        process.mapped.push_back(path_id);
      }
    }
    if (any_file) {
      table.processes.push_back(std::move(process));
    }
  }

  std::filesystem::path proc_root_;
  std::uint32_t uid_;
};

}  // namespace

bool matchesProcess(const std::filesystem::path& proc_root, std::uint32_t uid,
                    const holonight_packages_advisor::ProcessTarget& process) {
  if (process.pid <= 0 || process.start_ticks == 0) {
    return false;
  }
  const auto directory = proc_root / std::to_string(process.pid);
  const auto status = readText(directory / "status");
  return status && realUid("\n" + *status) == uid &&
         startTicks(readText(directory / "stat").value_or("")) == process.start_ticks;
}

std::unique_ptr<FactCollector> makeProcessCollector(std::filesystem::path proc_root, std::uint32_t uid) {
  return std::make_unique<ProcessCollector>(std::move(proc_root), uid);
}

}  // namespace holonight_packages_platform
