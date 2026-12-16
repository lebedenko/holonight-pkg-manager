#include "BuildJournal.h"

#include <QDebug>
#include <QString>
#include <QtLogging>

void writeBatchJournalLine(const std::string& line) { qInfo().noquote() << QString::fromStdString(line); }

void QtBuildJournal::write(const holonight_packages_domain::BuildJournalEntry& entry) {
  qInfo().noquote() << QString::fromStdString(holonight_packages_domain::buildJournalLine(entry));
}
