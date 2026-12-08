#pragma once

#include "holonight_packages_domain/build_pipeline.h"

#include <algorithm>
#include <deque>
#include <expected>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace holonight_packages_testing {

// aur-build-workflow DESIGN 10.1: a BuildPipelinePort with scripted results. Every call is recorded by name; its
// reply is queued and delivered by deliver() (never inside the call), so tests control the order of replies and
// events. A call without a scripted reply gets the default value of its type with an ok result.
class FakeBuildsClient final : public holonight_packages_domain::BuildPipelinePort {
 public:
  template <typename T>
  using Reply = std::expected<T, holonight_packages_domain::PipelineFailure>;

  void setEvents(Events events) override { events_ = std::move(events); }
  [[nodiscard]] bool available() const override { return available_; }

  void checkToolchain(Done<std::vector<std::string>> done) override {
    record("CheckToolchain");
    queue(std::move(done), next(toolchain_replies));
  }
  void plan(const std::string& pkgname, holonight_packages_domain::BuildKind intent,
            Done<holonight_packages_domain::BuildPlanReply> done) override {
    record("Plan " + pkgname + " " + std::string(holonight_packages_domain::buildKindName(intent)));
    queue(std::move(done), next(plan_replies));
  }
  void reviewPlan(const holonight_packages_domain::BuildRef& build,
                  Done<holonight_packages_domain::BuildPlanReply> done) override {
    record("GetReviewPlan " + build);
    queue(std::move(done), next(review_plan_replies));
  }
  void reviewFiles(const holonight_packages_domain::BuildRef& build,
                   Done<holonight_packages_domain::BuildReviewFilesReply> done) override {
    record("GetReviewFiles " + build);
    queue(std::move(done), next(review_files_replies));
  }
  void reviewText(const holonight_packages_domain::BuildRef& build, std::uint32_t index, bool diff,
                  Done<holonight_packages_domain::BuildReviewTextReply> done) override {
    record("GetReviewText " + build + " " + std::to_string(index) + (diff ? " diff" : " file"));
    queue(std::move(done), next(review_text_replies));
  }
  void approve(const holonight_packages_domain::BuildRef& build, const std::string& commit,
               Done<holonight_packages_domain::BuildResult> done) override {
    record("Approve " + build + " " + commit);
    queue(std::move(done), next(approve_replies));
  }
  void start(const holonight_packages_domain::BuildRef& build,
             Done<holonight_packages_domain::BuildResult> done) override {
    record("Start " + build);
    queue(std::move(done), next(start_replies));
  }
  void cancel(const holonight_packages_domain::BuildRef& build,
              Done<holonight_packages_domain::BuildResult> done) override {
    record("Cancel " + build);
    queue(std::move(done), next(cancel_replies));
  }
  void attach(const holonight_packages_domain::BuildRef& build, std::uint64_t after,
              Done<holonight_packages_domain::BuildAttachReply> done) override {
    record("Attach " + build + " " + std::to_string(after));
    queue(std::move(done), next(attach_replies));
  }
  void detach(const holonight_packages_domain::BuildRef& build, Done<void> done) override {
    record("Detach " + build);
    queue(std::move(done), Reply<void>{});
  }
  void list(Done<std::vector<holonight_packages_domain::BuildSummary>> done) override {
    record("ListBuilds");
    queue(std::move(done), next(list_replies));
  }
  void artifacts(const holonight_packages_domain::BuildRef& build,
                 Done<holonight_packages_domain::BuildArtifactsReply> done) override {
    record("GetArtifacts " + build);
    queue(std::move(done), next(artifacts_replies));
  }
  void beginInstall(const holonight_packages_domain::BuildRef& build, const std::vector<std::string>& selected,
                    Done<holonight_packages_domain::BuildBeginInstallReply> done) override {
    std::string names;
    for (const std::string& name : selected) {
      names += " " + name;
    }
    record("BeginInstall " + build + names);
    queue(std::move(done), next(begin_install_replies));
  }
  void endInstall(const holonight_packages_domain::BuildRef& build, holonight_packages_domain::InstallOutcome outcome,
                  Done<holonight_packages_domain::BuildResult> done) override {
    record("EndInstall " + build + " " + std::string(holonight_packages_domain::installOutcomeName(outcome)));
    queue(std::move(done), next(end_install_replies));
  }
  void discard(const holonight_packages_domain::BuildRef& build,
               Done<holonight_packages_domain::BuildResult> done) override {
    record("Discard " + build);
    queue(std::move(done), next(discard_replies));
  }
  void cleanup(const holonight_packages_domain::BuildRef& build, Done<std::vector<std::string>> done) override {
    record("GetCleanup " + build);
    queue(std::move(done), next(cleanup_replies));
  }
  void dismissCleanup(const holonight_packages_domain::BuildRef& build, Done<void> done) override {
    record("DismissCleanup " + build);
    queue(std::move(done), Reply<void>{});
  }

