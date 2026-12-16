#include "DBusCallerIdentity.h"
#include "FdStager.h"
#include "HelperIdentity.h"
#include "HelperService.h"
#include "QtWorkRunner.h"
#include "StagingRoots.h"
#include "WireTypes.h"
#include "fake_authorizer.h"
#include "fake_plan_id_generator.h"
#include "fake_transaction_engine.h"
#include "holonight_packages_application/update_check_runtime.h"
#include "private_bus.h"
#include "recording_terminator.h"

#include <QDBusConnection>
#include <QDBusPendingCall>
#include <QDBusPendingCallWatcher>
#include <QDBusUnixFileDescriptor>
#include <QEventLoop>
#include <QTemporaryDir>
#include <QTimer>

#include <atomic>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <gmock/gmock.h>
#include <gtest/gtest.h>
#include <mutex>
#include <sstream>
#include <unistd.h>

namespace holonight_helper {
namespace {

using holonight_packages_application::PlanService;
using holonight_packages_application::SystemClock;
using holonight_packages_domain::ChangeKind;
using holonight_packages_domain::InstallReason;
using holonight_packages_domain::PlanAction;
using holonight_packages_domain::PlannedChange;
using holonight_packages_domain::PlanRequest;
using holonight_packages_domain::ResolvedPlan;
using holonight_packages_domain::TransactionErrorCode;
using holonight_packages_domain::TransactionFailure;
using holonight_packages_testing::FakeAuthorizer;
using holonight_packages_testing::FakePlanIdGenerator;
using holonight_packages_testing::FakeTransactionEngine;
using holonight_packages_testing::PrivateBus;
using holonight_packages_testing::RecordingTerminator;

const QString kService = QString::fromLatin1(kBusName);
const QString kPath = QString::fromLatin1(kObjectPath);
const QString kInterface = QString::fromLatin1(kInterfaceName);
const QString kBuild = QStringLiteral("0123456789abcdef0123456789abcdef");

QDBusMessage await(const QDBusPendingCall& pending, int milliseconds = 10000) {
  QDBusPendingCallWatcher watcher(pending);
  QEventLoop loop;
  QTimer timer;
  timer.setSingleShot(true);
  QObject::connect(&watcher, &QDBusPendingCallWatcher::finished, &loop, &QEventLoop::quit);
  QObject::connect(&timer, &QTimer::timeout, &loop, &QEventLoop::quit);
  timer.start(milliseconds);
  if (!pending.isFinished()) {
    loop.exec();
  }
  return pending.reply();
}

std::string readAll(const std::filesystem::path& path) {
  std::ifstream input(path, std::ios::binary);
  std::stringstream text;
  text << input.rdbuf();
  return text.str();
}

// aur-build-workflow T-008, REQ-F-048, REQ-F-058, REQ-C-002..004: PrepareLocalPlan and the install_reason option on a
// private bus, with the real descriptor stager and a scripted engine.
class HelperLocalDbusTest : public ::testing::Test {
 public:
  void SetUp() override {
    helper_wire::registerHelperWireTypes();
    ASSERT_TRUE(state_.isValid());
    ASSERT_TRUE(bus_.start()) << bus_.error().toStdString();
    static std::atomic<int> counter{0};
    const QString suffix = QString::number(counter++);
    server_ = QDBusConnection::connectToBus(bus_.address(), QStringLiteral("local-server-") + suffix);
    client_ = QDBusConnection::connectToBus(bus_.address(), QStringLiteral("local-client-") + suffix);
    ASSERT_TRUE(server_.isConnected() && client_.isConnected());
    if ((client_.connectionCapabilities() & QDBusConnection::UnixFileDescriptorPassing) == 0) {
      GTEST_SKIP() << "the private bus does not pass file descriptors";
    }
    engine_.resolveScript = [this](const PlanRequest& request) -> std::expected<ResolvedPlan, TransactionFailure> {
      const std::scoped_lock lock(mutex_);
      seen_.push_back(request);
      if (request.local) {
        for (const auto& package : request.local->packages) {
          stagedContents_.push_back(readAll(package.staged));
        }
      }
      if (refusal_) {
        return std::unexpected(*refusal_);
      }
      ResolvedPlan plan;
      plan.action = request.action;
      for (const auto& name : request.names) {
        plan.changes.push_back(PlannedChange{
            .name = name,
            .kind = ChangeKind::Target,
            .old_version = {},
            .new_version = "1.0-1",
            .repository = request.local ? "local" : "core",
            .download_bytes = 0,
        });
      }
      return plan;
    };
    roots_ = std::make_unique<StagingRoots>(std::filesystem::path(state_.path().toStdString()));
    stager_ = std::make_unique<FdStager>(*roots_);
    identities_ = std::make_unique<DBusCallerIdentity>(server_);
    plans_ = std::make_unique<PlanService>(PlanService::Dependencies{
        .engine = engine_,
        .authorizer = authorizer_,
        .identities = *identities_,
        .ids = ids_,
        .clock = clock_,
        .runner = runner_,
        .terminator = terminator_,
        .scratch = nullptr,
        .stager = stager_.get(),
        .journal =
            [this](const std::string& line) {
              const std::scoped_lock lock(mutex_);
              journal_.push_back(line);
            },
    });
    service_ = std::make_unique<HelperService>(server_, *plans_);
    ASSERT_TRUE(service_->start());
  }

