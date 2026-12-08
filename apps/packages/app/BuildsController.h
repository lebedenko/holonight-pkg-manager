#pragma once

#include "BuildLogModel.h"
#include "BuildOutputModel.h"
#include "ReviewFileModel.h"
#include "holonight_packages_application/build_flow.h"
#include "holonight_packages_domain/aur_status.h"
#include "holonight_packages_domain/build_pipeline.h"

#include <QObject>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QVariantList>
#include <QtQmlIntegration/qqmlintegration.h>

#include <functional>
#include <optional>
#include <string>

class TransactionController;

// aur-build-workflow DESIGN 5.7, 5.8: the QML view-model of an AUR build. It owns a BuildFlow over the Builds client
// and the transaction controller (the helper side), turns its state into properties and texts, and owns the review,
// log and output models. The only object through which QML starts a build: Install (Explore), Update and Rebuild
// (Installed and Updates pages) call begin(name, intent). Texts that the service produces (reasons, the trust notice)
// pass through unchanged and are shown as plain text.
class BuildsController : public QObject {
  Q_OBJECT
  QML_NAMED_ELEMENT(BuildsController)
  QML_UNCREATABLE("BuildsController is provided by the application")

  Q_PROPERTY(bool available READ available NOTIFY changed)
  Q_PROPERTY(QString state READ state NOTIFY changed)
  Q_PROPERTY(bool active READ active NOTIFY changed)
  Q_PROPERTY(bool open READ open NOTIFY changed)
  Q_PROPERTY(QString packageName READ packageName NOTIFY changed)
  Q_PROPERTY(QString intent READ intent NOTIFY changed)
  Q_PROPERTY(QString title READ title NOTIFY changed)
  Q_PROPERTY(QString stateText READ stateText NOTIFY changed)
  // The text of the end that a cleanup offer follows (REQ-F-044..046); empty outside the offer.
  Q_PROPERTY(QString endedText READ endedText NOTIFY changed)
  Q_PROPERTY(QString noticeText READ noticeText NOTIFY changed)
  Q_PROPERTY(QString trustNotice READ trustNotice NOTIFY changed)
  Q_PROPERTY(QString resultText READ resultText NOTIFY changed)
  Q_PROPERTY(QStringList toolchainMissing READ toolchainMissing NOTIFY changed)
  Q_PROPERTY(QStringList missingDependencies READ missingDependencies NOTIFY changed)
  Q_PROPERTY(QString reviewKind READ reviewKind NOTIFY changed)
  Q_PROPERTY(QString commit READ commit NOTIFY changed)
  Q_PROPERTY(bool retainedLog READ retainedLog NOTIFY changed)
  Q_PROPERTY(QString retainedPackage READ retainedPackage NOTIFY changed)
  Q_PROPERTY(bool canApprove READ canApprove NOTIFY changed)
  Q_PROPERTY(bool reviewTextLoading READ reviewTextLoading NOTIFY changed)
  Q_PROPERTY(bool reviewTextFailed READ reviewTextFailed NOTIFY changed)
  Q_PROPERTY(QString reviewText READ reviewText NOTIFY changed)
  Q_PROPERTY(bool reviewTextTruncated READ reviewTextTruncated NOTIFY changed)
  // The entry whose text is shown (its service index), and whether that text is its diff.
  Q_PROPERTY(int reviewIndex READ reviewIndex NOTIFY changed)
  Q_PROPERTY(bool reviewDiff READ reviewDiff NOTIFY changed)
  // [{text, kind, klass, repository}] of the plan; a refusal names the dependencies it could not satisfy.
  Q_PROPERTY(QVariantList dependencyRows READ dependencyRows NOTIFY changed)
  Q_PROPERTY(QStringList cleanupNames READ cleanupNames NOTIFY changed)
  Q_PROPERTY(bool installEnabled READ installEnabled NOTIFY changed)
  Q_PROPERTY(QString installDisabledReason READ installDisabledReason NOTIFY changed)
  Q_PROPERTY(ReviewFileModel* reviewFiles READ reviewFiles CONSTANT)
  Q_PROPERTY(BuildLogModel* log READ log CONSTANT)
  Q_PROPERTY(BuildOutputModel* outputs READ outputs CONSTANT)
  // Changes with the Phase 4a status, so that bindings of actionFor() are evaluated again.
  Q_PROPERTY(int aurStatusRevision READ aurStatusRevision NOTIFY aurStatusChanged)

 public:
  static constexpr const char* kOlderHelperText = "Update the package helper to install built packages";

  // `trust_notice` reads the AUR descriptor's notice (ListSources); the text is never in QML.
  BuildsController(holonight_packages_domain::BuildPipelinePort& pipeline, TransactionController& transactions,
                   std::function<std::string()> trust_notice, QObject* parent = nullptr);
  ~BuildsController() override;
  BuildsController(const BuildsController&) = delete;
  BuildsController& operator=(const BuildsController&) = delete;
  BuildsController(BuildsController&&) = delete;
  BuildsController& operator=(BuildsController&&) = delete;

