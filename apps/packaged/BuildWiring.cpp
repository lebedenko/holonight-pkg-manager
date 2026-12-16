#include "BuildWiring.h"

#include "AurService.h"
#include "AurStatusCandidates.h"
#include "BuildJournal.h"
#include "DBusUserUnitManager.h"
#include "SourceSettings.h"
#include "UpdateStatusService.h"
#include "holonight_packages_application/update_check_runtime.h"
#include "holonight_packages_backends/aur_client.h"
#include "holonight_packages_build/git_commands.h"
#include "holonight_packages_build_runner/qt_process_runner.h"
#include "holonight_packages_build_runner/sandbox_probe.h"
#include "holonight_packages_persistence/artifact_store.h"
#include "holonight_packages_persistence/json_aur_status_store.h"
#include "holonight_packages_persistence/json_batch_store.h"
#include "holonight_packages_persistence/json_build_store.h"
#include "holonight_packages_persistence/state_locations.h"

#include <QRandomGenerator>
#include <QTimer>
#include <QtLogging>

#include <chrono>
#include <format>
#include <optional>
#include <thread>
#include <utility>
#include <vector>

namespace {

using holonight_packages_build_runner::BuildEngineOptions;

constexpr std::chrono::hours kSweepInterval{6};  // REQ-F-043: expired artifacts go without a restart

std::string randomHex(std::size_t words) {
  std::vector<quint32> values(words);
  QRandomGenerator::system()->fillRange(values.data(), static_cast<qsizetype>(values.size()));
  std::string text;
  text.reserve(words * 8);
  for (const quint32 value : values) {
    text += std::format("{:08x}", value);
  }
  return text;
}

// The environment of the systemd-run client: what it needs to reach the user manager, nothing else (DESIGN 5.4).
holonight_packages_build_runner::SandboxClient sandboxClient(const holonight_packages_backends::EnvLookup& env) {
  holonight_packages_build_runner::SandboxClient client;
  for (const char* name : {"PATH", "XDG_RUNTIME_DIR", "DBUS_SESSION_BUS_ADDRESS"}) {
    if (const auto value = env(name); value && !value->empty()) {
      client.environment.push_back(std::string(name) + "=" + *value);
    }
  }
  return client;
}

// The git base: production, or the directory of the Phase 4a test-only override (a file:// fixture holds
// <pkgbase>.git next to info.json). nullopt when the override was rejected.
std::optional<std::string> gitBase(const holonight_packages_backends::EnvLookup& env) {
  const auto base = holonight_packages_aur::resolveAurBase(env);
  if (!base.rejection.empty()) {
    return std::nullopt;
  }
  if (base.url.toString().toStdString() == holonight_packages_aur::kAurRpcBase) {
    return std::string(holonight_packages_build::kProductionAurBase);
  }
  return base.url.toString().toStdString();
}

}  // namespace

BuildsInterface::BuildsInterface(QObject* exported, const ConnectionGetter& connection, std::unique_ptr<BuildHost> host,
                                 LogTokenBucket bucket)
    : host_(std::move(host)) {
  service_ = std::make_unique<BuildsService>(host_.get(), BuildsService::Signals{}, std::move(bucket));
  // NOLINTNEXTLINE(cppcoreguidelines-owning-memory): owned by the exported object, as every adaptor
  adaptor_ =
      new BuildsAdaptor(exported, service_.get(), connection, QString::fromLatin1(UpdateStatusService::kObjectPath));
  batches_ = std::make_unique<BatchesService>(host_.get());
  // NOLINTNEXTLINE(cppcoreguidelines-owning-memory): owned by the exported object, as every adaptor
  batches_adaptor_ =
      new BatchesAdaptor(exported, batches_.get(), connection, QString::fromLatin1(UpdateStatusService::kObjectPath));
  batches_->setSignals({
      .batch_changed = [adaptor = batches_adaptor_](
                           const holonight_packages_domain::BatchSummary& batch) { adaptor->sendBatchChanged(batch); },
  });
  service_->setSignals({
      .state_changed =
          [adaptor = adaptor_](const builds_wire::StateChangedData& change) { adaptor->sendStateChanged(change); },
      .log_line = [adaptor = adaptor_](const QString& client,
                                       const builds_wire::LogLineData& line) { adaptor->sendLogLine(client, line); },
  });
  if (host_) {
    sweeper_ = std::make_unique<QObject>();
    auto* timer = new QTimer(sweeper_.get());  // NOLINT(cppcoreguidelines-owning-memory): child of sweeper_
    QObject::connect(timer, &QTimer::timeout, sweeper_.get(), [host = host_.get()] {
      host->call<bool>(
          [](BuildHost::Engine& engine) {
            engine.sweepArtifacts();
            return true;
          },
          [](bool /*swept*/) {});
      (void)host->callBatch<bool>(
          [](BuildHost::Batches& batches) {
            batches.sweep();
            return true;
          },
          [](bool /*swept*/) {});
    });
    timer->start(std::chrono::duration_cast<std::chrono::milliseconds>(kSweepInterval));
  }
}