  void TearDown() override {
    service_.reset();
    plans_.reset();
    QDBusConnection::disconnectFromBus(server_.name());
    QDBusConnection::disconnectFromBus(client_.name());
  }

  [[nodiscard]] QDBusMessage call(const QString& method, const QVariantList& arguments) const {
    QDBusMessage message = QDBusMessage::createMethodCall(kService, kPath, kInterface, method);
    message.setArguments(arguments);
    return await(client_.asyncCall(message, 30000));
  }

  // A regular file with `content` in the test's own directory, opened read-only.
  [[nodiscard]] int openFile(const std::string& name, const std::string& content) const {
    const std::filesystem::path path = std::filesystem::path(files_.path().toStdString()) / name;
    std::ofstream(path, std::ios::binary) << content;
    return ::open(path.c_str(), O_RDONLY | O_CLOEXEC);  // NOLINT(cppcoreguidelines-pro-type-vararg,hicpp-vararg)
  }

  static helper_wire::LocalFileWire wire(const QString& name, int descriptor) {
    helper_wire::LocalFileWire file;
    file.name = name;
    file.base = QStringLiteral("tool");
    file.version = QStringLiteral("1.0-1");
    file.arch = QStringLiteral("x86_64");
    file.sha256 = QString(64, QLatin1Char('a'));
    file.descriptor = QDBusUnixFileDescriptor(descriptor);  // takes a duplicate
    ::close(descriptor);
    return file;
  }

  [[nodiscard]] QDBusMessage prepareLocal(const QList<helper_wire::LocalFileWire>& files, const QStringList& selected,
                                          const QVariantMap& options = {}) const {
    return call(QStringLiteral("PrepareLocalPlan"), {kBuild, QVariant::fromValue(files), selected, options});
  }

  static StatusWire statusOf(const QDBusMessage& reply) {
    return reply.arguments().isEmpty() ? StatusWire{} : qdbus_cast<StatusWire>(reply.arguments().at(0));
  }

