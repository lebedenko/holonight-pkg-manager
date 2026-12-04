#pragma once

#include "holonight_packages_advisor/report.h"

#include <QObject>
#include <QString>
#include <QVariantList>
#include <QtQmlIntegration/qqmlintegration.h>

#include <cstdint>

// One advisor card's data (DESIGN 5.7): idle, analysing, or a ready report.
class AdvisorReportView : public QObject {
  Q_OBJECT
  QML_NAMED_ELEMENT(AdvisorReportView)
  QML_UNCREATABLE("Provided by AdvisorController")

  Q_PROPERTY(State state READ state NOTIFY changed)
  Q_PROPERTY(bool cardVisible READ cardVisible NOTIFY changed)
  Q_PROPERTY(int level READ level NOTIFY changed)
  Q_PROPERTY(QString levelName READ levelName NOTIFY changed)
  Q_PROPERTY(QString statusKind READ statusKind NOTIFY changed)
  Q_PROPERTY(QString headline READ headline NOTIFY changed)
  Q_PROPERTY(QString reasonLine READ reasonLine NOTIFY changed)
  Q_PROPERTY(int moreCount READ moreCount NOTIFY changed)
  Q_PROPERTY(bool partial READ partial NOTIFY changed)
  Q_PROPERTY(bool postReport READ postReport NOTIFY changed)
  Q_PROPERTY(QVariantList actionRows READ actionRows NOTIFY changed)
  Q_PROPERTY(QVariantList detailRows READ detailRows NOTIFY changed)
  Q_PROPERTY(int findingCount READ findingCount NOTIFY changed)
  Q_PROPERTY(int taskCount READ taskCount NOTIFY changed)

 public:
  enum class State : quint8 { Idle, Analysing, Ready };
  Q_ENUM(State)

  // `hide_when_empty`: a ready report with no finding, no task and full coverage hides the card (REQ-F-045).
  explicit AdvisorReportView(bool hide_when_empty, QObject* parent = nullptr);

  void setIdle();
  void setAnalysing();
  void setReport(const holonight_packages_advisor::AdvisorReport& report);
  // Copies another view's report (the reopenable last report, REQ-F-048).
  void copyFrom(const AdvisorReportView& other);

  [[nodiscard]] State state() const noexcept { return state_; }
  [[nodiscard]] bool cardVisible() const;
  [[nodiscard]] int level() const noexcept { return static_cast<int>(report_.overall); }
  [[nodiscard]] QString levelName() const;
  [[nodiscard]] QString statusKind() const;
  [[nodiscard]] QString headline() const;
  [[nodiscard]] QString reasonLine() const;
  [[nodiscard]] int moreCount() const;
  [[nodiscard]] bool partial() const noexcept { return report_.partial(); }
  [[nodiscard]] bool postReport() const noexcept { return report_.phase == holonight_packages_advisor::Phase::Post; }
  [[nodiscard]] QVariantList actionRows() const;
  [[nodiscard]] QVariantList detailRows() const;
  [[nodiscard]] int findingCount() const noexcept { return static_cast<int>(report_.findings.size()); }
  [[nodiscard]] int taskCount() const noexcept { return static_cast<int>(report_.tasks.size()); }
  [[nodiscard]] const holonight_packages_advisor::AdvisorReport& report() const noexcept { return report_; }

  // arch-news-matching REQ-F-037: only a valid https URL with a host is offered as a link.
  [[nodiscard]] static bool isOfferableLink(const QString& link);

  // The status role of a level: neutral, notice, warning or error (REQ-F-052).
  [[nodiscard]] static QString statusKindOf(holonight_packages_advisor::Level level, bool info = false);

 signals:
  void changed();

 private:
  bool hide_when_empty_;
  State state_ = State::Idle;
  holonight_packages_advisor::AdvisorReport report_;
};