  // Runs queued replies (and the replies they cause) until none is left.
  void deliver() {
    while (!pending_.empty()) {
      auto reply = std::move(pending_.front());
      pending_.pop_front();
      reply();
    }
  }
  void deliverLatest() {
    if (!pending_.empty()) {
      auto reply = std::move(pending_.back());
      pending_.pop_back();
      reply();
    }
  }
  void emitState(const holonight_packages_domain::BuildStateChange& change) const {
    if (events_.state_changed) {
      events_.state_changed(change);
    }
  }
  void emitLine(const holonight_packages_domain::BuildLogEvent& line) const {
    if (events_.log_line) {
      events_.log_line(line);
    }
  }
  void setAvailable(bool available) {
    available_ = available;
    if (events_.availability_changed) {
      events_.availability_changed(available);
    }
  }
  [[nodiscard]] std::size_t callsStartingWith(const std::string& prefix) const {
    return static_cast<std::size_t>(
        std::ranges::count_if(calls, [&](const std::string& call) { return call.starts_with(prefix); }));
  }
  [[nodiscard]] bool hasEvents() const { return static_cast<bool>(events_.state_changed); }

  std::vector<std::string> calls;
  std::deque<Reply<std::vector<std::string>>> toolchain_replies;
  std::deque<Reply<holonight_packages_domain::BuildPlanReply>> plan_replies;
  std::deque<Reply<holonight_packages_domain::BuildPlanReply>> review_plan_replies;
  std::deque<Reply<holonight_packages_domain::BuildReviewFilesReply>> review_files_replies;
  std::deque<Reply<holonight_packages_domain::BuildReviewTextReply>> review_text_replies;
  std::deque<Reply<holonight_packages_domain::BuildResult>> approve_replies;
  std::deque<Reply<holonight_packages_domain::BuildResult>> start_replies;
  std::deque<Reply<holonight_packages_domain::BuildResult>> cancel_replies;
  std::deque<Reply<holonight_packages_domain::BuildAttachReply>> attach_replies;
  std::deque<Reply<std::vector<holonight_packages_domain::BuildSummary>>> list_replies;
  std::deque<Reply<holonight_packages_domain::BuildArtifactsReply>> artifacts_replies;
  std::deque<Reply<holonight_packages_domain::BuildBeginInstallReply>> begin_install_replies;
  std::deque<Reply<holonight_packages_domain::BuildResult>> end_install_replies;
  std::deque<Reply<holonight_packages_domain::BuildResult>> discard_replies;
  std::deque<Reply<std::vector<std::string>>> cleanup_replies;

 private:
  template <typename T>
  static Reply<T> next(std::deque<Reply<T>>& replies) {
    if (replies.empty()) {
      return T{};
    }
    Reply<T> reply = std::move(replies.front());
    replies.pop_front();
    return reply;
  }
  template <typename T>
  void queue(Done<T> done, Reply<T> reply) {
    pending_.emplace_back([done = std::move(done), reply = std::move(reply)] mutable { done(std::move(reply)); });
  }
  void record(std::string call) { calls.push_back(std::move(call)); }

  Events events_;
  bool available_ = true;
  std::deque<std::function<void()>> pending_;
};

}  // namespace holonight_packages_testing
