#pragma once

// aur-bulk-update (DESIGN 10): holonight-packaged with the Batches interface on a private bus. The batch engine runs
// beside the BuildEngine on the "build" thread over the engine rig; the checklist comes from the production
// AurStatusCandidates over an aur-status.json that the test writes, the notification goes to a fake sink.
#include "AurStatusCandidates.h"
#include "BatchesProtocol.h"
#include "batch_engine_rig.h"
#include "holonight_packages_persistence/json_aur_status_store.h"
#include "holonight_packages_persistence/json_batch_store.h"
#include "packaged_builds_rig.h"

#include <QDBusUnixFileDescriptor>

#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace holonight_packages_testing {

inline const QString kRigBatches = QStringLiteral("org.holonight.Packages1.Batches");

class PackagedBatchesDbusTest : public PackagedBuildsDbusTest {
 protected:
  // The service with the Builds and Batches interfaces; `with_host` false: no cache or state directory.
  void batchService(bool with_host = true) {
    saveStatus();
    batch_options_ = BatchHostOptions{
        .store = batch_store_,
        .candidates = std::make_shared<AurStatusCandidates>(status_store_, engine_.installed, engine_.store),
        .compare = numericVersionCompare,
        .journal =
            [this](const std::string& line) {
              const std::scoped_lock lock(journal_mutex_);
              journal_.push_back(line);
            },
        .new_id = {},
    };
    buildService(with_host);
  }