  [[nodiscard]] bool available() const;
  [[nodiscard]] QString state() const;
  [[nodiscard]] bool active() const { return flow_.active(); }
  [[nodiscard]] bool open() const;
  [[nodiscard]] QString packageName() const { return QString::fromStdString(flow_.pkgname()); }
  [[nodiscard]] QString intent() const;
  [[nodiscard]] QString title() const;
  [[nodiscard]] QString stateText() const { return textFor(flow_.state()); }
  [[nodiscard]] QString endedText() const;
  [[nodiscard]] int aurStatusRevision() const { return aur_status_revision_; }
  [[nodiscard]] QString noticeText() const;
  [[nodiscard]] QString trustNotice() const { return QString::fromStdString(flow_.trustNotice()); }
  [[nodiscard]] QString resultText() const { return QString::fromStdString(flow_.result().text); }
  [[nodiscard]] QStringList toolchainMissing() const;
  [[nodiscard]] QStringList missingDependencies() const;
  [[nodiscard]] QString reviewKind() const;
  [[nodiscard]] QString commit() const { return QString::fromStdString(flow_.summary().commit); }
  [[nodiscard]] bool retainedLog() const { return flow_.retained().has_value(); }
  [[nodiscard]] QString retainedPackage() const;
  Q_INVOKABLE void openRetained() { flow_.openRetained(); }
  [[nodiscard]] bool canApprove() const { return flow_.canApprove(); }
  [[nodiscard]] bool reviewTextLoading() const { return flow_.reviewTextLoading(); }
  [[nodiscard]] bool reviewTextFailed() const { return flow_.reviewTextFailed(); }
  [[nodiscard]] QString reviewText() const;
  [[nodiscard]] bool reviewTextTruncated() const;
  [[nodiscard]] QStringList cleanupNames() const;
  [[nodiscard]] int reviewIndex() const { return review_index_; }
  [[nodiscard]] bool reviewDiff() const { return review_diff_; }
  [[nodiscard]] QVariantList dependencyRows() const;
  [[nodiscard]] bool installEnabled() const;
  [[nodiscard]] QString installDisabledReason() const;
  [[nodiscard]] ReviewFileModel* reviewFiles() const { return review_files_; }
  [[nodiscard]] BuildLogModel* log() const { return log_; }
  [[nodiscard]] BuildOutputModel* outputs() const { return outputs_; }
  [[nodiscard]] const holonight_packages_application::BuildFlow& flow() const { return flow_; }

  // The Phase 4a status of the installed foreign packages (aur-status.json): it decides Update and Rebuild.
  void setAurStatus(std::optional<holonight_packages_domain::AurStatus> status);

  // The diff of an entry (a diff review), or its full text.
  Q_INVOKABLE void showFullText();
  // "update" for an AurUpdate package, "rebuild" for a Development package, otherwise empty (REQ-F-052, REQ-F-053).
  Q_INVOKABLE [[nodiscard]] QString actionFor(const QString& name) const;
  // intent: "install", "update" or "rebuild". Update and rebuild are accepted only as actionFor() offers them.
  Q_INVOKABLE bool begin(const QString& name, const QString& intent);
  Q_INVOKABLE void installToolchain() { flow_.installToolchain(); }
  Q_INVOKABLE void continueAfterNotice() { flow_.continueAfterNotice(); }
  Q_INVOKABLE void retryReviewText() { showReviewFile(review_index_, review_diff_); }
  Q_INVOKABLE void showReviewFile(int index, bool diff);
  Q_INVOKABLE void approve() { flow_.approve(); }
  Q_INVOKABLE void cancel() { flow_.cancel(); }
  Q_INVOKABLE void chooseInstall();
  Q_INVOKABLE void cancelSelection() { flow_.cancelSelection(); }
  Q_INVOKABLE void install() { flow_.install(); }
  Q_INVOKABLE void discard() { flow_.discard(); }
  Q_INVOKABLE void removeBuildOnly() { flow_.removeBuildOnly(); }
  Q_INVOKABLE void dismissCleanup() { flow_.dismissCleanup(); }
  Q_INVOKABLE void close() { flow_.close(); }

 signals:
  void changed();
  void aurStatusChanged();

 private:
  QTimer idle_probe_;
  bool idle_probe_pending_ = false;
  bool retry_probe_pending_ = false;
  void onFlowChanged();
  [[nodiscard]] QString textFor(holonight_packages_application::BuildFlow::State state) const;

  TransactionController& transactions_;
  holonight_packages_domain::BuildPipelinePort& pipeline_;
  holonight_packages_application::BuildFlow flow_;
  ReviewFileModel* review_files_;
  BuildLogModel* log_;
  BuildOutputModel* outputs_;
  std::optional<holonight_packages_domain::AurStatus> aur_status_;
  std::string shown_build_;
  int review_index_ = -1;
  bool review_diff_ = false;
  bool was_active_ = false;
  int aur_status_revision_ = 0;
};
