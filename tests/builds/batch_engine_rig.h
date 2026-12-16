#pragma once

#include "build_engine_rig.h"
#include "fake_batch_ports.h"
#include "holonight_packages_build_runner/batch_engine.h"
#include "holonight_packages_persistence/json_batch_store.h"

#include <QTest>

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace holonight_packages_testing {

// A numeric stand-in for libalpm's vercmp: enough for "1.0-1" against "2".
inline int numericVersionCompare(std::string_view left, std::string_view right) {
  const double first = std::stod(std::string(left));
  const double second = std::stod(std::string(right));
  if (first < second) {
    return -1;
  }
  return first > second ? 1 : 0;
}

// aur-bulk-update DESIGN 10: a BatchEngine over the BuildEngineRig. The batch store is the real JSON store in the
// same temporary home; the checklist and the notification are fakes. Every member is an installed foreign package
// at version 0.9 with a recipe at 1.0 in the fixture AUR.
class BatchEngineRig {
 public:
  BatchEngineRig() {
    build.on_state = [this](const holonight_packages_domain::BuildRecord& record) {
      if (batch_) {
        batch_->onBuildChanged(record);
      }
    };
  }

  holonight_packages_build_runner::BatchEngine& engine() {
    if (!batch_) {
      batch_ = std::make_unique<holonight_packages_build_runner::BatchEngine>(
          holonight_packages_build_runner::BatchEngineOptions{
              .engine = &build.engine(),
              .store = store,
              .candidates = candidates,
              .installed = build.installed,
              .oracle = build.oracle,
              .clock = build.clock,
              .journal = [this](const std::string& line) { journal.push_back(line); },
              .new_id = [this] { return buildIdOf(++next_batch); },
              .aur_enabled = [this] { return build.aur_enabled; },
              .limits = build.limits,
              .compare = numericVersionCompare,
          },
          holonight_packages_build_runner::BatchEngineEvents{
              .changed = [this](const holonight_packages_domain::BatchRecord& record) { changes.push_back(record); },
          });
    }
    return *batch_;
  }

  // A restart: both engines go and come back over the same home; recover() runs in the service order.
  void restart() {
    batch_.reset();
    build.restart();
    build.engine().recover();
    engine().recover();
  }

  // A checklist row with its recipe, its installed package and its built package.
  // `outputs` are the pkgnames of the recipe (the pkgbase when empty); `installed` those installed (the first output
  // when empty).
  void member(const std::string& pkgbase, const std::vector<std::string>& extra = {},
              std::vector<std::string> outputs = {}, std::vector<std::string> installed = {}) {
    if (outputs.empty()) {
      outputs = {pkgbase};
    }
    if (installed.empty()) {
      installed = {outputs.front()};
    }
    for (const std::string& name : outputs) {
      build.aur.add(name, pkgbase);
    }
    build.fixture.commit(pkgbase, {
                                      {"PKGBUILD", GitFixture::pkgbuild(pkgbase, "1.0")},
                                      {".SRCINFO", GitFixture::srcinfo(pkgbase, "1.0", "x86_64", extra, outputs)},
                                  });
    std::vector<BuildEngineRig::Package> made;
    made.reserve(outputs.size());
    for (const std::string& name : outputs) {
      made.push_back(BuildEngineRig::Package{
          .file = name + "-1.0-1-x86_64.pkg.tar.zst",
          .info = {.name = name, .base = pkgbase, .version = "1.0-1", .arch = "x86_64"},
          .content = "package " + name,
      });
    }
    build.packages_of[pkgbase] = std::move(made);
    for (const std::string& name : installed) {
      build.installed->install(name, "0.9-1", false, pkgbase);
    }
    candidates->rows.push_back(holonight_packages_domain::Candidate{
        .pkgbase = pkgbase,
        .pkgnames = installed,
        .installed_version = "0.9-1",
        .aur_version = "1.0-1",
        .disabled = false,
        .reason = holonight_packages_domain::BuildReason::None,
    });
  }

  // begin, then the pre-checks until the batch reviews or ends; returns the batch id.
  std::string planned(const std::vector<std::string>& pkgbases) {
    const auto begun = engine().begin(pkgbases);
    EXPECT_TRUE(begun.result.ok()) << begun.result.text;
    if (!begun.result.ok()) {
      return {};
    }
    plan(begun.batch);
    return begun.batch;
  }

  holonight_packages_build_runner::EngineResult plan(const std::string& batch) {
    std::optional<holonight_packages_build_runner::EngineResult> answer;
    engine().plan(batch, [&answer](const holonight_packages_build_runner::EngineResult& result) { answer = result; });
    EXPECT_TRUE(QTest::qWaitFor([&] { return answer.has_value(); }, 60000));
    return answer.value_or(holonight_packages_build_runner::EngineResult{});
  }

  [[nodiscard]] holonight_packages_domain::BatchRecord record(const std::string& batch) {
    return engine().get(batch).value_or(holonight_packages_domain::BatchRecord{});
  }
  [[nodiscard]] holonight_packages_domain::BatchMember memberOf(const std::string& batch, const std::string& pkgbase) {
    for (const auto& member : record(batch).members) {
      if (member.pkgbase == pkgbase) {
        return member;
      }
    }
    return {};
  }

  // Approve every pending member with its own commit.
  void approveAll(const std::string& batch) {
    for (const auto& member : record(batch).members) {
      if (member.state == holonight_packages_domain::MemberState::Pending) {
        const auto plan = build.engine().reviewPlan(member.build);
        EXPECT_TRUE(engine()
                        .decide(batch, member.pkgbase, holonight_packages_build_runner::BatchDecision::Approve,
                                plan.build ? plan.build->commit : std::string())
                        .ok());
      }
    }
  }

  // Planned, approved, continued: the builds run until the batch leaves building.
  std::string built(const std::vector<std::string>& pkgbases) {
    const std::string batch = planned(pkgbases);
    approveAll(batch);
    EXPECT_TRUE(engine().continueReview(batch).result.ok());
    waitWhile(batch, holonight_packages_domain::BatchState::Building);
    return batch;
  }

  bool waitWhile(const std::string& batch, holonight_packages_domain::BatchState state, int timeout = 30000) {
    return QTest::qWaitFor([&] { return record(batch).state != state; }, timeout);
  }
  bool waitFor(const std::string& batch, holonight_packages_domain::BatchState state, int timeout = 30000) {
    return QTest::qWaitFor([&] { return record(batch).state == state; }, timeout);
  }

  // REQ-F-034: every published change of `batch` that leaves Building, as (ready, dropped) member counts.
  [[nodiscard]] std::vector<std::pair<std::size_t, std::size_t>> phaseEnds(const std::string& batch) const {
    using holonight_packages_domain::BatchState;
    using holonight_packages_domain::MemberState;
    std::vector<std::pair<std::size_t, std::size_t>> ends;
    bool building = false;
    for (const auto& change : changes) {
      if (change.id != batch) {
        continue;
      }
      if (building && change.state != BatchState::Building) {
        std::size_t ready = 0;
        std::size_t dropped = 0;
        for (const auto& member : change.members) {
          ready += member.state == MemberState::Built ? 1 : 0;
          dropped += member.state == MemberState::Failed || member.state == MemberState::Skipped ||
                             member.state == MemberState::Cancelled
                         ? 1
                         : 0;
        }
        ends.emplace_back(ready, dropped);
      }
      building = change.state == BatchState::Building;
    }
    return ends;
  }

  BuildEngineRig build;
  std::shared_ptr<holonight_packages_persistence::JsonBatchStore> store =
      std::make_shared<holonight_packages_persistence::JsonBatchStore>(build.state);
  std::shared_ptr<FakeCandidateSource> candidates = std::make_shared<FakeCandidateSource>();
  std::vector<std::string> journal;
  std::vector<holonight_packages_domain::BatchRecord> changes;
  int next_batch = 900;

 private:
  std::unique_ptr<holonight_packages_build_runner::BatchEngine> batch_;
};

}  // namespace holonight_packages_testing
