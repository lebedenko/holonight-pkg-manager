#pragma once

#include "BatchChecklistModel.h"
#include "BatchMemberModel.h"
#include "BuildLogModel.h"
#include "ReviewFileModel.h"
#include "holonight_packages_application/batch_flow.h"
#include "holonight_packages_domain/aur_status.h"
#include "holonight_packages_domain/batch_pipeline.h"
#include "holonight_packages_domain/build_pipeline.h"

#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QtQmlIntegration/qqmlintegration.h>

#include <functional>
#include <optional>
#include <string>

class TransactionController;

// aur-bulk-update DESIGN 5.4: the QML view-model of a batch update of AUR packages. It owns a BatchFlow over the
// Batches client, the Builds client (a member's review and log) and the transaction controller (the helper side), turns
// its state into properties and texts, and owns the checklist, member, review-file and log models. Texts that the
// service produces (reasons, the trust notice) pass through unchanged and are shown as plain text. No property carries
// a size or a byte count (REQ-F-004).
class BatchController : public QObject {
  Q_OBJECT
  QML_NAMED_ELEMENT(BatchController)
  QML_UNCREATABLE("BatchController is provided by the application")

  Q_PROPERTY(bool available READ available NOTIFY changed)
  Q_PROPERTY(bool open READ open NOTIFY changed)
  Q_PROPERTY(bool active READ active NOTIFY changed)
  Q_PROPERTY(int candidateCount READ candidateCount NOTIFY aurStatusChanged)
  Q_PROPERTY(QString state READ state NOTIFY changed)
  Q_PROPERTY(QString stateText READ stateText NOTIFY changed)
  Q_PROPERTY(QString noticeText READ noticeText NOTIFY changed)
  // Why the batch ended, kept above the cleanup offer.
  Q_PROPERTY(QString endedText READ endedText NOTIFY changed)
  Q_PROPERTY(QString resultText READ resultText NOTIFY changed)
  Q_PROPERTY(QString trustNotice READ trustNotice NOTIFY changed)
  Q_PROPERTY(QStringList toolchainMissing READ toolchainMissing NOTIFY changed)
  Q_PROPERTY(bool startEnabled READ startEnabled NOTIFY changed)
  Q_PROPERTY(QString limitText READ limitText NOTIFY changed)
  // The review: "N of M", the member, its commit and kind, the shown text.
  Q_PROPERTY(QString counterText READ counterText NOTIFY changed)
  Q_PROPERTY(QString reviewPackage READ reviewPackage NOTIFY changed)
  Q_PROPERTY(QString reviewState READ reviewState NOTIFY changed)
  Q_PROPERTY(QString reviewKind READ reviewKind NOTIFY changed)
  Q_PROPERTY(QString commit READ commit NOTIFY changed)
  Q_PROPERTY(bool canApprove READ canApprove NOTIFY changed)
  Q_PROPERTY(bool canGoBack READ canGoBack NOTIFY changed)
  Q_PROPERTY(bool reviewTextLoading READ reviewTextLoading NOTIFY changed)
  Q_PROPERTY(bool reviewTextFailed READ reviewTextFailed NOTIFY changed)
  Q_PROPERTY(QString reviewText READ reviewText NOTIFY changed)
  Q_PROPERTY(bool reviewTextTruncated READ reviewTextTruncated NOTIFY changed)
  Q_PROPERTY(int reviewIndex READ reviewIndex NOTIFY changed)
  Q_PROPERTY(bool reviewDiff READ reviewDiff NOTIFY changed)
  // [{name, members}] of plan (a) (REQ-F-025).
  Q_PROPERTY(QVariantList missingRows READ missingRows NOTIFY changed)
  Q_PROPERTY(QString currentPackage READ currentPackage NOTIFY changed)
  Q_PROPERTY(bool cancelPending READ cancelPending NOTIFY changed)
  Q_PROPERTY(bool installEnabled READ installEnabled NOTIFY changed)
  Q_PROPERTY(QString installDisabledReason READ installDisabledReason NOTIFY changed)
  Q_PROPERTY(bool hasFlagged READ hasFlagged NOTIFY changed)
  Q_PROPERTY(QStringList cleanupNames READ cleanupNames NOTIFY changed)
  Q_PROPERTY(BatchChecklistModel* checklist READ checklist CONSTANT)
  Q_PROPERTY(BatchMemberModel* members READ members CONSTANT)
  Q_PROPERTY(ReviewFileModel* reviewFiles READ reviewFiles CONSTANT)
  Q_PROPERTY(BuildLogModel* log READ log CONSTANT)

 public:
  static constexpr const char* kOlderHelperText = "Update the package helper to install batches";
  static constexpr const char* kLimitText = "A batch holds at most 16 package files";

  BatchController(holonight_packages_domain::BatchPipelinePort& batches,
                  holonight_packages_domain::BuildPipelinePort& builds, TransactionController& transactions,
                  std::function<std::string()> trust_notice, QObject* parent = nullptr);
  ~BatchController() override;
  BatchController(const BatchController&) = delete;
  BatchController& operator=(const BatchController&) = delete;
  BatchController(BatchController&&) = delete;
  BatchController& operator=(BatchController&&) = delete;

