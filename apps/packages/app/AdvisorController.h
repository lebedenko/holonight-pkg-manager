#pragma once

#include "AdvisorReportView.h"
#include "holonight_packages_application/advisor_port.h"
#include "holonight_packages_domain/transaction_plan.h"
#include "holonight_packages_domain/transaction_result.h"

#include <QObject>
#include <QTimer>
#include <QUrl>
#include <QtQmlIntegration/qqmlintegration.h>

#include <cstdint>
#include <functional>
#include <span>

// The advisor's view-model (deterministic-advisor DESIGN 5.7, 9). It owns three report views: the pre-report of the
// open preview, the post-report of the last transaction's result page, and the last finished post-report, which the
// Updates page reopens until the application ends (REQ-F-048). The only action it offers QML is copying a task's text.
class AdvisorController : public QObject {
  Q_OBJECT
  QML_NAMED_ELEMENT(AdvisorController)
  QML_UNCREATABLE("AdvisorController is provided by the application")

  Q_PROPERTY(AdvisorReportView* pre READ pre CONSTANT)
  Q_PROPERTY(AdvisorReportView* post READ post CONSTANT)
  Q_PROPERTY(AdvisorReportView* last READ last CONSTANT)
  Q_PROPERTY(bool lastAvailable READ lastAvailable NOTIFY lastChanged)

 public:
  static constexpr int kBaselineDeadlineMs = 500;  // DESIGN D-13

  explicit AdvisorController(holonight_packages_application::AdvisorPort& port, QObject* parent = nullptr);

  [[nodiscard]] AdvisorReportView* pre() const noexcept { return pre_; }
  [[nodiscard]] AdvisorReportView* post() const noexcept { return post_; }
  [[nodiscard]] AdvisorReportView* last() const noexcept { return last_; }
  [[nodiscard]] bool lastAvailable() const noexcept { return last_->state() == AdvisorReportView::State::Ready; }
  [[nodiscard]] bool applyPending() const noexcept { return static_cast<bool>(proceed_); }

  // NOLINTNEXTLINE(readability-convert-member-functions-to-static): QML invokes it on the instance
  Q_INVOKABLE void copyText(const QString& text) const;
  // arch-news-matching REQ-F-036: hands an https news link to the desktop opener; the GUI makes no request itself. A
  // link that is not offerable is dropped.
  Q_INVOKABLE void openNewsLink(const QString& link) const;
  using UrlOpener = std::function<void(const QUrl&)>;
  void setUrlOpener(UrlOpener opener) { url_opener_ = std::move(opener); }  // default: QDesktopServices::openUrl

  // Called by TransactionController.
  void planPreviewed(const holonight_packages_domain::ResolvedPlan& plan);
  // The dialog closed: the preview and its baseline are abandoned and both cards go idle. A running post-report still
  // completes into the last report.
  void planClosed();
  // Apply: the pre-report is abandoned (Apply never waits for it, REQ-F-044), the baseline is captured, and `proceed`
  // runs once, when the baseline is done or after kBaselineDeadlineMs.
  void apply(std::function<void()> proceed);
  // A transaction whose commit began ended: the post-report starts (DESIGN D-16).
  void transactionCommitted(std::span<const holonight_packages_domain::ChangedPackage> changed,
                            const holonight_packages_domain::ExecutionFacts& facts);
  // A transaction ended before its commit began: no post-report.
  void transactionEnded();

 signals:
  void lastChanged();
  void applyPendingChanged();

 private:
  void proceedOnce();

  holonight_packages_application::AdvisorPort* port_;
  AdvisorReportView* pre_;
  AdvisorReportView* post_;
  AdvisorReportView* last_;
  QTimer deadline_;
  holonight_packages_application::ChangeSet plan_changes_;
  std::function<void()> proceed_;
  std::uint64_t post_epoch_ = 0;
  UrlOpener url_opener_;
};
