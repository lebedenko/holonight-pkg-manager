#include "holonight_packages_backends/aur_source.h"

#include <QByteArray>
#include <QMetaObject>
#include <QPointer>

#include <chrono>
#include <cstdint>
#include <format>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace holonight_packages_aur {

using holonight_packages_application::DetailsOutcome;
using holonight_packages_application::InteractivePolicy;
using holonight_packages_application::SearchOutcome;
using holonight_packages_domain::AurLinkTemplate;
using holonight_packages_domain::ExternalDetails;
using holonight_packages_domain::ExternalRecord;
using holonight_packages_domain::ExternalSearchResult;
using holonight_packages_domain::RecordExtra;
using holonight_packages_domain::RecordLink;
using holonight_packages_domain::RecordStatus;
using holonight_packages_domain::SourceDescriptor;
using holonight_packages_domain::SourceError;
using holonight_packages_domain::SourceErrorCode;
using holonight_packages_domain::SourceTrust;

namespace {

std::string percentEncoded(const std::string& text) {
  return QByteArray::fromStdString(text).toPercentEncoding().toStdString();
}

void replaceAll(std::string& text, std::string_view placeholder, const std::string& value) {
  for (auto position = text.find(placeholder); position != std::string::npos;
       position = text.find(placeholder, position + value.size())) {
    text.replace(position, placeholder.size(), value);
  }
}

std::string isoDate(std::int64_t unix_seconds) {
  return std::format("{:%F}", std::chrono::sys_seconds{std::chrono::seconds{unix_seconds}});
}

std::string joined(const std::vector<std::string>& items) {
  std::string text;
  for (const std::string& item : items) {
    text += (text.empty() ? "" : ", ") + item;
  }
  return text;
}

SourceError disabledError() {
  return {.code = SourceErrorCode::Disabled, .message = std::string(kAurDisabledReason), .retry_at = {}};
}

SourceError noCacheError() {
  return {.code = SourceErrorCode::Unavailable, .message = std::string(kAurNoCacheReason), .retry_at = {}};
}

// `done` runs later on the thread of `reply_context`, never from inside the call (REQ-F-002); dropped when the
// context is gone.
template <typename Outcome>
void post(QObject* reply_context, std::function<void(Outcome)> done, Outcome outcome) {
  QMetaObject::invokeMethod(
      reply_context, [done = std::move(done), outcome = std::move(outcome)] mutable { done(std::move(outcome)); },
      Qt::QueuedConnection);
}

template <typename Call>
void postToReceiver(QObject* relay, QPointer<QObject> receiver, Call call) {
  QMetaObject::invokeMethod(
      relay,
      [receiver = std::move(receiver), call = std::move(call)] mutable {
        if (receiver) {
          call();
        }
      },
      Qt::QueuedConnection);
}

}  // namespace

std::vector<AurLinkTemplate> aurLinkTemplates() {
  return {
      {.label = "View on AUR", .url = "https://aur.archlinux.org/packages/{name}"},
      {.label = "View PKGBUILD", .url = "https://aur.archlinux.org/cgit/aur.git/tree/PKGBUILD?h={base}"},
  };
}

SourceDescriptor aurDescriptor(bool has_cache_directory, bool enabled) {
  const bool available = has_cache_directory && enabled;
  std::string reason;
  if (!has_cache_directory) {
    reason = kAurNoCacheReason;
  } else if (!enabled) {
    reason = kAurDisabledReason;
  }
  return {
      .id = std::string(holonight_packages_domain::kAurSourceId),
      .label = std::string(kAurLabel),
      .available = available,
      .unavailable_reason = std::move(reason),
      .trust = SourceTrust::Community,
      .remote = true,
      .has_details = true,
      .can_install = available,  // aur-build-workflow D-21: built and installed through the Builds interface
      .trust_notice = std::string(kAurTrustNotice),
      .updates_note = std::string(kAurUpdatesNote),
      .install_note = std::string(kAurInstallNote),
  };
}

ExternalRecord toExternalRecord(const AurPackage& package) {
  const std::string name = percentEncoded(package.name);
  const std::string base = percentEncoded(package.package_base.empty() ? package.name : package.package_base);
  std::vector<RecordLink> links;
  for (const AurLinkTemplate& link : aurLinkTemplates()) {
    std::string url = link.url;
    replaceAll(url, "{name}", name);
    replaceAll(url, "{base}", base);
    links.push_back({.label = link.label, .url = std::move(url)});
  }
  return {
      .name = package.name,
      .id = package.name,
      .version = package.version,
      .description = package.description.value_or(std::string{}),
      .status = RecordStatus::Available,
      .out_of_date = package.out_of_date.has_value(),
      .orphan = !package.maintainer.has_value(),
      .installed = false,  // OQ-A5: the GUI marks installed rows from its own list
      .trust = SourceTrust::Community,
      .rank = package.popularity.value_or(0.0),
      .links = std::move(links),
  };
}

