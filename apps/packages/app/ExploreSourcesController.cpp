#include "ExploreSourcesController.h"

#include "LinkOpener.h"
#include "RemoteResultsModel.h"
#include "SourceListModel.h"
#include "SourcesClient.h"

#include <QDateTime>
#include <QLocale>
#include <QUrl>

#include <utility>

using holonight_packages_domain::RecordExtra;
using holonight_packages_domain::SourceDescriptor;
using holonight_packages_domain::SourceErrorCode;

ExploreSourcesController::ExploreSourcesController(SourcesClient* client, LinkOpener* opener, Timing timing,
                                                   QObject* parent)
    : QObject(parent),
      client_(client),
      opener_(opener),
      sources_(new SourceListModel(client, this)),
      results_(new RemoteResultsModel(this)),
      current_(QString::fromLatin1(SourceListModel::kRepositoriesId.data(),
                                   static_cast<qsizetype>(SourceListModel::kRepositoriesId.size()))) {
  search_timer_.setSingleShot(true);
  search_timer_.setInterval(timing.search_debounce);
  connect(&search_timer_, &QTimer::timeout, this, &ExploreSourcesController::startSearch);
  details_timer_.setSingleShot(true);
  details_timer_.setInterval(timing.details_delay);
  connect(&details_timer_, &QTimer::timeout, this, &ExploreSourcesController::startDetails);
  connect(sources_, &SourceListModel::sourcesChanged, this, &ExploreSourcesController::onSourcesChanged);
  if (client_) {
    connect(client_, &SourcesClient::searchFinished, this, &ExploreSourcesController::onSearchFinished);
    connect(client_, &SourcesClient::detailsFinished, this, &ExploreSourcesController::onDetailsFinished);
  }
}

ExploreSourcesController::~ExploreSourcesController() = default;

std::optional<SourceDescriptor> ExploreSourcesController::currentDescriptor() const {
  return sources_->find(current_.toStdString());
}

QString ExploreSourcesController::currentLabel() const {
  const auto descriptor = currentDescriptor();
  return descriptor ? QString::fromStdString(descriptor->label) : QString();
}

bool ExploreSourcesController::localSelected() const {
  const auto descriptor = currentDescriptor();
  return !descriptor || !descriptor->remote;
}

QString ExploreSourcesController::trustNotice() const {
  const auto descriptor = currentDescriptor();
  return descriptor && descriptor->remote ? QString::fromStdString(descriptor->trust_notice) : QString();
}

QString ExploreSourcesController::installNote() const {
  const auto descriptor = currentDescriptor();
  return descriptor && descriptor->remote && !descriptor->can_install ? QString::fromStdString(descriptor->install_note)
                                                                      : QString();
}

bool ExploreSourcesController::canInstall() const {
  const auto descriptor = currentDescriptor();
  return descriptor && descriptor->remote && descriptor->can_install;
}

QString ExploreSourcesController::retryAtText() const {
  if (!retry_at_) {
    return {};
  }
  return QLocale().toString(QDateTime::fromSecsSinceEpoch(*retry_at_).time(), QLocale::ShortFormat);
}

QString ExploreSourcesController::stateText() const {
  const QString label = currentLabel();
  switch (state_) {
    case State::Idle:
      return QStringLiteral("Enter a search term to search %1.").arg(label);
    case State::TooShort:
      return QStringLiteral("Enter at least %1 characters to search %2.").arg(kMinQueryLength).arg(label);
    case State::Loading:
      return QStringLiteral("Searching %1…").arg(label);
    case State::Error:
      return QStringLiteral("Couldn't search %1").arg(label);
    case State::RateLimited:
      return QStringLiteral("%1 is limiting requests. Try again after %2.").arg(label, retryAtText());
    case State::NoMatches:
      return QStringLiteral("No packages match '%1' in %2.").arg(trimmedQuery(), label);
    case State::Results:
      return {};
  }
  return {};
}

void ExploreSourcesController::activate() {
  if (client_) {
    client_->activate();
  }
}

void ExploreSourcesController::setQuery(const QString& text) {
  if (text == query_) {
    return;
  }
  query_ = text;
  if (!localSelected()) {
    applyQuery();
  }
}

void ExploreSourcesController::select(const QString& source_id) {
  const auto descriptor = sources_->find(source_id.toStdString());
  if (source_id == current_ || !descriptor || !descriptor->available) {
    return;
  }
  search_timer_.stop();
  current_ = source_id;
  clearRecord();
  emit currentSourceChanged();
  if (!descriptor->remote) {
    results_->clear();
    setState(State::Idle);
    return;
  }
  const auto stored = stored_.constFind(current_);
  if (stored != stored_.cend() && stored->query == trimmedQuery() && stored->state != State::Loading) {
    show(*stored);  // the last result set of this source, without a call (REQ-F-028)
    return;
  }
  results_->clear();
  applyQuery();
}

