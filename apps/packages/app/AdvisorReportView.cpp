#include "AdvisorReportView.h"

#include "holonight_packages_advisor/unit_files.h"

#include <QDateTime>
#include <QLocale>
#include <QUrl>
#include <QVariantMap>

#include <algorithm>
#include <set>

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
  if (postReport() && report_.overall == advisor::Level::RestartApplication) {
    if (std::ranges::any_of(report_.restart_services,
                            [](const auto& service) { return advisor::isLiteralServiceUnit(service.unit); })) {
      return QString::fromUtf8(advisor::levelName(advisor::Level::RestartServices));
    }
    if (!report_.reopen_apps.empty()) {
      return tr("Reopen applications");
    }
    if (!report_.affected_processes.empty()) {
      return tr("Process still using replaced files");
    }
  }
  if (postReport() && report_.overall == advisor::Level::RestartServices && !report_.failed_services.empty()) {
    return tr("Review failed units");
  }
  return QString::fromStdString(report_.headline);
}

QString AdvisorReportView::reasonLine() const {
  if (report_.findings.empty() || (postReport() && report_.overall <= advisor::Level::RestartServices)) {
    return {};
  }
  return QString::fromStdString(report_.findings.front().title);
}

int AdvisorReportView::moreCount() const {
  return report_.findings.size() > 1 ? static_cast<int>(report_.findings.size() - 1) : 0;
}

bool AdvisorReportView::isOfferableLink(const QString& link) {
  const QUrl url(link, QUrl::StrictMode);
  return url.isValid() && url.scheme() == QStringLiteral("https") && !url.host().isEmpty();
}

QVariantList AdvisorReportView::actionRows() const {
  QVariantList rows;
  if (!postReport()) {
    return rows;
  }
  const auto add = [&rows](const QString& text, const QString& command = {}, bool heading = false) {
    rows.push_back(QVariantMap{
        {QStringLiteral("text"), text},
        {QStringLiteral("command"), command},
        {QStringLiteral("heading"), heading},
    });
  };
  const std::set<advisor::ServiceTarget> failed(report_.failed_services.begin(), report_.failed_services.end());
  for (const auto& target : failed) {
    const auto unit = QString::fromStdString(target.unit);
    add(target.scope == advisor::Scope::System ? tr("Review status of %1 (system)").arg(unit)
                                               : tr("Review status of %1 (your session)").arg(unit));
  }

  std::set<advisor::ServiceTarget> services(report_.restart_services.begin(), report_.restart_services.end());
  std::erase_if(services, [&failed](const auto& target) {
    return failed.contains(target) || !advisor::isLiteralServiceUnit(target.unit);
  });
  const auto addServices = [&add, &services](advisor::Scope scope) {
    for (const auto& target : services) {
      if (target.scope != scope) {
        continue;
      }
      auto unit = QString::fromStdString(target.unit);
      if (unit.contains(u'\\')) {
        unit = QStringLiteral("'%1'").arg(unit);
      }
      const auto command = scope == advisor::Scope::System ? QStringLiteral("sudo systemctl restart -- %1").arg(unit)
                                                           : QStringLiteral("systemctl --user restart -- %1").arg(unit);
      add(command, command);
    }
  };
  const auto hasServices = [&services](advisor::Scope scope) {
    return std::ranges::find(services, scope, &advisor::ServiceTarget::scope) != services.end();
  };
  if (hasServices(advisor::Scope::System)) {
    add(tr("System services"), {}, true);
    addServices(advisor::Scope::System);
  }
  const bool user_services = hasServices(advisor::Scope::User);
  if (user_services || !report_.reopen_apps.empty()) {
    add(tr("Your session"), {}, true);
  }
  if (user_services) {
    add(tr("Run these commands from the affected user's session."));
    addServices(advisor::Scope::User);
  }
  for (const auto& app : report_.reopen_apps) {
    add(tr("Close and reopen %1").arg(QString::fromStdString(app.name)));
  }
  const auto fallback = tr("Process still using replaced files");
  if (headline() != fallback &&
      std::ranges::any_of(report_.affected_processes, [](const auto& process) { return !process.resolved; })) {
    add(fallback);
  }
  return rows;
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
  for (const auto& process : report_.affected_processes) {
    if (process.resolved) {
      continue;
    }
    const auto explanation = tr("%1 (PID %2) — %3")
                                 .arg(QString::fromStdString(process.name))
                                 .arg(process.pid)
                                 .arg(QString::fromStdString(process.file));
    rows.push_back(QVariantMap{
        {QStringLiteral("kind"), QStringLiteral("finding")},
        {QStringLiteral("text"), tr("Process still using replaced files")},
        {QStringLiteral("explanation"), explanation},
    });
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