  [[nodiscard]] bool available() const;
  [[nodiscard]] bool open() const;
  [[nodiscard]] bool active() const { return flow_.active(); }
  [[nodiscard]] int candidateCount() const { return candidate_count_; }
  [[nodiscard]] QString state() const;
  [[nodiscard]] QString stateText() const;
  [[nodiscard]] QString noticeText() const;
  [[nodiscard]] QString endedText() const;
  [[nodiscard]] QString resultText() const { return QString::fromStdString(flow_.result().text); }
  // The descriptor's text, read when it is shown: a batch adopted at start passed no notice step.
  [[nodiscard]] QString trustNotice() const { return QString::fromStdString(trust_notice_()); }
  [[nodiscard]] QStringList toolchainMissing() const;
  [[nodiscard]] bool startEnabled() const;
  [[nodiscard]] QString limitText() const;
  [[nodiscard]] QString counterText() const;
  [[nodiscard]] QString reviewPackage() const;
  [[nodiscard]] QString reviewState() const;
  [[nodiscard]] QString reviewKind() const;
  [[nodiscard]] QString commit() const { return QString::fromStdString(flow_.reviewPlan().summary.commit); }
  [[nodiscard]] bool canApprove() const { return flow_.canApprove(); }
  [[nodiscard]] bool canGoBack() const;
  [[nodiscard]] bool reviewTextLoading() const { return flow_.reviewTextLoading(); }
  [[nodiscard]] bool reviewTextFailed() const { return flow_.reviewTextFailed(); }
  [[nodiscard]] QString reviewText() const;
  [[nodiscard]] bool reviewTextTruncated() const;
  [[nodiscard]] int reviewIndex() const { return review_index_; }
  [[nodiscard]] bool reviewDiff() const { return review_diff_; }
  [[nodiscard]] QVariantList missingRows() const;
  [[nodiscard]] QString currentPackage() const { return QString::fromStdString(flow_.batch().current); }
  [[nodiscard]] bool cancelPending() const { return flow_.cancelPending(); }
  [[nodiscard]] bool installEnabled() const { return flow_.installEnabled(); }
  [[nodiscard]] QString installDisabledReason() const;
  [[nodiscard]] bool hasFlagged() const { return !flow_.flagged().empty(); }
  [[nodiscard]] QStringList cleanupNames() const;
  [[nodiscard]] BatchChecklistModel* checklist() const { return checklist_; }
  [[nodiscard]] BatchMemberModel* members() const { return members_; }
  [[nodiscard]] ReviewFileModel* reviewFiles() const { return review_files_; }
  [[nodiscard]] BuildLogModel* log() const { return log_; }
  [[nodiscard]] const holonight_packages_application::BatchFlow& flow() const { return flow_; }

  // The Phase 4a status: candidateCount, the pkgbases with an AUR update (REQ-F-001).
  void setAurStatus(const std::optional<holonight_packages_domain::AurStatus>& status);

  Q_INVOKABLE bool openChecklist() { return flow_.open(); }
  Q_INVOKABLE void start();
  Q_INVOKABLE void installToolchain() { flow_.installToolchain(); }
  Q_INVOKABLE void declineToolchain() { flow_.declineToolchain(); }
  Q_INVOKABLE void continueAfterNotice() { flow_.continueAfterNotice(); }
  Q_INVOKABLE void showReviewFile(int index, bool diff);
  Q_INVOKABLE void showFullText() { showReviewFile(review_index_, false); }
  Q_INVOKABLE void retryReviewText() { showReviewFile(review_index_, review_diff_); }
  Q_INVOKABLE void approve() { flow_.approve(); }
  Q_INVOKABLE void drop() { flow_.drop(); }
  Q_INVOKABLE void back() { flow_.back(); }
  Q_INVOKABLE void next() { flow_.next(); }
  Q_INVOKABLE void continueAfterSummary() { flow_.continueAfterSummary(); }
  Q_INVOKABLE void skip() { flow_.skip(); }
  Q_INVOKABLE void requestCancel() { flow_.requestCancel(); }
  Q_INVOKABLE void keepBuilding() { flow_.keepBuilding(); }
  Q_INVOKABLE void confirmCancel() { flow_.confirmCancel(); }
  Q_INVOKABLE void uncheckFlagged() { flow_.uncheckFlagged(); }
  Q_INVOKABLE void install() { flow_.install(); }
  Q_INVOKABLE void discard() { flow_.discard(); }
  Q_INVOKABLE void removeBuildOnly() { flow_.removeBuildOnly(); }
  Q_INVOKABLE void dismissCleanup() { flow_.dismissCleanup(); }
  Q_INVOKABLE void cancel() { flow_.cancel(); }
  Q_INVOKABLE void close() { flow_.close(); }

 signals:
  void changed();
  void aurStatusChanged();

 private:
  void onFlowChanged();
  [[nodiscard]] QString textFor(holonight_packages_application::BatchFlow::State state) const;

  TransactionController& transactions_;
  holonight_packages_domain::BatchPipelinePort& batches_;
  std::function<std::string()> trust_notice_;
  holonight_packages_application::BatchFlow flow_;
  BatchChecklistModel* checklist_;
  BatchMemberModel* members_;
  ReviewFileModel* review_files_;
  BuildLogModel* log_;
  std::string shown_member_;
  std::string shown_log_;
  holonight_packages_application::BatchFlow::State last_state_ = holonight_packages_application::BatchFlow::State::Idle;
  int candidate_count_ = 0;
  int review_index_ = -1;
  bool review_diff_ = false;
};