// The extras builder (DESIGN 5.4 "Extras", policy S-004): the only place these labels exist.
std::vector<RecordExtra> aurExtras(const AurPackage& package) {
  std::vector<RecordExtra> extras;
  const auto add = [&extras](const char* key, const char* label, std::string value) {
    extras.push_back({.key = key, .label = label, .value = std::move(value)});
  };
  add("maintainer", "Maintainer", package.maintainer.value_or("Orphan"));
  if (package.num_votes) {
    add("votes", "Votes", std::to_string(*package.num_votes));
  }
  if (package.popularity) {
    add("popularity", "Popularity", std::format("{:.2f}", *package.popularity));
  }
  if (package.first_submitted) {
    add("first_submitted", "First submitted", isoDate(*package.first_submitted));
  }
  if (package.last_modified) {
    add("last_modified", "Last modified", isoDate(*package.last_modified));
  }
  if (package.out_of_date) {
    add("out_of_date", "Out of date", isoDate(*package.out_of_date));
  }
  if (package.upstream_url && !package.upstream_url->empty()) {
    add("upstream_url", "Upstream URL", *package.upstream_url);
  }
  const auto addList = [&add](const char* key, const char* label, const std::vector<std::string>& items) {
    if (!items.empty()) {
      add(key, label, joined(items));
    }
  };
  addList("licenses", "Licences", package.licenses);
  addList("depends", "Depends", package.depends);
  addList("makedepends", "Make dependencies", package.make_depends);
  addList("optdepends", "Optional dependencies", package.opt_depends);
  if (!package.package_base.empty() && package.package_base != package.name) {
    add("package_base", "Package base", package.package_base);
  }
  return extras;
}

SourceError toSourceError(const AurRequestFailure& failure) {
  using Kind = AurRequestFailure::Kind;
  const SourceErrorCode code = [&failure] {
    switch (failure.kind) {
      case Kind::Disabled:
        return SourceErrorCode::Disabled;
      case Kind::OverrideRejected:
        return SourceErrorCode::Unavailable;
      case Kind::RateLimited:
        return SourceErrorCode::RateLimited;
      case Kind::Network:
        return SourceErrorCode::Network;
      case Kind::BadResponse:
        return SourceErrorCode::BadResponse;
      case Kind::Remote:
        return SourceErrorCode::Remote;
    }
    return SourceErrorCode::Network;
  }();
  return {.code = code, .message = failure.text, .retry_at = failure.retry_at};
}

AurEngine::AurEngine(AurEngineOptions options, QObject* parent)
    : QObject(parent),
      enabled_(options.lookup.enabled),
      client_(new AurClient(
          [&options] {
            options.client.enabled = options.lookup.enabled;
            return std::move(options.client);
          }(),
          this)),
      runner_(std::move(options.lookup)) {}

AurEngine::~AurEngine() = default;

bool AurEngine::enabled() const { return !enabled_ || enabled_(); }

void AurEngine::runLookup() {
  if (lookup_running_) {
    lookup_pending_ = true;  // one follow-up, never a queue (DESIGN 6.1)
    return;
  }
  lookup_running_ = true;
  runner_.run(*client_, [this](LookupReport report) {
    // Leave the runner's call stack before a follow-up starts.
    QMetaObject::invokeMethod(
        this,
        [this, report = std::move(report)] {
          lookup_running_ = false;
          emit lookupFinished(report);
          if (std::exchange(reevaluate_pending_, false)) {
            reevaluate();  // a local change during the lookup (D-17)
          }
          if (std::exchange(lookup_pending_, false)) {
            runLookup();
          }
        },
        Qt::QueuedConnection);
  });
}

void AurEngine::loadStored() { emit storedLoaded(runner_.loadStored()); }

void AurEngine::reevaluate() {
  if (lookup_running_) {
    reevaluate_pending_ = true;  // the lookup saves its own result first; one reevaluation follows
    return;
  }
  if (auto report = runner_.reevaluate()) {
    emit reevaluated(*report);
  }
}

void AurEngine::search(const std::string& query, std::function<void(SearchOutcome)> done,
                       TransportAdmission admission) {
  client_->search(
      query,
      [this, done = std::move(done)](AurResult result) {
        if (!enabled()) {
          done(std::unexpected(disabledError()));
          return;
        }
        if (!result) {
          done(std::unexpected(toSourceError(result.error())));
          return;
        }
        ExternalSearchResult found{.records = {}, .dropped = result->dropped};
        found.records.reserve(result->packages.size());
        for (const AurPackage& package : result->packages) {
          found.records.push_back(toExternalRecord(package));
        }
        holonight_packages_domain::sortRecordsByRank(found.records);
        done(std::move(found));
      },
      std::move(admission));
}

