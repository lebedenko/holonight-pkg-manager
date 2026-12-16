#pragma once

#include "holonight_packages_domain/batch_pipeline.h"

#include <algorithm>
#include <deque>
#include <expected>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace holonight_packages_testing {

// aur-bulk-update DESIGN 10.1: a BatchPipelinePort with scripted results, for the batch flow, the controller and the
// runtime tests. Every call is recorded by name; its reply is queued and delivered by deliver() (never inside the
// call). A call without a scripted reply gets the default value of its type with an ok result.
class FakeBatchesClient final : public holonight_packages_domain::BatchPipelinePort {
 public:
  template <typename T>
  using Reply = std::expected<T, holonight_packages_domain::PipelineFailure>;

  void setEvents(Events events) override { events_ = std::move(events); }
  [[nodiscard]] bool available() const override { return available_; }

  void listCandidates(Done<std::vector<holonight_packages_domain::CandidateSummary>> done) override {
    record("ListCandidates");
    queue(std::move(done), next(candidate_replies));
  }
  void begin(const std::vector<std::string>& pkgbases, Done<holonight_packages_domain::BatchBeginReply> done) override {
    record("Begin" + joined(pkgbases));
    queue(std::move(done), next(begin_replies));
  }
  void plan(const holonight_packages_domain::BatchRef& batch,
            Done<holonight_packages_domain::BuildResult> done) override {
    record("Plan " + batch);
    queue(std::move(done), next(plan_replies));
  }
  void decide(const holonight_packages_domain::BatchRef& batch, const std::string& pkgbase,
              holonight_packages_domain::MemberDecision decision, const std::string& commit,
              Done<holonight_packages_domain::BuildResult> done) override {
    record("Decide " + batch + " " + pkgbase + " " +
           std::string(holonight_packages_domain::memberDecisionName(decision)) + (commit.empty() ? "" : " " + commit));
    queue(std::move(done), next(decide_replies));
  }
  void continueReview(const holonight_packages_domain::BatchRef& batch,
                      Done<holonight_packages_domain::BatchContinueReply> done) override {
    record("Continue " + batch);
    queue(std::move(done), next(continue_replies));
  }
  void startBuilds(const holonight_packages_domain::BatchRef& batch,
                   Done<holonight_packages_domain::BuildResult> done) override {
    record("StartBuilds " + batch);
    queue(std::move(done), next(start_replies));
  }
  void end(const holonight_packages_domain::BatchRef& batch, holonight_packages_domain::BatchEndReason reason,
           Done<holonight_packages_domain::BuildResult> done) override {
    record("End " + batch + " " + std::string(holonight_packages_domain::batchEndReasonName(reason)));
    queue(std::move(done), next(end_replies));
  }
  void skip(const holonight_packages_domain::BatchRef& batch,
            Done<holonight_packages_domain::BuildResult> done) override {
    record("Skip " + batch);
    queue(std::move(done), next(skip_replies));
  }
  void cancel(const holonight_packages_domain::BatchRef& batch,
              Done<holonight_packages_domain::BuildResult> done) override {
    record("Cancel " + batch);
    queue(std::move(done), next(cancel_replies));
  }
  void get(const holonight_packages_domain::BatchRef& batch,
           Done<holonight_packages_domain::BatchGetReply> done) override {
    record("Get " + batch);
    queue(std::move(done), next(get_replies));
  }
  void list(Done<std::vector<holonight_packages_domain::BatchSummary>> done) override {
    record("List");
    queue(std::move(done), next(list_replies));
  }
  void beginInstall(const holonight_packages_domain::BatchRef& batch, const std::vector<std::string>& pkgbases,
                    Done<holonight_packages_domain::BuildBeginInstallReply> done) override {
    record("BeginInstall " + batch + joined(pkgbases));
    queue(std::move(done), next(begin_install_replies));
  }
  void endInstall(const holonight_packages_domain::BatchRef& batch, holonight_packages_domain::BatchInstallEnd end,
                  Done<holonight_packages_domain::BuildResult> done) override {
    record("EndInstall " + batch + " " + std::string(holonight_packages_domain::batchInstallEndName(end)));
    queue(std::move(done), next(end_install_replies));
  }
  void discard(const holonight_packages_domain::BatchRef& batch,
               Done<holonight_packages_domain::BuildResult> done) override {
    record("Discard " + batch);
    queue(std::move(done), next(discard_replies));
  }
  void cleanup(const holonight_packages_domain::BatchRef& batch, Done<std::vector<std::string>> done) override {
    record("GetCleanup " + batch);
    queue(std::move(done), next(cleanup_replies));
  }
  void dismissCleanup(const holonight_packages_domain::BatchRef& batch, Done<void> done) override {
    record("DismissCleanup " + batch);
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
  [[nodiscard]] std::size_t pending() const { return pending_.size(); }
  void emitBatch(const holonight_packages_domain::BatchSummary& batch) const {
    if (events_.batch_changed) {
      events_.batch_changed(batch);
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
  [[nodiscard]] bool hasEvents() const { return static_cast<bool>(events_.batch_changed); }

  std::vector<std::string> calls;
  std::deque<Reply<std::vector<holonight_packages_domain::CandidateSummary>>> candidate_replies;
  std::deque<Reply<holonight_packages_domain::BatchBeginReply>> begin_replies;
  std::deque<Reply<holonight_packages_domain::BuildResult>> plan_replies;
  std::deque<Reply<holonight_packages_domain::BuildResult>> decide_replies;
  std::deque<Reply<holonight_packages_domain::BatchContinueReply>> continue_replies;
  std::deque<Reply<holonight_packages_domain::BuildResult>> start_replies;
  std::deque<Reply<holonight_packages_domain::BuildResult>> end_replies;
  std::deque<Reply<holonight_packages_domain::BuildResult>> skip_replies;
  std::deque<Reply<holonight_packages_domain::BuildResult>> cancel_replies;
  std::deque<Reply<holonight_packages_domain::BatchGetReply>> get_replies;
  std::deque<Reply<std::vector<holonight_packages_domain::BatchSummary>>> list_replies;
  std::deque<Reply<holonight_packages_domain::BuildBeginInstallReply>> begin_install_replies;
  std::deque<Reply<holonight_packages_domain::BuildResult>> end_install_replies;
  std::deque<Reply<holonight_packages_domain::BuildResult>> discard_replies;
  std::deque<Reply<std::vector<std::string>>> cleanup_replies;

 private:
  static std::string joined(const std::vector<std::string>& names) {
    std::string text;
    for (const std::string& name : names) {
      text += " " + name;
    }
    return text;
  }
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