  QTemporaryDir state_;
  QTemporaryDir files_;
  PrivateBus bus_;
  QDBusConnection server_{QStringLiteral("unused")};
  QDBusConnection client_{QStringLiteral("unused")};
  FakeTransactionEngine engine_;
  FakeAuthorizer authorizer_;
  FakePlanIdGenerator ids_;
  SystemClock clock_;
  QtWorkRunner runner_;
  RecordingTerminator terminator_;
  std::unique_ptr<StagingRoots> roots_;
  std::unique_ptr<FdStager> stager_;
  std::unique_ptr<DBusCallerIdentity> identities_;
  std::unique_ptr<PlanService> plans_;
  std::unique_ptr<HelperService> service_;
  std::mutex mutex_;
  std::vector<PlanRequest> seen_;
  std::vector<std::string> stagedContents_;
  std::vector<std::string> journal_;
  std::optional<TransactionFailure> refusal_;
};

TEST_F(HelperLocalDbusTest, TheDescriptorsAreStagedAndTheEngineSeesOnlyTheStagedCopies) {
  const QDBusMessage reply = prepareLocal(
      {
          wire(QStringLiteral("tool"), openFile("a", "first")),
          wire(QStringLiteral("tool-libs"), openFile("b", "second")),
      },
      {QStringLiteral("tool"), QStringLiteral("tool-libs")});
  ASSERT_EQ(reply.type(), QDBusMessage::ReplyMessage) << reply.errorMessage().toStdString();
  ASSERT_EQ(reply.arguments().size(), 3);
  EXPECT_TRUE(statusOf(reply).code.isEmpty()) << statusOf(reply).code.toStdString();
  EXPECT_EQ(reply.arguments().at(1).toString().size(), 32);
  const auto preview = qdbus_cast<PreviewWire>(reply.arguments().at(2));
  ASSERT_EQ(preview.targets.size(), 2);
  EXPECT_EQ(preview.targets[0].repository, QStringLiteral("local"));
  const std::scoped_lock lock(mutex_);
  ASSERT_EQ(seen_.size(), 1U);
  EXPECT_EQ(seen_[0].action, PlanAction::InstallLocal);
  ASSERT_TRUE(seen_[0].local.has_value());
  for (const auto& package : seen_[0].local->packages) {
    EXPECT_EQ(package.staged.parent_path().parent_path(), std::filesystem::path(state_.path().toStdString()));
  }
  EXPECT_THAT(stagedContents_, ::testing::ElementsAre("first", "second"));
}

TEST_F(HelperLocalDbusTest, AStringPathIsRefusedByTheBusLayerAndNothingIsRead) {
  // The same structure with a path string in place of the descriptor does not match the method signature.
  QDBusMessage message =
      QDBusMessage::createMethodCall(kService, kPath, kInterface, QStringLiteral("PrepareLocalPlan"));
  message.setArguments({
      kBuild,
      QVariant::fromValue(QList<QStringList>{
          {
              QStringLiteral("tool"),
              QStringLiteral("tool"),
              QStringLiteral("1.0-1"),
              QStringLiteral("x86_64"),
              QString(64, QLatin1Char('a')),
              QStringLiteral("/etc/shadow"),
          },
      }),
      QStringList{QStringLiteral("tool")},
      QVariantMap(),
  });
  const QDBusMessage reply = await(client_.asyncCall(message, 30000));
  EXPECT_EQ(reply.type(), QDBusMessage::ErrorMessage);
  const std::scoped_lock lock(mutex_);
  EXPECT_TRUE(seen_.empty());
}

TEST_F(HelperLocalDbusTest, ADirectoryDescriptorIsPackageFileInvalid) {
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg,hicpp-vararg): open(2) is variadic.
  const int directory = ::open(files_.path().toLocal8Bit().constData(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
  ASSERT_GE(directory, 0);
  const QDBusMessage reply = prepareLocal({wire(QStringLiteral("tool"), directory)}, {QStringLiteral("tool")});
  ASSERT_EQ(reply.type(), QDBusMessage::ReplyMessage);
  EXPECT_EQ(statusOf(reply).code, QStringLiteral("PackageFileInvalid"));
  EXPECT_TRUE(reply.arguments().at(1).toString().isEmpty());
}

TEST_F(HelperLocalDbusTest, AnOptionOrASelectionMismatchIsInvalidArgument) {
  const QDBusMessage withOption =
      prepareLocal({wire(QStringLiteral("tool"), openFile("a", "x"))}, {QStringLiteral("tool")},
                   QVariantMap{{QStringLiteral("install_reason"), QStringLiteral("dependency")}});
  EXPECT_EQ(statusOf(withOption).code, QStringLiteral("InvalidArgument"));
  const QDBusMessage mismatch =
      prepareLocal({wire(QStringLiteral("tool"), openFile("b", "x"))}, {QStringLiteral("other")});
  EXPECT_EQ(statusOf(mismatch).code, QStringLiteral("InvalidArgument"));
  const std::scoped_lock lock(mutex_);
  EXPECT_TRUE(seen_.empty());
}

TEST_F(HelperLocalDbusTest, ALockedDatabaseAnswersBusy) {
  refusal_ = TransactionFailure{.code = TransactionErrorCode::Busy, .names = {}, .choices = {}};
  const QDBusMessage reply = prepareLocal({wire(QStringLiteral("tool"), openFile("a", "x"))}, {QStringLiteral("tool")});
  EXPECT_EQ(statusOf(reply).code, QStringLiteral("Busy"));
  // The refused plan's staging root is gone.
  std::size_t left = 0;
  for (const auto& entry : std::filesystem::directory_iterator(state_.path().toStdString())) {
    left += entry.path().filename().string().starts_with("local-") ? 1 : 0;
  }
  EXPECT_EQ(left, 0U);
}

// aur-bulk-update T-003, REQ-F-041: a refused local plan of several files replies with the request package that causes
// the refusal (protocol 5), both staged files reach one engine request, and nothing stays staged.
TEST_F(HelperLocalDbusTest, TheRefusalNamesTheRequestPackage) {
  refusal_ = TransactionFailure{.code = TransactionErrorCode::PackageNotFound, .names = {"tool-data"}, .choices = {}};
  const QDBusMessage reply = prepareLocal(
      {wire(QStringLiteral("tool"), openFile("a", "x")), wire(QStringLiteral("tool-data"), openFile("b", "y"))},
      {QStringLiteral("tool"), QStringLiteral("tool-data")});
  const StatusWire status = statusOf(reply);
  EXPECT_EQ(status.code, QStringLiteral("PackageNotFound"));
  EXPECT_EQ(status.names, QStringList{QStringLiteral("tool-data")});
  {
    const std::scoped_lock lock(mutex_);
    ASSERT_EQ(seen_.size(), 1U);
    ASSERT_TRUE(seen_.front().local.has_value());
    EXPECT_EQ(seen_.front().local->packages.size(), 2U);
  }
  std::size_t left = 0;
  for (const auto& entry : std::filesystem::directory_iterator(state_.path().toStdString())) {
    left += entry.path().filename().string().starts_with("local-") ? 1 : 0;
  }
  EXPECT_EQ(left, 0U);
}

TEST_F(HelperLocalDbusTest, TheInstallReasonOptionReachesTheEngineAndAnUnknownOptionIsStillRefused) {
  const QDBusMessage dependency = call(
      QStringLiteral("PreparePlan"), {
                                         QStringLiteral("install"),
                                         QStringList{QStringLiteral("cmake")},
                                         QVariantMap{{QStringLiteral("install_reason"), QStringLiteral("dependency")}},
                                     });
  EXPECT_TRUE(statusOf(dependency).code.isEmpty()) << statusOf(dependency).code.toStdString();
  const QDBusMessage explicitValue = call(
      QStringLiteral("PreparePlan"), {
                                         QStringLiteral("install"),
                                         QStringList{QStringLiteral("cmake")},
                                         QVariantMap{{QStringLiteral("install_reason"), QStringLiteral("explicit")}},
                                     });
  EXPECT_EQ(statusOf(explicitValue).code, QStringLiteral("InvalidArgument"));
  const QDBusMessage notAString =
      call(QStringLiteral("PreparePlan"), {
                                              QStringLiteral("install"),
                                              QStringList{QStringLiteral("cmake")},
                                              QVariantMap{{QStringLiteral("install_reason"), 1}},
                                          });
  EXPECT_EQ(statusOf(notAString).code, QStringLiteral("InvalidArgument"));
  const QDBusMessage forRemove = call(QStringLiteral("PreparePlan"),
                                      {
                                          QStringLiteral("remove"),
                                          QStringList{QStringLiteral("cmake")},
                                          QVariantMap{{QStringLiteral("install_reason"), QStringLiteral("dependency")}},
                                      });
  EXPECT_EQ(statusOf(forRemove).code, QStringLiteral("InvalidArgument"));
  const QDBusMessage unknown =
      call(QStringLiteral("PreparePlan"), {
                                              QStringLiteral("install"),
                                              QStringList{QStringLiteral("cmake")},
                                              QVariantMap{{QStringLiteral("noconfirm"), QStringLiteral("1")}},
                                          });
  EXPECT_EQ(statusOf(unknown).code, QStringLiteral("InvalidArgument"));
  const std::scoped_lock lock(mutex_);
  ASSERT_EQ(seen_.size(), 1U);
  EXPECT_EQ(seen_[0].reason, InstallReason::Dependency);
}

}  // namespace
}  // namespace holonight_helper
