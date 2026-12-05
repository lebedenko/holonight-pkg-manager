#include "SourcesAdaptor.h"

#include "SourceRegistry.h"
#include "SourcesService.h"

#include <utility>

using holonight_packages_domain::SourceDescriptor;
using holonight_packages_domain::SourceError;

namespace {

QDBusMessage errorReply(const QDBusMessage& message, const SourceError& error) {
  return message.createErrorReply(sources_wire::errorName(error.code), sources_wire::errorMessage(error));
}

}  // namespace

SourcesAdaptor::SourcesAdaptor(QObject* parent, SourcesService* service, SourceRegistry* registry,
                               ConnectionGetter connection)
    : QDBusAbstractAdaptor(parent), service_(service), connection_(std::move(connection)) {
  sources_wire::registerSourcesWireTypes();
  setAutoRelaySignals(false);
  connect(registry, &SourceRegistry::sourcesChanged, this, [this](const std::vector<SourceDescriptor>& descriptors) {
    emit SourcesChanged(sources_wire::toWire(descriptors));
  });
}

QList<sources_wire::SourceDescriptorWire> SourcesAdaptor::ListSources() {
  return sources_wire::toWire(service_->listSources());
}

void SourcesAdaptor::Search(const QString& source, const QString& query, const QDBusMessage& message) {
  message.setDelayedReply(true);
  service_->search(source.toStdString(), query,
                   [connection = connection_, message](holonight_packages_application::SearchOutcome outcome) {
                     connection().send(outcome ? message.createReply(sources_wire::searchResultArguments(*outcome))
                                               : errorReply(message, outcome.error()));
                   });
}

void SourcesAdaptor::Details(const QString& source, const QString& record_id, const QDBusMessage& message) {
  message.setDelayedReply(true);
  service_->details(source.toStdString(), record_id.toStdString(),
                    [connection = connection_, message](holonight_packages_application::DetailsOutcome outcome) {
                      connection().send(outcome ? message.createReply(sources_wire::detailsArguments(*outcome))
                                                : errorReply(message, outcome.error()));
                    });
}
