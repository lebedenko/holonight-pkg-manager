#include "holonight_packages_backends/aur_lookup.h"

#include "holonight_packages_backends/aur_client.h"
#include "holonight_packages_backends/aur_source.h"

#include <algorithm>
#include <cstddef>
#include <memory>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace holonight_packages_aur {

using holonight_packages_domain::AurFileState;
using holonight_packages_domain::AurRecord;
using holonight_packages_domain::AurStatus;
using holonight_packages_domain::ForeignPackage;
using holonight_packages_domain::LookupBatch;

namespace {

constexpr std::size_t kUrlMarginBytes = 256;
constexpr std::size_t kArgumentBytes = std::string_view("&arg%5B%5D=").size();

std::size_t encodedBytes(const std::string& name) {
  return static_cast<std::size_t>(QByteArray::fromStdString(name).toPercentEncoding().size());
}

LookupReport disabledReport() { return {.external_updates = {}, .wrote = false, .detail = "AUR is disabled"}; }

}  // namespace

struct AurLookupRunner::Run {
  AurClient* client = nullptr;
  std::function<void(LookupReport)> done;
  std::vector<ForeignPackage> foreign;
  AurStatus previous;
  bool previous_valid = false;
  std::vector<LookupBatch> batches;  // names filled up front; outcomes as the replies arrive
  std::size_t next = 0;
  std::size_t failed = 0;
};

AurLookupRunner::AurLookupRunner(AurLookupOptions options) : options_(std::move(options)) {}

std::vector<std::vector<std::string>> AurLookupRunner::batches(std::span<const std::string> names) {
  const std::size_t base_bytes = kAurRpcBase.size() + std::string_view("info?").size();
  const std::size_t limit = kAurMaxUrlBytes - kUrlMarginBytes;
  std::vector<std::vector<std::string>> result;
  std::size_t bytes = base_bytes;
  for (const std::string& name : names) {
    const std::size_t added = kArgumentBytes + encodedBytes(name);
    if (result.empty() || result.back().size() >= kAurMaxNamesPerRequest || bytes + added > limit) {
      result.emplace_back();
      bytes = base_bytes;
    }
    result.back().push_back(name);
    bytes += added;
  }
  return result;
}

void AurLookupRunner::run(AurClient& client, std::function<void(LookupReport)> done) {
  if (!options_.enabled()) {  // REQ-F-030, REQ-F-031: no request and no write
    done(disabledReport());
    return;
  }
  auto foreign = options_.foreign->listForeign();
  if (!foreign) {
    LookupReport report = loadStored();
    report.detail = "cannot list foreign packages: " + foreign.error().message;
    done(std::move(report));
    return;
  }
  auto state = std::make_shared<Run>();
  state->client = &client;
  state->done = std::move(done);
  state->foreign = std::move(*foreign);
  if (state->foreign.size() > holonight_packages_domain::kMaxStatusEntries) {
    state->foreign.resize(holonight_packages_domain::kMaxStatusEntries);  // the rest is not looked up (DESIGN 5.5)
  }
  if (auto loaded = options_.store->load(); loaded && loaded->state == AurFileState::Valid) {
    state->previous = std::move(*loaded->status);
    state->previous_valid = true;
  }
  std::vector<std::string> names;
  names.reserve(state->foreign.size());
  for (const ForeignPackage& package : state->foreign) {
    names.push_back(package.name);
  }
  for (auto& batch : batches(names)) {
    state->batches.push_back(LookupBatch{.names = std::move(batch), .outcome = std::string{}});
  }
  sendNext(state);
}