void AurEngine::details(const std::string& record_id, std::function<void(DetailsOutcome)> done,
                        TransportAdmission admission) {
  client_->info(
      record_id,
      [this, record_id, done = std::move(done)](AurResult result) {
        if (!enabled()) {
          done(std::unexpected(disabledError()));
          return;
        }
        if (!result) {
          done(std::unexpected(toSourceError(result.error())));
          return;
        }
        for (const AurPackage& package : result->packages) {
          if (package.name == record_id) {
            done(ExternalDetails{.record = toExternalRecord(package), .extras = aurExtras(package)});
            return;
          }
        }
        done(std::unexpected(SourceError{
            .code = SourceErrorCode::NotFound,
            .message = "no AUR package named " + record_id,
            .retry_at = {},
        }));
      },
      std::move(admission));
}

struct InfoRequest {
  std::vector<std::vector<std::string>> batches;
  std::size_t next = 0;
  std::vector<AurPackage> packages;
  std::function<void(AurEngine::InfoOutcome)> done;
};

void AurEngine::lookupInfo(std::vector<std::string> names, std::function<void(InfoOutcome)> done) {
  auto request = std::make_shared<InfoRequest>();
  request->batches = AurLookupRunner::batches(names);
  request->done = std::move(done);
  nextInfoBatch(request);
}

void AurEngine::nextInfoBatch(const std::shared_ptr<InfoRequest>& request) {
  if (!enabled()) {
    request->done(std::unexpected(disabledError().message));
    return;
  }
  if (request->next == request->batches.size()) {
    request->done(std::move(request->packages));
    return;
  }
  std::vector<std::string> batch = request->batches[request->next++];
  client_->multiinfo(std::move(batch), [this, request](AurResult result) {
    if (!result) {
      request->done(std::unexpected(result.error().text));
      return;
    }
    for (AurPackage& package : result->packages) {
      request->packages.push_back(std::move(package));
    }
    nextInfoBatch(request);
  });
}

AurSource::AurSource(AurEngine* engine, std::function<bool()> enabled, QObject* relay,
                     std::function<bool()> live_enabled)
    : engine_(engine), relay_(relay), live_enabled_(std::move(live_enabled)), enabled_(std::move(enabled)) {}

SourceDescriptor AurSource::descriptor() const { return aurDescriptor(!engine_.isNull(), enabled_()); }

InteractivePolicy AurSource::interactivePolicy() const {
  return {.min_spacing = kAurMinSpacing, .min_query_length = kAurMinQueryLength};
}

template <typename Outcome, typename Call>
void AurSource::request(std::string argument, QObject* reply_context, std::function<void(Outcome)> done,
                        TransportAdmission admission, Call call) {
  if (!engine_ || !relay_ || (live_enabled_ ? !live_enabled_() : !enabled_())) {
    const auto error = engine_ && relay_ ? disabledError() : noCacheError();
    if (admission) {
      admission(std::nullopt);
    }
    post<Outcome>(reply_context, std::move(done), std::unexpected(error));
    return;
  }

  // The relay stays alive until the worker has joined. Only its thread inspects the receiver.
  QObject* relay = relay_.data();
  const QPointer<QObject> receiver(reply_context);
  QMetaObject::invokeMethod(
      engine_.data(),
      [engine = engine_.data(), relay, receiver, enabled = live_enabled_, argument = std::move(argument),
       done = std::move(done), admission = std::move(admission), call] mutable {
        (engine->*call)(
            argument,
            [relay, receiver, enabled = std::move(enabled), done = std::move(done)](Outcome outcome) mutable {
              postToReceiver(
                  relay, receiver,
                  [enabled = std::move(enabled), done = std::move(done), outcome = std::move(outcome)] mutable {
                    done(enabled && !enabled() ? Outcome(std::unexpected(disabledError())) : std::move(outcome));
                  });
            },
            [relay, receiver, admission = std::move(admission)](auto started) mutable {
              if (admission) {
                postToReceiver(relay, receiver, [admission = std::move(admission), started] { admission(started); });
              }
            });
      },
      Qt::QueuedConnection);
}

void AurSource::search(std::string query, QObject* reply_context, std::function<void(SearchOutcome)> done,
                       TransportAdmission admission) {
  request(std::move(query), reply_context, std::move(done), std::move(admission), &AurEngine::search);
}

void AurSource::details(std::string record_id, QObject* reply_context, std::function<void(DetailsOutcome)> done,
                        TransportAdmission admission) {
  request(std::move(record_id), reply_context, std::move(done), std::move(admission), &AurEngine::details);
}

}  // namespace holonight_packages_aur
