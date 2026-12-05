#include "holonight_packages_application/source_call_scheduler.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace holonight_packages_application {

SourceCallScheduler::SourceCallScheduler(Now now, TimerFactory make_timer)
    : now_(std::move(now)), make_timer_(std::move(make_timer)) {}

SourceCallScheduler::~SourceCallScheduler() = default;

void SourceCallScheduler::submit(std::string_view source, Kind kind, bool remote, std::chrono::milliseconds min_spacing,
                                 Start start, Superseded superseded) {
  if (!remote) {
    start({});
    return;
  }
  auto found = sources_.find(source);
  if (found == sources_.end()) {
    found = sources_.emplace(std::string(source), SourceState{}).first;
    found->second.timer = make_timer_();
  }
  SourceState& state = found->second;
  state.min_spacing = std::max(min_spacing, std::chrono::milliseconds{0});
  auto& slot = state.pending_calls.at(static_cast<std::size_t>(kind));
  std::optional<Pending> replaced = std::exchange(
      slot, Pending{.start = std::move(start), .superseded = std::move(superseded), .order = next_order_++});
  if (replaced && replaced->superseded) {
    replaced->superseded();
  }
  dispatch(found->first);
}

void SourceCallScheduler::dispatch(const std::string& source) {
  const auto found = sources_.find(source);
  if (found == sources_.end()) {
    return;
  }
  SourceState& state = found->second;
  if (state.awaiting_admission) {
    return;
  }
  std::optional<Pending>* next = nullptr;
  for (auto& slot : state.pending_calls) {
    if (slot && (next == nullptr || slot->order < (*next)->order)) {
      next = &slot;
    }
  }
  if (next == nullptr) {
    state.timer->stop();
    return;
  }
  const auto now = now_();
  const auto due = state.last_start ? std::max(now, *state.last_start + state.min_spacing) : now;
  if (due > now) {
    state.timer->start(std::chrono::ceil<std::chrono::milliseconds>(due - now), [this, source] { dispatch(source); });
    return;
  }
  Pending pending = std::move(**next);
  next->reset();
  state.timer->stop();
  state.awaiting_admission = true;
  pending.start([this, source](auto started) {
    auto& acknowledged = sources_.at(source);
    if (started) {
      acknowledged.last_start = started;
    }
    acknowledged.awaiting_admission = false;
    dispatch(source);
  });
}

}  // namespace holonight_packages_application
