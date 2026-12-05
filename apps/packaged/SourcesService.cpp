#include "SourcesService.h"

#include "holonight_packages_backends/aur_source.h"

#include <utility>

using holonight_packages_application::SourceCallScheduler;
using holonight_packages_domain::SourceDescriptor;
using holonight_packages_domain::SourceError;
using holonight_packages_domain::SourceErrorCode;

namespace {

SourceError refusal(SourceErrorCode code, std::string message) {
  return {.code = code, .message = std::move(message), .retry_at = {}};
}

SourceError superseded() { return refusal(SourceErrorCode::Superseded, "superseded by a newer call"); }

}  // namespace

SourcesService::SourcesService(SourceRegistry* registry, SourceCallScheduler::TimerFactory make_timer, QObject* parent)
    : QObject(parent),
      registry_(registry),
      scheduler_(std::make_unique<SourceCallScheduler>(std::chrono::steady_clock::now, std::move(make_timer))) {}

SourcesService::~SourcesService() = default;

std::vector<SourceDescriptor> SourcesService::listSources() const { return registry_->descriptors(); }

std::expected<SourcesService::Resolved, SourceError> SourcesService::resolve(const std::string& source_id) const {
  if (source_id == SourceRegistry::kRepositoriesId) {
    return std::unexpected(refusal(SourceErrorCode::LocalSource, "repositories is searched by the application"));
  }
  auto source = registry_->find(source_id);
  if (!source) {
    return std::unexpected(refusal(SourceErrorCode::UnknownSource, "unknown source: " + source_id));
  }
  SourceDescriptor descriptor = source->descriptor();
  if (!descriptor.available) {
    // REQ-F-030: the AUR's own opt-out is Disabled; any other reason (no cache directory) is Unavailable.
    const bool disabled = descriptor.unavailable_reason == holonight_packages_aur::kAurDisabledReason;
    return std::unexpected(
        refusal(disabled ? SourceErrorCode::Disabled : SourceErrorCode::Unavailable, descriptor.unavailable_reason));
  }
  return Resolved{.source = std::move(source), .descriptor = std::move(descriptor)};
}

void SourcesService::search(const std::string& source, const QString& query, SearchSink sink) {
  auto resolved = resolve(source);
  if (!resolved) {
    sink(std::unexpected(std::move(resolved.error())));
    return;
  }
  const auto policy = resolved->source->interactivePolicy();
  const QString trimmed = query.trimmed();
  if (std::cmp_less(trimmed.size(), policy.min_query_length)) {
    sink(std::unexpected(refusal(SourceErrorCode::InvalidArgument,
                                 "query shorter than " + std::to_string(policy.min_query_length) + " characters")));
    return;
  }
  auto shared_sink = std::make_shared<SearchSink>(std::move(sink));
  scheduler_->submit(
      source, SourceCallScheduler::Kind::Search, resolved->descriptor.remote, policy.min_spacing,
      [this, remote = resolved->source, text = trimmed.toStdString(),
       shared_sink](holonight_packages_application::TransportAdmission admission) {
        remote->search(
            text, this,
            [shared_sink](holonight_packages_application::SearchOutcome outcome) {
              (*shared_sink)(std::move(outcome));
            },
            std::move(admission));
      },
      [shared_sink] { (*shared_sink)(std::unexpected(superseded())); });
}

void SourcesService::details(const std::string& source, const std::string& record_id, DetailsSink sink) {
  auto resolved = resolve(source);
  if (!resolved) {
    sink(std::unexpected(std::move(resolved.error())));
    return;
  }
  if (!resolved->descriptor.has_details) {
    sink(std::unexpected(refusal(SourceErrorCode::NoDetails, resolved->descriptor.label + " has no details")));
    return;
  }
  auto shared_sink = std::make_shared<DetailsSink>(std::move(sink));
  scheduler_->submit(
      source, SourceCallScheduler::Kind::Details, resolved->descriptor.remote,
      resolved->source->interactivePolicy().min_spacing,
      [this, remote = resolved->source, record_id,
       shared_sink](holonight_packages_application::TransportAdmission admission) {
        remote->details(
            record_id, this,
            [shared_sink](holonight_packages_application::DetailsOutcome outcome) {
              (*shared_sink)(std::move(outcome));
            },
            std::move(admission));
      },
      [shared_sink] { (*shared_sink)(std::unexpected(superseded())); });
}