BuildsInterface::~BuildsInterface() {
  sweeper_.reset();
  service_->setSignals({});
  batches_->setSignals({});
  host_.reset();  // stops a running unit and joins the build thread before the service goes
}

std::unique_ptr<BuildsInterface> wireBuilds(UpdateStatusService& service, AurService* aur,
                                            const SourceSettings& settings, BuildAdapters adapters,
                                            const QDBusConnection& bus) {
  const auto connection = [&service] { return service.connection(); };
  const auto env = holonight_packages_persistence::processEnvironment();
  const auto locations = holonight_packages_persistence::buildLocations(env);
  const auto git_base = gitBase(env);
  if (aur == nullptr || !locations || !git_base) {
    qWarning() << "holonight-packaged: AUR builds are unavailable (no cache or state directory)";
    return std::make_unique<BuildsInterface>(&service, connection, nullptr);
  }
  const auto clock = std::make_shared<holonight_packages_application::SystemClock>();
  const auto processes = std::make_shared<holonight_packages_build_runner::QtProcessRunner>();
  const auto units = std::make_shared<DBusUserUnitManager>(bus);
  const std::uint32_t cpus = std::max(1U, std::thread::hardware_concurrency());
  const holonight_packages_build::BuildLimits limits;
  const auto client = sandboxClient(env);
  auto probe =
      std::make_shared<holonight_packages_build_runner::SandboxProbe>(processes, units, clock,
                                                                      holonight_packages_build_runner::ProbeConfig{
                                                                          .work = locations->work(),
                                                                          .canary = locations->cache / "probe-canary",
                                                                          .host_tmp = "/tmp",
                                                                          .cpu_count = cpus,
                                                                          .limits = limits,
                                                                          .client = client,
                                                                          .new_probe_id = [] { return randomHex(1); },
                                                                      });
  auto builds = std::make_shared<holonight_packages_persistence::JsonBuildStore>(locations->state);
  auto batches = std::make_shared<holonight_packages_persistence::JsonBatchStore>(
      locations->state, holonight_packages_persistence::BatchStoreLimits{},
      [](const std::string& line) { qWarning().noquote() << "holonight-packaged:" << QString::fromStdString(line); });
  // The records and logs of the members of an open batch, or of one that still offers its cleanup, are kept.
  builds->setRetainedBatch([batches](std::string_view batch) {
    const auto record = batches->loadBatch(batch);
    return record && (record->state != holonight_packages_domain::BatchState::Ended ||
                      (!record->build_only.empty() && !record->cleanup_dismissed));
  });
  BatchHostOptions batchOptions{
      .store = batches,
      .candidates = std::make_shared<AurStatusCandidates>(
          std::make_shared<holonight_packages_persistence::JsonAurStatusStore>(
              locations->cache / std::string(holonight_packages_persistence::kAurStatusFileName)),
          adapters.installed, builds),
      .compare = std::move(adapters.compare),
      .journal = writeBatchJournalLine,
      .new_id = [] { return randomHex(4); },
  };
  BuildEngineOptions options{
      .processes = processes,
      .units = units,
      .store = builds,
      .artifacts = std::make_shared<holonight_packages_persistence::ArtifactStore>(locations->artifacts()),
      .oracle = std::move(adapters.oracle),
      .installed = std::move(adapters.installed),
      .reader = std::move(adapters.reader),
      .aur = aur,
      .aur_enabled = settings.aurEnabledProbe(),
      .probe = [probe] { return probe->check(); },
      .git_base = *git_base,
      .cache_dir = locations->cache,
      .limits = limits,
      .clock = clock,
      .new_id = [] { return randomHex(4); },
      .cpu_count = cpus,
      .client = client,
      .journal = std::make_shared<QtBuildJournal>(),
      .free_space = {},
  };
  return std::make_unique<BuildsInterface>(&service, connection,
                                           std::make_unique<BuildHost>(std::move(options), std::move(batchOptions)));
}