void ExploreSourcesController::applyQuery() {
  const QString trimmed = trimmedQuery();
  search_timer_.stop();
  search_token_ = 0;  // a reply to an earlier query is stale from now on
  if (trimmed.isEmpty()) {
    clearRecord();
    results_->clear();
    setState(State::Idle);
    return;
  }
  if (trimmed.size() < kMinQueryLength) {
    clearRecord();
    results_->clear();
    setState(State::TooShort);  // at once, with no call
    return;
  }
  const auto stored = stored_.constFind(current_);
  if (stored != stored_.cend() && stored->query == trimmed &&
      (stored->state == State::Results || stored->state == State::NoMatches)) {
    show(*stored);
    return;
  }
  search_timer_.start();
}

void ExploreSourcesController::startSearch() {
  if (!client_ || localSelected()) {
    return;
  }
  search_source_ = current_;
  search_query_ = trimmedQuery();
  clearRecord();
  results_->clear();
  setState(State::Loading);
  stored_.insert(current_, SourceResults{.query = search_query_, .state = State::Loading});
  search_token_ = client_->search(search_source_, search_query_);
}

void ExploreSourcesController::retry() {
  if ((state_ == State::Error || state_ == State::RateLimited) && !localSelected()) {
    startSearch();
  }
}

void ExploreSourcesController::onSearchFinished(quint64 token,
                                                const holonight_packages_application::SearchOutcome& outcome) {
  if (token == 0 || token != search_token_) {
    return;  // stale: a newer query or another source took over
  }
  search_token_ = 0;
  SourceResults stored{.query = search_query_};
  if (!outcome) {
    if (outcome.error().code == SourceErrorCode::Superseded) {
      return;
    }
    const bool limited = outcome.error().code == SourceErrorCode::RateLimited;
    stored.state = limited ? State::RateLimited : State::Error;
    stored.error_message = QString::fromStdString(outcome.error().message);
    stored.retry_at = outcome.error().retry_at;
  } else {
    stored.result = *outcome;
    stored.state = outcome->records.empty() ? State::NoMatches : State::Results;
  }
  stored_.insert(search_source_, stored);
  if (search_source_ == current_) {
    show(stored);
  }
}

void ExploreSourcesController::show(const SourceResults& stored) {
  details_cache_.clear();
  clearRecord();
  if (stored.result) {
    results_->setResult(*stored.result, currentLabel());
  } else {
    results_->clear();
  }
  setState(stored.state, stored.error_message, stored.retry_at);
}

void ExploreSourcesController::setState(State state, QString error_message, std::optional<std::int64_t> retry_at) {
  state_ = state;
  error_message_ = std::move(error_message);
  retry_at_ = retry_at;
  emit stateChanged();
}

void ExploreSourcesController::clearRecord() {
  details_timer_.stop();
  details_token_ = 0;
  if (current_row_ < 0 && current_record_.isEmpty() && facts_.isEmpty()) {
    return;
  }
  current_row_ = -1;
  current_record_.clear();
  facts_.clear();
  emit currentRecordChanged();
}

void ExploreSourcesController::selectRow(int row) {
  details_timer_.stop();
  details_token_ = 0;
  current_record_ = results_->rowMap(row);
  current_row_ = current_record_.isEmpty() ? -1 : row;
  facts_.clear();
  const QString record_id = current_record_.value(QStringLiteral("recordId")).toString();
  const auto descriptor = currentDescriptor();
  if (!record_id.isEmpty() && descriptor && descriptor->has_details) {
    if (const auto cached = details_cache_.constFind(record_id); cached != details_cache_.cend()) {
      facts_ = *cached;  // arrow-key browsing does not spend the budget twice
    } else {
      details_timer_.start();
    }
  }
  emit currentRecordChanged();
}

void ExploreSourcesController::startDetails() {
  const QString record_id = current_record_.value(QStringLiteral("recordId")).toString();
  if (!client_ || record_id.isEmpty()) {
    return;
  }
  details_token_ = client_->details(current_, record_id);
  emit currentRecordChanged();
}

void ExploreSourcesController::onDetailsFinished(quint64 token,
                                                 const holonight_packages_application::DetailsOutcome& outcome) {
  if (token == 0 || token != details_token_) {
    return;
  }
  details_token_ = 0;
  if (outcome) {
    QVariantList facts;
    for (const RecordExtra& extra : outcome->extras) {
      facts.push_back(QVariantMap{
          {QStringLiteral("key"), QString::fromStdString(extra.key)},
          {QStringLiteral("label"), QString::fromStdString(extra.label)},
          {QStringLiteral("value"), QString::fromStdString(extra.value)},
      });
    }
    facts_ = facts;
    details_cache_.insert(current_record_.value(QStringLiteral("recordId")).toString(), facts);
  }
  emit currentRecordChanged();
}

bool ExploreSourcesController::openLink(const QString& url) {
  return opener_ && opener_->openIfHttps(QUrl(url, QUrl::StrictMode));
}

void ExploreSourcesController::onSourcesChanged() {
  const auto descriptor = currentDescriptor();
  if (!descriptor || !descriptor->available) {
    // DESIGN 6.4: a selected source that disappeared or became unavailable falls back to repositories.
    search_timer_.stop();
    search_token_ = 0;
    current_ = QString::fromLatin1(SourceListModel::kRepositoriesId.data(),
                                   static_cast<qsizetype>(SourceListModel::kRepositoriesId.size()));
    clearRecord();
    results_->clear();
    setState(State::Idle);
  }
  emit currentSourceChanged();
}
