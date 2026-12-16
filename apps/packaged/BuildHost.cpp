#include "BuildHost.h"

#include "holonight_packages_build/batch_state_machine.h"

#include <QMetaObject>

#include <algorithm>
#include <fstream>
#include <utility>

using holonight_packages_build_runner::BuildEngine;
using holonight_packages_domain::BuildLogLine;
using holonight_packages_domain::BuildRecord;
using holonight_packages_domain::BuildState;
using holonight_packages_domain::BuildSummary;

namespace {

// The last `maxBytes` of the kept log, split into lines; a cut first line is dropped.
std::vector<std::string> logTail(const std::filesystem::path& file, std::uint64_t maxBytes) {
  std::ifstream input(file, std::ios::binary | std::ios::ate);
  if (!input) {
    return {};
  }
  const auto size = static_cast<std::uint64_t>(input.tellg());
  const std::uint64_t start = size > maxBytes ? size - maxBytes : 0;
  input.seekg(static_cast<std::streamoff>(start));
  std::string text(size - start, '\0');
  input.read(text.data(), static_cast<std::streamsize>(text.size()));
  text.resize(static_cast<std::size_t>(input.gcount()));
  std::vector<std::string> lines;
  std::size_t begin = 0;
  if (start > 0) {
    const auto first = text.find('\n');
    begin = first == std::string::npos ? text.size() : first + 1;
  }
  while (begin < text.size()) {
    const auto end = text.find('\n', begin);
    if (end == std::string::npos) {
      break;  // an unfinished last line is not shown
    }
    lines.push_back(text.substr(begin, end - begin));
    begin = end + 1;
  }
  return lines;
}

bool isLive(BuildState state) {
  return state == BuildState::Planning || state == BuildState::Reviewing || state == BuildState::Building;
}

}  // namespace

BuildHost::BuildHost(holonight_packages_build_runner::BuildEngineOptions options, BatchHostOptions batches,
                     QObject* parent)
    : QObject(parent),
      limits_(options.limits),
      store_(options.store),
      context_(new QObject()) {  // NOLINT(cppcoreguidelines-owning-memory): deleted on its thread in ~BuildHost
  thread_.setObjectName(QStringLiteral("build"));
  context_->moveToThread(&thread_);
  holonight_packages_build_runner::BatchEngineOptions batchOptions{
      .engine = nullptr,
      .store = std::move(batches.store),
      .candidates = std::move(batches.candidates),
      .installed = options.installed,
      .oracle = options.oracle,
      .clock = options.clock,
      .journal = std::move(batches.journal),
      .new_id = batches.new_id ? std::move(batches.new_id) : options.new_id,
      .aur_enabled = options.aur_enabled,
      .limits = options.limits,
      .compare = std::move(batches.compare),
  };
  has_batches_ = batchOptions.store != nullptr && batchOptions.candidates != nullptr;
  engine_ = std::make_unique<BuildEngine>(
      std::move(options),
      holonight_packages_build_runner::BuildEngineEvents{
          .state_changed = [this](const BuildRecord& record) { onStateChanged(record); },
          .log_line = [this](std::string_view build,
                             const holonight_packages_build::LogLine& line) { onLogLine(build, line); },
      });
  thread_.start();
  if (has_batches_) {
    batchOptions.engine = engine_.get();
    QMetaObject::invokeMethod(
        context_,
        [this, &batchOptions] {
          batches_ = std::make_unique<Batches>(
              std::move(batchOptions),
              holonight_packages_build_runner::BatchEngineEvents{
                  .changed = [this](const holonight_packages_domain::BatchRecord& record) { onBatchChanged(record); },
              });
        },
        Qt::BlockingQueuedConnection);
  }
}

BuildHost::~BuildHost() {
  // The engine's destructor stops a running unit; its timers belong to the build thread, so it is deleted there. The
  // context is deleted once the thread has ended.
  QMetaObject::invokeMethod(
      context_,
      [this] {
        batches_.reset();
        engine_.reset();
      },
      Qt::BlockingQueuedConnection);
  thread_.quit();
  thread_.wait();
  delete context_;  // NOLINT(cppcoreguidelines-owning-memory)
}

void BuildHost::post(std::function<void()> work) {
  QMetaObject::invokeMethod(context_, std::move(work), Qt::QueuedConnection);
}

