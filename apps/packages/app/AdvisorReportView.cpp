#include "AdvisorReportView.h"

#include <QDateTime>
#include <QLocale>
#include <QUrl>
#include <QVariantMap>

namespace advisor = holonight_packages_advisor;

AdvisorReportView::AdvisorReportView(bool hide_when_empty, QObject* parent)
    : QObject(parent), hide_when_empty_(hide_when_empty) {}

void AdvisorReportView::setIdle() {
  state_ = State::Idle;
  report_ = {};
  emit changed();
}

void AdvisorReportView::setAnalysing() {
  state_ = State::Analysing;
  report_ = {};
  emit changed();
}

void AdvisorReportView::setReport(const advisor::AdvisorReport& report) {
  state_ = State::Ready;
  report_ = report;
  emit changed();
}

void AdvisorReportView::copyFrom(const AdvisorReportView& other) {
  if (other.state_ == State::Ready) {
    setReport(other.report_);
  }
}

bool AdvisorReportView::cardVisible() const {
  switch (state_) {
    case State::Idle:
      return false;
    case State::Analysing:
      return true;
    case State::Ready:
      break;
  }
  return !hide_when_empty_ || !report_.findings.empty() || !report_.tasks.empty() || report_.partial();
}

QString AdvisorReportView::levelName() const { return QString::fromUtf8(advisor::levelName(report_.overall)); }

QString AdvisorReportView::statusKindOf(advisor::Level level, bool info) {
  if (info) {
    return QStringLiteral("neutral");
  }
  switch (level) {
    case advisor::Level::None:
      return QStringLiteral("neutral");
    case advisor::Level::RestartApplication:
    case advisor::Level::RestartServices:
    case advisor::Level::LogOut:
      return QStringLiteral("notice");
    case advisor::Level::RebootRecommended:
    case advisor::Level::RebootStronglyRecommended:
      return QStringLiteral("warning");
    case advisor::Level::ManualIntervention:
      return QStringLiteral("error");
  }
  return QStringLiteral("neutral");
}

QString AdvisorReportView::statusKind() const { return statusKindOf(report_.overall); }

QString AdvisorReportView::headline() const {
  if (state_ == State::Analysing) {
    return tr("Analysing…");
  }
  return QString::fromStdString(report_.headline);
}

QString AdvisorReportView::reasonLine() const {
  return report_.findings.empty() ? QString() : QString::fromStdString(report_.findings.front().title);
}

int AdvisorReportView::moreCount() const {
  return report_.findings.size() > 1 ? static_cast<int>(report_.findings.size() - 1) : 0;
}

bool AdvisorReportView::isOfferableLink(const QString& link) {
  const QUrl url(link, QUrl::StrictMode);
  return url.isValid() && url.scheme() == QStringLiteral("https") && !url.host().isEmpty();
}

QVariantList AdvisorReportView::detailRows() const {
  QVariantList rows;
  QString group;
  for (const auto& finding : report_.findings) {
    const QString level = finding.severity == advisor::Severity::Info
                              ? tr("Information")
                              : QString::fromUtf8(advisor::levelName(finding.level));
    if (level != group) {
      rows.push_back(QVariantMap{{QStringLiteral("kind"), QStringLiteral("group")}, {QStringLiteral("text"), level}});
      group = level;
    }
    QVariantMap row{
        {QStringLiteral("kind"), QStringLiteral("finding")},
        {QStringLiteral("text"), QString::fromStdString(finding.title)},
        {QStringLiteral("explanation"), QString::fromStdString(finding.explanation)},
    };
    if (finding.news.has_value()) {  // arch-news-matching REQ-F-035..037: the local date and an https link only
      const QDateTime published =
          QDateTime::fromSecsSinceEpoch(finding.news->published.time_since_epoch().count()).toLocalTime();
      row.insert(QStringLiteral("published"), QLocale().toString(published.date(), QLocale::ShortFormat));
      const QString link = QString::fromStdString(finding.news->link);
      row.insert(QStringLiteral("link"), isOfferableLink(link) ? link : QString());
    }
    rows.push_back(row);
    for (const auto& evidence : finding.evidence) {
      rows.push_back(QVariantMap{
          {QStringLiteral("kind"), QStringLiteral("evidence")},
          {QStringLiteral("label"), QString::fromStdString(evidence.label)},
          {QStringLiteral("text"), QString::fromStdString(evidence.value)},
      });
    }
  }
  for (const auto& task : report_.tasks) {
    rows.push_back(QVariantMap{
        {QStringLiteral("kind"), QStringLiteral("task")},
        {QStringLiteral("text"), QString::fromStdString(task.text)},
        {QStringLiteral("copyText"), QString::fromStdString(task.copy_text)},
    });
  }
  for (const auto& note : report_.coverage) {
    rows.push_back(QVariantMap{
        {QStringLiteral("kind"), QStringLiteral("coverage")},
        {QStringLiteral("text"), QString::fromStdString(note.text)},
    });
  }
  return rows;
}
