#include "AdvisorController.h"

#include <QClipboard>
#include <QDesktopServices>
#include <QGuiApplication>

AdvisorController::AdvisorController(holonight_packages_application::AdvisorPort& port, QObject* parent)
    : QObject(parent),
      port_(&port),
      pre_(new AdvisorReportView(true, this)),
      post_(new AdvisorReportView(false, this)),
      last_(new AdvisorReportView(false, this)) {
  deadline_.setSingleShot(true);
  deadline_.setInterval(kBaselineDeadlineMs);
  connect(&deadline_, &QTimer::timeout, this, [this] {
    port_->abandonBaseline();  // a late baseline is dropped; the post-report notes it is missing
    proceedOnce();
  });
}

void AdvisorController::openNewsLink(const QString& link) const {
  if (!AdvisorReportView::isOfferableLink(link)) {
    return;
  }
  const QUrl url(link, QUrl::StrictMode);
  if (url_opener_) {
    url_opener_(url);
  } else {
    QDesktopServices::openUrl(url);
  }
}

// NOLINTNEXTLINE(readability-convert-member-functions-to-static): QML invokes it on the instance
void AdvisorController::copyText(const QString& text) const {
  if (auto* clipboard = QGuiApplication::clipboard()) {
    clipboard->setText(text);
  }
}

void AdvisorController::planPreviewed(const holonight_packages_domain::ResolvedPlan& plan) {
  plan_changes_ = holonight_packages_application::changesFromPlan(plan);
  pre_->setAnalysing();
  port_->startPreReport(plan_changes_,
                        [this](const holonight_packages_advisor::AdvisorReport& report) { pre_->setReport(report); });
}

void AdvisorController::planClosed() {
  port_->abandonPreReport();
  port_->abandonBaseline();
  deadline_.stop();
  if (proceed_) {
    proceed_ = nullptr;
    emit applyPendingChanged();
  }
  ++post_epoch_;
  pre_->setIdle();
  post_->setIdle();
}

void AdvisorController::apply(std::function<void()> proceed) {
  port_->abandonPreReport();
  proceed_ = std::move(proceed);
  emit applyPendingChanged();
  deadline_.start();
  port_->captureBaseline(plan_changes_, [this] {
    deadline_.stop();
    proceedOnce();
  });
}

void AdvisorController::proceedOnce() {
  auto proceed = std::exchange(proceed_, nullptr);
  if (proceed) {
    emit applyPendingChanged();
    proceed();
  }
}

void AdvisorController::transactionCommitted(std::span<const holonight_packages_domain::ChangedPackage> changed,
                                             const holonight_packages_domain::ExecutionFacts& facts) {
  auto changes = holonight_packages_application::changesFromResult(changed);
  const auto epoch = ++post_epoch_;
  post_->setAnalysing();
  port_->startPostReport(std::move(changes), facts,
                         [this, epoch](const holonight_packages_advisor::AdvisorReport& report) {
                           last_->setReport(report);
                           emit lastChanged();
                           if (epoch == post_epoch_) {
                             post_->setReport(report);
                           }
                         });
}

void AdvisorController::transactionEnded() { post_->setIdle(); }