void BuildHost::recover() {
  QMetaObject::invokeMethod(
      context_,
      [this] {
        engine_->recover();
        if (batches_) {
          batches_->recover();  // after the engine: a running batch ends, nothing resumes (REQ-F-037)
        }
        refreshSnapshot();
      },
      Qt::BlockingQueuedConnection);
}

void BuildHost::interrupt() { engine_->interrupt(); }

void BuildHost::installCallerLeft(const std::string& caller) {
  post([this, caller] {
    if (batches_) {
      batches_->installCallerLeft(caller);
    }
    engine_->installCallerLeft(caller);
    refreshSnapshot();
  });
}

void BuildHost::touchBatchOf(std::string_view build) {
  if (const std::string batch = batchOf(build); !batch.empty() && batches_) {
    post([this, batch] { batches_->touch(batch); });
  }
}

void BuildHost::refreshSnapshot() {
  std::map<std::string, BuildSummary, std::less<>> summaries;
  std::map<std::string, std::vector<holonight_packages_domain::BuildOutput>, std::less<>> outputs;
  for (const BuildRecord& record : engine_->list()) {
    summaries.emplace(record.id, BuildEngine::summaryOf(record));
    if (record.state == BuildState::Ready || record.state == BuildState::Installing) {
      outputs.emplace(record.id, engine_->outputs(record.id));
    }
  }
  std::map<std::string, holonight_packages_domain::BatchSummary, std::less<>> batchSummaries;
  if (batches_) {
    for (const auto& record : batches_->list()) {
      batchSummaries.emplace(record.id, Batches::summaryOf(record));
    }
  }
  const std::scoped_lock lock(mutex_);
  summaries_ = std::move(summaries);
  outputs_ = std::move(outputs);
  batch_summaries_ = std::move(batchSummaries);
}

void BuildHost::onBatchChanged(const holonight_packages_domain::BatchRecord& record) {
  auto summary = Batches::summaryOf(record);
  {
    const std::scoped_lock lock(mutex_);
    batch_summaries_.insert_or_assign(record.id, summary);
  }
  // REQ-NF-005: the signal leaves from the callback that persisted the change.
  QMetaObject::invokeMethod(
      this, [this, summary = std::move(summary)] { emit batchChanged(summary); }, Qt::QueuedConnection);
}

void BuildHost::onStateChanged(const BuildRecord& record) {
  if (batches_) {
    batches_->onBuildChanged(record);  // the batch moves its member before the Builds signal (DESIGN 5.3)
  }
  BuildSummary summary = BuildEngine::summaryOf(record);
  std::optional<std::vector<holonight_packages_domain::BuildOutput>> outputs;
  if (record.state == BuildState::Ready || record.state == BuildState::Installing) {
    outputs = engine_->outputs(record.id);
  }
  bool changed = true;
  {
    const std::scoped_lock lock(mutex_);
    if (const auto known = summaries_.find(record.id); known != summaries_.end()) {
      changed = known->second.state != record.state || known->second.reason != record.reason;
    }
    summaries_.insert_or_assign(record.id, summary);
    if (outputs) {
      outputs_.insert_or_assign(record.id, std::move(*outputs));
    } else {
      outputs_.erase(record.id);
    }
    // A batch member plans, waits and builds later: its live log starts again when it builds.
    if (record.state == BuildState::Planning || (record.state == BuildState::Building && live_build_ != record.id)) {
      live_build_ = record.id;
      live_log_ = std::make_unique<holonight_packages_build::LogBuffer>(limits_.buffer_lines, limits_.buffer_bytes);
    } else if (!isLive(record.state) && live_build_ == record.id) {
      live_build_.clear();
      live_log_.reset();
    }
  }
  if (changed) {  // an approval rewrites the record without a state change
    QMetaObject::invokeMethod(this, [this, summary] { emit stateChanged(summary); }, Qt::QueuedConnection);
  }
}

void BuildHost::onLogLine(std::string_view build, const holonight_packages_build::LogLine& line) {
  {
    const std::scoped_lock lock(mutex_);
    if (live_log_ && live_build_ == build) {
      (void)live_log_->append(line.text);
    }
  }
  QMetaObject::invokeMethod(
      this,
      [this, build = QString::fromStdString(std::string(build)),
       line = BuildLogLine{.sequence = line.sequence, .text = line.text}] { emit logLine(build, line); },
      Qt::QueuedConnection);
}

