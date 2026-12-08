#include "holonight_packages_build_runner/qt_process_runner.h"

#include <QDeadlineTimer>
#include <QPointer>
#include <QProcess>
#include <QProcessEnvironment>
#include <QString>
#include <QStringList>
#include <QTimer>

#include <utility>

namespace holonight_packages_build_runner {
namespace {

using holonight_packages_build::ProcessEvents;
using holonight_packages_build::ProcessOutcome;
using holonight_packages_build::ProcessResult;
using holonight_packages_build::ProcessSpec;
using holonight_packages_build::RunOptions;

constexpr int kPollMilliseconds = 25;
constexpr int kStartMilliseconds = 10000;
constexpr int kReapMilliseconds = 2000;

QString text(const std::string& value) { return QString::fromStdString(value); }

void configure(QProcess& process, const ProcessSpec& spec) {
  QProcessEnvironment environment;  // empty: nothing of the service's environment is inherited
  for (const std::string& entry : spec.environment) {
    const auto equals = entry.find('=');
    if (equals != std::string::npos) {
      environment.insert(text(entry.substr(0, equals)), text(entry.substr(equals + 1)));
    }
  }
  process.setProcessEnvironment(environment);
  QStringList arguments;
  for (std::size_t index = 1; index < spec.arguments.size(); ++index) {
    arguments.append(text(spec.arguments[index]));
  }
  process.setProgram(spec.arguments.empty() ? QString() : text(spec.arguments.front()));
  process.setArguments(arguments);
  if (!spec.working_directory.empty()) {
    process.setWorkingDirectory(text(spec.working_directory.string()));
  }
  process.setStandardInputFile(QProcess::nullDevice());
  process.setProcessChannelMode(spec.merge_channels ? QProcess::MergedChannels : QProcess::SeparateChannels);
}

void appendCapped(std::string& target, const QByteArray& bytes, std::size_t limit) {
  if (target.size() < limit) {
    const auto room = limit - target.size();
    target.append(bytes.constData(), std::min(room, static_cast<std::size_t>(bytes.size())));
  }
}

// SIGTERM, then SIGKILL after `grace`, then reap.
void stopBlocking(QProcess& process, std::chrono::milliseconds grace) {
  if (process.state() == QProcess::NotRunning) {
    return;
  }
  process.terminate();
  if (!process.waitForFinished(static_cast<int>(grace.count()))) {
    process.kill();
    process.waitForFinished(kReapMilliseconds);
  }
}

ProcessResult finishedResult(const QProcess& process, std::optional<ProcessOutcome> stopped) {
  ProcessResult result;
  result.exit_code = process.exitCode();
  if (stopped) {
    result.outcome = *stopped;
  } else {
    result.outcome = process.exitStatus() == QProcess::CrashExit ? ProcessOutcome::Crashed : ProcessOutcome::Exited;
  }
  return result;
}

class QtRunningProcess final : public holonight_packages_build::RunningProcess {
 public:
  QtRunningProcess(std::chrono::milliseconds grace, ProcessEvents events)
      : grace_(grace), events_(std::move(events)), process_(new QProcess()) {}
  ~QtRunningProcess() override {
    if (process_ != nullptr) {
      QObject::disconnect(process_, nullptr, nullptr, nullptr);
      if (process_->state() != QProcess::NotRunning) {
        process_->kill();
        process_->waitForFinished(kReapMilliseconds);
      }
      process_->deleteLater();
    }
  }
  QtRunningProcess(const QtRunningProcess&) = delete;
  QtRunningProcess& operator=(const QtRunningProcess&) = delete;
  QtRunningProcess(QtRunningProcess&&) = delete;
  QtRunningProcess& operator=(QtRunningProcess&&) = delete;

  void begin(const ProcessSpec& spec) {
    configure(*process_, spec);
    QObject::connect(process_, &QProcess::readyReadStandardOutput, process_, [this] { forward(); });
    QObject::connect(process_, &QProcess::readyReadStandardError, process_, [this] { forward(); });
    QObject::connect(process_, &QProcess::finished, process_, [this](int, QProcess::ExitStatus) { finish(); });
    QObject::connect(process_, &QProcess::errorOccurred, process_, [this](QProcess::ProcessError error) {
      if (error == QProcess::FailedToStart) {
        report(ProcessResult{
            .outcome = ProcessOutcome::FailedToStart,
            .exit_code = -1,
            .output = {},
            .errors = process_->errorString().toStdString(),
        });
      }
    });
    process_->start();
  }