  // An installed AUR package at 0.9 with an update to 1.0: its recipe, its built package and its aur-status entry.
  void member(const std::string& pkgbase, const std::vector<std::string>& extra = {},
              std::vector<std::string> outputs = {}, std::vector<std::string> installed = {}) {
    if (outputs.empty()) {
      outputs = {pkgbase};
    }
    if (installed.empty()) {
      installed = {outputs.front()};
    }
    for (const std::string& name : outputs) {
      engine_.aur.add(name, pkgbase);
    }
    engine_.fixture.commit(pkgbase, {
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
    engine_.packages_of[pkgbase] = std::move(made);
    for (const std::string& name : installed) {
      engine_.installed->install(name, "0.9-1", false, pkgbase);
      entries_[name] = holonight_packages_domain::AurEntry{
          .name = name,
          .classification = holonight_packages_domain::AurClassification::AurUpdate,
          .installed_version = "0.9-1",
          .aur_version = "1.0-1",
          .package_base = name == pkgbase ? std::string() : pkgbase,
          .maintainer = std::string("someone"),
          .out_of_date = std::nullopt,
          .last_lookup_at = 1,
          .last_error = {},
      };
    }
  }

  // An installed development package that Phase 4a classified as such.
  void developmentPackage(const std::string& name) {
    engine_.installed->install(name, "r1.abc-1");
    entries_[name] = holonight_packages_domain::AurEntry{
        .name = name,
        .classification = holonight_packages_domain::AurClassification::Development,
        .installed_version = "r1.abc-1",
        .aur_version = "r2.def-1",
        .package_base = {},
        .maintainer = std::string("someone"),
        .out_of_date = std::nullopt,
        .last_lookup_at = 1,
        .last_error = {},
    };
  }

  void saveStatus() {
    holonight_packages_domain::AurStatus status;
    for (const auto& [name, entry] : entries_) {
      status.entries.push_back(entry);
    }
    ASSERT_TRUE(status_store_->save(status).has_value());
  }

  std::vector<holonight_packages_domain::CandidateSummary> candidates() {
    const QDBusMessage reply = call(kRigBatches, QStringLiteral("ListCandidates"));
    auto rows = batches_wire::candidatesFromArguments(reply.arguments());
    EXPECT_TRUE(rows.has_value()) << reply.errorMessage().toStdString();
    return rows.value_or(std::vector<holonight_packages_domain::CandidateSummary>{});
  }

  batches_wire::BeginData begin(const QStringList& pkgbases) {
    const QDBusMessage reply = call(kRigBatches, QStringLiteral("Begin"), {pkgbases});
    EXPECT_EQ(reply.type(), QDBusMessage::ReplyMessage) << reply.errorMessage().toStdString();
    return batches_wire::beginFromArguments(reply.arguments()).value_or(batches_wire::BeginData{});
  }

  holonight_packages_domain::BuildResult batchResult(const QString& method, const QVariantList& args) {
    const QDBusMessage reply = call(kRigBatches, method, args);
    EXPECT_EQ(reply.type(), QDBusMessage::ReplyMessage) << reply.errorMessage().toStdString();
    return builds_wire::resultFromArguments(reply.arguments()).value_or(holonight_packages_domain::BuildResult{});
  }

  holonight_packages_domain::BatchSummary get(const std::string& batch) {
    const QDBusMessage reply = call(kRigBatches, QStringLiteral("Get"), {QString::fromStdString(batch)});
    return batches_wire::getFromArguments(reply.arguments()).value_or(batches_wire::GetData{}).batch;
  }

  std::vector<holonight_packages_domain::BatchSummary> batchList() {
    const QDBusMessage reply = call(kRigBatches, QStringLiteral("List"));
    return batches_wire::listFromArguments(reply.arguments())
        .value_or(std::vector<holonight_packages_domain::BatchSummary>{});
  }

  holonight_packages_domain::MemberSummary memberOf(const std::string& batch, const std::string& pkgbase) {
    for (auto& member : get(batch).members) {
      if (member.pkgbase == pkgbase) {
        return member;
      }
    }
    return {};
  }

  bool waitForBatch(const std::string& batch, holonight_packages_domain::BatchState state, int timeout = 30000) {
    return QTest::qWaitFor([&] { return get(batch).state == state; }, timeout);
  }
  bool waitWhileBatch(const std::string& batch, holonight_packages_domain::BatchState state, int timeout = 30000) {
    return QTest::qWaitFor([&] { return get(batch).state != state; }, timeout);
  }

  // Begin and Plan over the bus; waits until the pre-checks end.
  std::string planned(const QStringList& pkgbases) {
    const auto begun = begin(pkgbases);
    EXPECT_TRUE(begun.result.ok()) << begun.result.text;
    EXPECT_TRUE(batchResult(QStringLiteral("Plan"), {QString::fromStdString(begun.batch)}).ok());
    EXPECT_TRUE(QTest::qWaitFor(
        [&] {
          const auto state = get(begun.batch).state;
          return state == holonight_packages_domain::BatchState::Reviewing ||
                 state == holonight_packages_domain::BatchState::Ended;
        },
        60000));
    return begun.batch;
  }

  // The commit of a member, from Builds.GetReviewPlan of its build.
  QString commitOf(const std::string& batch, const std::string& pkgbase) {
    const QDBusMessage reply =
        call(kRigBuilds, QStringLiteral("GetReviewPlan"), {QString::fromStdString(memberOf(batch, pkgbase).build)});
    const auto plan = builds_wire::planFromArguments(reply.arguments());
    return plan ? QString::fromStdString(plan->summary.commit) : QString();
  }

  holonight_packages_domain::BuildResult decide(const std::string& batch, const std::string& pkgbase,
                                                const QString& decision) {
    return batchResult(QStringLiteral("Decide"), {
                                                     QString::fromStdString(batch),
                                                     QString::fromStdString(pkgbase),
                                                     decision,
                                                     decision == u"approve" ? commitOf(batch, pkgbase) : QString(),
                                                 });
  }

  void approveAll(const std::string& batch) {
    for (const auto& member : get(batch).members) {
      if (member.state == holonight_packages_domain::MemberState::Pending) {
        EXPECT_TRUE(decide(batch, member.pkgbase, QStringLiteral("approve")).ok());
      }
    }
  }

  batches_wire::ContinueData continueReview(const std::string& batch) {
    const QDBusMessage reply = call(kRigBatches, QStringLiteral("Continue"), {QString::fromStdString(batch)});
    return batches_wire::continueFromArguments(reply.arguments()).value_or(batches_wire::ContinueData{});
  }

  // Planned, approved and continued; waits until the builds end.
  std::string built(const QStringList& pkgbases) {
    const std::string batch = planned(pkgbases);
    approveAll(batch);
    EXPECT_TRUE(continueReview(batch).result.ok());
    EXPECT_TRUE(waitWhileBatch(batch, holonight_packages_domain::BatchState::Building));
    return batch;
  }

  [[nodiscard]] std::vector<std::string> journal() {
    const std::scoped_lock lock(journal_mutex_);
    return journal_;
  }

  std::shared_ptr<holonight_packages_persistence::JsonBatchStore> batch_store_ =
      std::make_shared<holonight_packages_persistence::JsonBatchStore>(engine_.state);
  std::shared_ptr<holonight_packages_persistence::JsonAurStatusStore> status_store_ =
      std::make_shared<holonight_packages_persistence::JsonAurStatusStore>(engine_.cache / "aur-status.json");
  std::map<std::string, holonight_packages_domain::AurEntry> entries_;
  std::mutex journal_mutex_;
  std::vector<std::string> journal_;
};

}  // namespace holonight_packages_testing