std::vector<BuildSummary> BuildHost::summaries() const {
  std::vector<BuildSummary> list;
  {
    const std::scoped_lock lock(mutex_);
    list.reserve(summaries_.size());
    for (const auto& entry : summaries_) {
      list.push_back(entry.second);
    }
  }
  std::ranges::sort(list, [](const BuildSummary& left, const BuildSummary& right) {
    return left.started_at != right.started_at ? left.started_at > right.started_at : left.id > right.id;
  });
  return list;
}

std::vector<holonight_packages_domain::BatchSummary> BuildHost::batches() const {
  std::vector<holonight_packages_domain::BatchSummary> list;
  {
    const std::scoped_lock lock(mutex_);
    list.reserve(batch_summaries_.size());
    for (const auto& entry : batch_summaries_) {
      list.push_back(entry.second);
    }
  }
  std::ranges::sort(list, [](const auto& left, const auto& right) {
    return left.created_at != right.created_at ? left.created_at > right.created_at : left.id > right.id;
  });
  return list;
}

std::optional<holonight_packages_domain::BatchSummary> BuildHost::batch(std::string_view batch) const {
  const std::scoped_lock lock(mutex_);
  const auto found = batch_summaries_.find(batch);
  return found != batch_summaries_.end() ? std::optional(found->second) : std::nullopt;
}

std::string BuildHost::batchOf(std::string_view build) const {
  const std::scoped_lock lock(mutex_);
  for (const auto& [key, summary] : batch_summaries_) {
    if (summary.state != holonight_packages_domain::BatchState::Ended &&
        std::ranges::any_of(summary.members, [build](const auto& member) { return member.build == build; })) {
      return key;
    }
  }
  return {};
}

bool BuildHost::batchRunning() const {
  const std::scoped_lock lock(mutex_);
  return std::ranges::any_of(
      batch_summaries_, [](const auto& entry) { return holonight_packages_build::batchHoldsSlot(entry.second.state); });
}

std::optional<BuildSummary> BuildHost::summary(std::string_view build) const {
  const std::scoped_lock lock(mutex_);
  const auto found = summaries_.find(build);
  return found != summaries_.end() ? std::optional(found->second) : std::nullopt;
}

std::optional<std::vector<holonight_packages_domain::BuildOutput>> BuildHost::outputs(std::string_view build) const {
  const std::scoped_lock lock(mutex_);
  const auto found = outputs_.find(build);
  return found != outputs_.end() ? std::optional(found->second) : std::nullopt;
}

std::optional<AttachLines> BuildHost::attach(std::string_view build, std::uint64_t after) const {
  AttachLines result{.next_seq = after, .dropped = 0, .lines = {}, .live = false};
  std::uint32_t logLines = 0;
  {
    const std::scoped_lock lock(mutex_);
    const auto found = summaries_.find(build);
    if (found == summaries_.end()) {
      return std::nullopt;
    }
    result.live = isLive(found->second.state);
    if (live_log_ && live_build_ == build) {
      for (const auto& line : live_log_->lines()) {
        if (line.sequence > after) {
          result.lines.push_back({.sequence = line.sequence, .text = line.text});
        }
      }
      const std::uint64_t first = result.lines.empty() ? live_log_->lastSequence() + 1 : result.lines.front().sequence;
      result.dropped = static_cast<std::uint32_t>(first > after + 1 ? first - after - 1 : 0);
      result.next_seq = result.lines.empty() ? after : result.lines.back().sequence;
      return result;
    }
    if (result.live) {
      return result;  // planning or reviewing: no lines yet
    }
  }
  // An ended build: the tail of its kept log, numbered from the line count of the record.
  const auto record = store_->loadBuild(build);
  logLines = record ? record->log_lines : 0;
  auto tail = logTail(store_->logPath(build), limits_.buffer_bytes);
  if (tail.size() > limits_.buffer_lines) {
    tail.erase(tail.begin(), tail.end() - static_cast<std::ptrdiff_t>(limits_.buffer_lines));
  }
  const std::uint64_t total = std::max<std::uint64_t>(logLines, tail.size());
  std::uint64_t sequence = total - tail.size();
  for (std::string& text : tail) {
    ++sequence;
    if (sequence > after) {
      result.lines.push_back({.sequence = sequence, .text = std::move(text)});
    }
  }
  const std::uint64_t first = result.lines.empty() ? total + 1 : result.lines.front().sequence;
  result.dropped = static_cast<std::uint32_t>(first > after + 1 ? first - after - 1 : 0);
  result.next_seq = result.lines.empty() ? after : result.lines.back().sequence;
  return result;
}