void AurLookupRunner::sendNext(const std::shared_ptr<Run>& run) {
  if (run->next == run->batches.size()) {
    finish(run);
    return;
  }
  if (!options_.enabled()) {  // disabled while the lookup ran: stop without a write
    run->done(disabledReport());
    return;
  }
  const std::size_t index = run->next++;
  run->client->multiinfo(run->batches[index].names, [this, run, index](AurResult result) {
    LookupBatch& batch = run->batches[index];
    if (result) {
      std::vector<AurRecord> records;
      records.reserve(result->packages.size());
      for (const AurPackage& package : result->packages) {
        records.push_back(toAurRecord(package));
      }
      batch.outcome = std::move(records);
      sendNext(run);
      return;
    }
    ++run->failed;
    batch.outcome = result.error().text;
    if (result.error().kind == AurRequestFailure::Kind::RateLimited ||
        result.error().kind == AurRequestFailure::Kind::OverrideRejected) {
      // The remaining batches fail with the same text, without a request (DESIGN 5.5).
      for (std::size_t rest = run->next; rest < run->batches.size(); ++rest) {
        run->batches[rest].outcome = result.error().text;
        ++run->failed;
      }
      run->next = run->batches.size();
    }
    sendNext(run);
  });
}

void AurLookupRunner::finish(const std::shared_ptr<Run>& run) {
  if (!options_.enabled()) {
    run->done(disabledReport());
    return;
  }
  AurStatus next = run->foreign.empty()
                       ? AurStatus{}  // REQ-F-021: nothing installed, nothing to keep
                       : holonight_packages_domain::applyLookup(run->previous, run->foreign, run->batches,
                                                                options_.now(), options_.compare);
  next.link_templates = aurLinkTemplates();
  LookupReport report{
      .external_updates = holonight_packages_domain::externalUpdateCounts(next),
      .wrote = false,
      .detail = std::to_string(run->foreign.size()) + " foreign packages, " + std::to_string(run->batches.size()) +
                " requests, " + std::to_string(run->failed) + " failed",
  };
  if (!options_.enabled()) {
    run->done(disabledReport());
    return;
  }
  // A repeated outage with the same text leaves the file alone (DESIGN 4.2).
  if (!run->previous_valid || next != run->previous) {
    if (auto saved = options_.store->save(next); saved) {
      report.wrote = true;
    } else {
      report.external_updates = loadStored().external_updates;
      report.detail += "; cannot save: " + saved.error().message;
    }
  }
  if (!options_.enabled()) {
    report.external_updates.clear();
  }
  run->done(std::move(report));
}

std::optional<LookupReport> AurLookupRunner::reevaluate() {
  if (!options_.enabled()) {  // REQ-F-054: no reclassification and no write while disabled
    return std::nullopt;
  }
  const auto foreign = options_.foreign->listForeign();
  if (!foreign) {
    return std::nullopt;
  }
  const auto loaded = options_.store->load();
  if (!loaded || loaded->state != AurFileState::Valid) {
    return std::nullopt;  // nothing stored to reclassify; the next lookup creates the file
  }
  auto next = holonight_packages_domain::reclassify(*loaded->status, *foreign, options_.compare);
  if (!next) {
    return std::nullopt;  // unchanged: the file is not rewritten (REQ-F-031)
  }
  LookupReport report{
      .external_updates = holonight_packages_domain::externalUpdateCounts(*next),
      .wrote = false,
      .detail = "reclassified after a local package change",
  };
  if (!options_.enabled()) {
    return disabledReport();
  }
  if (auto saved = options_.store->save(*next); saved) {
    report.wrote = true;
  } else {
    report.external_updates = loadStored().external_updates;
    report.detail += "; cannot save: " + saved.error().message;
  }
  if (!options_.enabled()) {
    report.external_updates.clear();
  }
  return report;
}

LookupReport AurLookupRunner::loadStored() const {
  if (!options_.enabled()) {
    return disabledReport();
  }
  const auto loaded = options_.store->load();
  if (!loaded || loaded->state != AurFileState::Valid) {
    return {.external_updates = {}, .wrote = false, .detail = "no stored AUR status"};
  }
  return {
      .external_updates = holonight_packages_domain::externalUpdateCounts(*loaded->status),
      .wrote = false,
      .detail = "stored AUR status",
  };
}

}  // namespace holonight_packages_aur