  void terminate() override {
    if (process_ == nullptr || process_->state() == QProcess::NotRunning) {
      return;
    }
    stopped_ = true;
    process_->terminate();
    QTimer::singleShot(grace_, process_, [process = QPointer<QProcess>(process_)] {
      if (process != nullptr && process->state() != QProcess::NotRunning) {
        process->kill();
      }
    });
  }

  [[nodiscard]] bool running() const override {
    return process_ != nullptr && process_->state() != QProcess::NotRunning;
  }

 private:
  void forward() {
    for (const auto channel : {QProcess::StandardOutput, QProcess::StandardError}) {
      // A merged process has no error channel: selecting it leaves QIODevice without a read buffer.
      if (channel == QProcess::StandardError && process_->processChannelMode() == QProcess::MergedChannels) {
        continue;
      }
      process_->setReadChannel(channel);
      const QByteArray bytes = process_->readAll();
      if (!bytes.isEmpty() && events_.output && !reported_) {
        events_.output(std::string_view(bytes.constData(), static_cast<std::size_t>(bytes.size())));
      }
    }
  }

  void finish() {
    forward();
    report(finishedResult(*process_, stopped_ ? std::optional(ProcessOutcome::Interrupted) : std::nullopt));
  }

  void report(const ProcessResult& result) {
    if (reported_) {
      return;
    }
    reported_ = true;
    // The callback may drop the last reference to this object: deliver from the event loop.
    QTimer::singleShot(0, process_, [callback = events_.finished, result] {
      if (callback) {
        callback(result);
      }
    });
  }

  std::chrono::milliseconds grace_;
  ProcessEvents events_;
  QProcess* process_;
  bool stopped_ = false;
  bool reported_ = false;
};

}  // namespace

QtProcessRunner::QtProcessRunner(std::chrono::milliseconds kill_grace) : kill_grace_(kill_grace) {}

ProcessResult QtProcessRunner::run(const ProcessSpec& spec, const RunOptions& options) {
  interrupt_requested_ = false;
  QProcess process;
  configure(process, spec);
  process.start();
  if (!process.waitForStarted(kStartMilliseconds)) {
    return ProcessResult{
        .outcome = ProcessOutcome::FailedToStart,
        .exit_code = -1,
        .output = {},
        .errors = process.errorString().toStdString(),
    };
  }
  const QDeadlineTimer deadline(options.timeout);
  std::string output;
  std::string errors;
  std::optional<ProcessOutcome> stopped;
  const auto drain = [&] {
    const QByteArray out = process.readAllStandardOutput();
    if (!out.isEmpty()) {
      if (options.on_output) {
        if (!options.on_output(std::string_view(out.constData(), static_cast<std::size_t>(out.size())))) {
          stopped = ProcessOutcome::OutputLimit;
        }
      } else if (output.size() + static_cast<std::size_t>(out.size()) > options.output_limit) {
        appendCapped(output, out, options.output_limit);
        stopped = ProcessOutcome::OutputLimit;
      } else {
        output.append(out.constData(), static_cast<std::size_t>(out.size()));
      }
    }
    appendCapped(errors, process.readAllStandardError(), options.error_limit);
  };
  while (!stopped) {
    const bool more = process.waitForReadyRead(kPollMilliseconds);
    drain();
    if (!more && process.state() == QProcess::NotRunning) {
      break;
    }
    if (interrupt_requested_) {
      stopped = ProcessOutcome::Interrupted;
    } else if (deadline.hasExpired()) {
      stopped = ProcessOutcome::TimedOut;
    }
  }
  if (stopped) {
    stopBlocking(process, kill_grace_);
  } else {
    process.waitForFinished(kReapMilliseconds);
  }
  drain();
  ProcessResult result = finishedResult(process, stopped);
  result.output = std::move(output);
  result.errors = std::move(errors);
  return result;
}

std::shared_ptr<holonight_packages_build::RunningProcess> QtProcessRunner::start(const ProcessSpec& spec,
                                                                                 ProcessEvents events) {
  auto process = std::make_shared<QtRunningProcess>(kill_grace_, std::move(events));
  process->begin(spec);
  return process;
}

// The run loop sees the flag within one poll interval and stops the child itself, so no signal goes to a process id
// that may already have been reused.
void QtProcessRunner::interrupt() { interrupt_requested_ = true; }

}  // namespace holonight_packages_build_runner
