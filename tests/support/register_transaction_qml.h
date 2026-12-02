#pragma once

#include "AdvisorController.h"
#include "AdvisorReportView.h"
#include "TransactionController.h"
#include "TransactionRowModel.h"

#include <QtQml/qqml.h>

inline void registerTransactionQml() {
  qmlRegisterUncreatableType<TransactionController>("HolonightPackages", 1, 0, "TransactionController",
                                                    QStringLiteral("Provided by the test"));
  qmlRegisterUncreatableType<TransactionRowModel>("HolonightPackages", 1, 0, "TransactionRowModel",
                                                  QStringLiteral("Provided by the test"));
  qmlRegisterUncreatableType<AdvisorController>("HolonightPackages", 1, 0, "AdvisorController",
                                                QStringLiteral("Provided by the test"));
  qmlRegisterUncreatableType<AdvisorReportView>("HolonightPackages", 1, 0, "AdvisorReportView",
                                                QStringLiteral("Provided by the test"));
}
