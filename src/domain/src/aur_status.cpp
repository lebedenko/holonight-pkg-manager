#include "holonight_packages_domain/aur_status.h"

#include "holonight_packages_domain/aur_status_store.h"

#include <algorithm>
#include <unordered_map>
#include <utility>

namespace holonight_packages_domain {
namespace {

using RecordIndex = std::unordered_map<std::string_view, const AurRecord*>;

// REQ-F-016, REQ-F-017: `order` is compare(aur_version, installed_version).
AurClassification fromOrder(int order) {
  if (order > 0) {
    return AurClassification::AurUpdate;
  }
  return order == 0 ? AurClassification::UpToDate : AurClassification::InstalledNewer;
}

const AurEntry* findEntry(const AurStatus& status, std::string_view name) {
  const auto found = std::ranges::lower_bound(status.entries, name, {}, &AurEntry::name);
  return found != status.entries.end() && found->name == name ? &*found : nullptr;
}

AurEntry foundEntry(const ForeignPackage& package, const AurRecord* record, std::int64_t now,
                    const VersionCompare& compare) {
  AurEntry entry{
      .name = package.name,
      .classification = classify(package.name, package.version, record, compare),
      .installed_version = package.version,
      .aur_version = {},
      .package_base = {},
      .maintainer = std::nullopt,
      .out_of_date = std::nullopt,
      .last_lookup_at = now,
      .last_error = {},
  };
  if (record != nullptr) {
    entry.aur_version = record->version;
    if (record->package_base != record->name) {
      entry.package_base = record->package_base;
    }
    if (record->maintainer.has_value()) {
      entry.maintainer = truncateUtf8(*record->maintainer, kMaxMaintainerBytes);
    }
    entry.out_of_date = record->out_of_date;
  }
  return entry;
}

AurEntry failedEntry(const AurEntry* previous, const ForeignPackage& package, std::string_view error) {
  AurEntry entry = previous != nullptr ? *previous
                                       : AurEntry{
                                             .name = package.name,
                                             .classification = std::nullopt,
                                             .installed_version = package.version,
                                             .aur_version = {},
                                             .package_base = {},
                                             .maintainer = std::nullopt,
                                             .out_of_date = std::nullopt,
                                             .last_lookup_at = 0,
                                             .last_error = {},
                                         };
  entry.last_error = truncateUtf8(error, kMaxErrorBytes);
  return entry;
}

}  // namespace

AurStatusStore::~AurStatusStore() = default;
ForeignPackageSource::~ForeignPackageSource() = default;

bool isDevelopmentName(std::string_view name) {
  return std::ranges::any_of(kDevelopmentSuffixes, [name](std::string_view suffix) {
    return name.size() > suffix.size() && name.ends_with(suffix);
  });
}

std::string truncateUtf8(std::string_view text, std::size_t max_bytes) {
  if (text.size() <= max_bytes) {
    return std::string(text);
  }
  std::size_t end = max_bytes;
  while (end > 0 && (static_cast<unsigned char>(text[end]) & 0xC0U) == 0x80U) {  // text[end] is a continuation byte
    --end;
  }
  return std::string(text.substr(0, end));
}

AurClassification classify(std::string_view installed_name, std::string_view installed_version, const AurRecord* record,
                           const VersionCompare& compare) {
  if (record == nullptr || record->name != installed_name) {
    return AurClassification::NotFound;
  }
  if (isDevelopmentName(installed_name)) {  // REQ-F-015: found, never compared
    return AurClassification::Development;
  }
  return fromOrder(compare(record->version, installed_version));
}

AurStatus applyLookup(const AurStatus& previous, std::span<const ForeignPackage> foreign,
                      std::span<const LookupBatch> batches, std::int64_t now, const VersionCompare& compare) {
  // Each name maps to the batch that carried it, and each successful batch to its records by exact name.
  std::unordered_map<std::string_view, const LookupBatch*> batch_of;
  std::unordered_map<const LookupBatch*, RecordIndex> records_of;
  bool any_success = false;
  for (const LookupBatch& batch : batches) {
    for (const std::string& name : batch.names) {
      batch_of.emplace(name, &batch);
    }
    if (const auto* records = std::get_if<std::vector<AurRecord>>(&batch.outcome)) {
      any_success = true;
      RecordIndex& index = records_of[&batch];
      for (const AurRecord& record : *records) {
        index.emplace(record.name, &record);  // REQ-F-014: by Name, never by PackageBase
      }
    }
  }

  AurStatus next{.link_templates = previous.link_templates, .entries = {}};
  for (const ForeignPackage& package : foreign) {
    const AurEntry* before = findEntry(previous, package.name);
    const auto carried = batch_of.find(package.name);
    if (carried == batch_of.end()) {
      if (before != nullptr) {
        next.entries.push_back(*before);
      }
      continue;
    }
    const LookupBatch& batch = *carried->second;
    if (const auto* error = std::get_if<std::string>(&batch.outcome)) {
      next.entries.push_back(failedEntry(before, package, *error));
      continue;
    }
    const RecordIndex& index = records_of.at(&batch);
    const auto record = index.find(package.name);
    next.entries.push_back(foundEntry(package, record == index.end() ? nullptr : record->second, now, compare));
  }
  if (!any_success) {  // nothing proves an uninstall happened in the AUR's view; keep the entries of removed packages
    for (const AurEntry& entry : previous.entries) {
      if (!std::ranges::binary_search(foreign, entry.name, {}, &ForeignPackage::name)) {
        next.entries.push_back(entry);
      }
    }
  }
  std::ranges::sort(next.entries, {}, &AurEntry::name);
  return next;
}

std::optional<AurStatus> reclassify(const AurStatus& status, std::span<const ForeignPackage> foreign,
                                    const VersionCompare& compare) {
  AurStatus next{.link_templates = status.link_templates, .entries = {}};
  for (const AurEntry& entry : status.entries) {
    const auto installed = std::ranges::lower_bound(foreign, entry.name, {}, &ForeignPackage::name);
    if (installed == foreign.end() || installed->name != entry.name) {
      continue;  // uninstalled: dropped
    }
    AurEntry updated = entry;
    if (installed->version != entry.installed_version) {
      updated.installed_version = installed->version;
      if (entry.classification == AurClassification::AurUpdate || entry.classification == AurClassification::UpToDate ||
          entry.classification == AurClassification::InstalledNewer) {
        updated.classification = fromOrder(compare(entry.aur_version, installed->version));
      }
    }
    next.entries.push_back(std::move(updated));
  }
  if (next == status) {
    return std::nullopt;
  }
  return next;
}

std::map<std::string, std::uint32_t> externalUpdateCounts(const AurStatus& status) {
  const auto updates =
      std::ranges::count(status.entries, std::optional{AurClassification::AurUpdate}, &AurEntry::classification);
  if (updates == 0) {
    return {};
  }
  return {{std::string(kAurSourceId), static_cast<std::uint32_t>(updates)}};
}

}  // namespace holonight_packages_domain
