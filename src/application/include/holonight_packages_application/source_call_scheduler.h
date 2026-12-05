#pragma once

#include "holonight_packages_application/remote_package_source.h"
#include "holonight_packages_application/update_check_ports.h"

#include <array>
#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace holonight_packages_application {

// external-sources-aur (DESIGN 5.3, REQ-F-008, REQ-F-027): spaces and supersedes the interactive calls of remote
// sources. Main thread only. Lookups do not pass through it.
//
// Local source: the call starts at once, without spacing or superseding. Remote source: one pending slot per
// (source, kind); a new submission for a filled slot supersedes the old one. Dispatch waits for the previous admission
// or refusal, then spaces requests from the last acknowledged start, oldest submission first. Pending calls are
// dropped without a callback on destruction.
class SourceCallScheduler {
 public:
  enum class Kind : std::uint8_t { Search, Details };
  using Now = std::function<std::chrono::steady_clock::time_point()>;
  using Start = std::function<void(TransportAdmission)>;  // calls the source
  using Superseded = std::function<void()>;               // completes the call with the Superseded error
  using TimerFactory = std::function<std::unique_ptr<OneShotTimer>()>;

  SourceCallScheduler(Now now, TimerFactory make_timer);
  ~SourceCallScheduler();
  SourceCallScheduler(const SourceCallScheduler&) = delete;
  SourceCallScheduler& operator=(const SourceCallScheduler&) = delete;
  SourceCallScheduler(SourceCallScheduler&&) = delete;
  SourceCallScheduler& operator=(SourceCallScheduler&&) = delete;

  void submit(std::string_view source, Kind kind, bool remote, std::chrono::milliseconds min_spacing, Start start,
              Superseded superseded);

 private:
  struct Pending {
    Start start;
    Superseded superseded;
    std::uint64_t order = 0;
  };
  struct SourceState {
    std::optional<std::chrono::steady_clock::time_point> last_start;
    bool awaiting_admission = false;
    std::chrono::milliseconds min_spacing{0};
    std::array<std::optional<Pending>, 2> pending_calls;  // indexed by Kind
    std::unique_ptr<OneShotTimer> timer;
  };

  void dispatch(const std::string& source);

  Now now_;
  TimerFactory make_timer_;
  std::map<std::string, SourceState, std::less<>> sources_;
  std::uint64_t next_order_ = 0;
};

}  // namespace holonight_packages_application
