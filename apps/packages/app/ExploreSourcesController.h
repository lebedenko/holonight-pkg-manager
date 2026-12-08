#pragma once

#include "RemoteResultsModel.h"
#include "SourceListModel.h"
#include "holonight_packages_application/remote_package_source.h"
#include "holonight_packages_domain/external_source.h"

#include <QHash>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>
#include <QtQmlIntegration/qqmlintegration.h>

#include <chrono>
#include <optional>

class LinkOpener;
class SourcesClient;

// external-sources-aur (DESIGN 5.7, 6.2, 6.3, REQ-F-025, REQ-F-028, REQ-F-034, REQ-F-041, REQ-F-042): the Explore glue
// for remote sources. ExploreModel stays the in-process searcher of "repositories"; this controller only acts while a
// remote source is selected. It keeps the last result set of each source while the page exists (never on disk), so
// switching back to a source shows it without a call when the query is unchanged.
class ExploreSourcesController : public QObject {
  Q_OBJECT
  QML_ELEMENT
  QML_UNCREATABLE("ExploreSourcesController is provided by the application")
  Q_PROPERTY(SourceListModel* sources READ sources CONSTANT)
  Q_PROPERTY(RemoteResultsModel* results READ results CONSTANT)
  Q_PROPERTY(QString currentSource READ currentSource NOTIFY currentSourceChanged)
  Q_PROPERTY(QString currentLabel READ currentLabel NOTIFY currentSourceChanged)
  Q_PROPERTY(bool localSelected READ localSelected NOTIFY currentSourceChanged)
  Q_PROPERTY(QString trustNotice READ trustNotice NOTIFY currentSourceChanged)
  Q_PROPERTY(QString installNote READ installNote NOTIFY currentSourceChanged)
  // The remote source can install its records (aur-build-workflow REQ-F-052): Explore offers Install through builds.
  Q_PROPERTY(bool canInstall READ canInstall NOTIFY currentSourceChanged)
  Q_PROPERTY(State state READ state NOTIFY stateChanged)
  Q_PROPERTY(QString stateText READ stateText NOTIFY stateChanged)
  Q_PROPERTY(QString errorMessage READ errorMessage NOTIFY stateChanged)
  Q_PROPERTY(QString retryAtText READ retryAtText NOTIFY stateChanged)
  Q_PROPERTY(int currentRow READ currentRow NOTIFY currentRecordChanged)
  Q_PROPERTY(QVariantMap currentRecord READ currentRecord NOTIFY currentRecordChanged)
  Q_PROPERTY(QVariantList facts READ facts NOTIFY currentRecordChanged)
  Q_PROPERTY(bool detailsLoading READ detailsLoading NOTIFY currentRecordChanged)

 public:
  enum class State : quint8 { Idle, TooShort, Loading, Results, NoMatches, Error, RateLimited };
  Q_ENUM(State)

  static constexpr int kMinQueryLength = 2;  // the service enforces the same minimum (REQ-F-025)

  struct Timing {
    std::chrono::milliseconds search_debounce{400};  // REQ-F-026
    std::chrono::milliseconds details_delay{250};    // DESIGN 6.3
  };

  ExploreSourcesController(SourcesClient* client, LinkOpener* opener, Timing timing, QObject* parent = nullptr);
  ExploreSourcesController(SourcesClient* client, LinkOpener* opener, QObject* parent = nullptr)
      : ExploreSourcesController(client, opener, Timing{}, parent) {}
  ~ExploreSourcesController() override;
  ExploreSourcesController(const ExploreSourcesController&) = delete;
  ExploreSourcesController& operator=(const ExploreSourcesController&) = delete;
  ExploreSourcesController(ExploreSourcesController&&) = delete;
  ExploreSourcesController& operator=(ExploreSourcesController&&) = delete;

  [[nodiscard]] SourceListModel* sources() const { return sources_; }
  [[nodiscard]] RemoteResultsModel* results() const { return results_; }
  [[nodiscard]] QString currentSource() const { return current_; }
  [[nodiscard]] QString currentLabel() const;
  [[nodiscard]] bool localSelected() const;
  [[nodiscard]] QString trustNotice() const;
  [[nodiscard]] QString installNote() const;
  [[nodiscard]] bool canInstall() const;
  [[nodiscard]] State state() const { return state_; }
  [[nodiscard]] QString stateText() const;
  [[nodiscard]] QString errorMessage() const { return error_message_; }
  [[nodiscard]] QString retryAtText() const;
  [[nodiscard]] int currentRow() const { return current_row_; }
  [[nodiscard]] QVariantMap currentRecord() const { return current_record_; }
  [[nodiscard]] QVariantList facts() const { return facts_; }
  [[nodiscard]] bool detailsLoading() const { return details_token_ != 0; }

  // The Explore page was opened (REQ-F-053).
  Q_INVOKABLE void activate();
  // The shared search text of the page (ExploreModel::searchText).
  Q_INVOKABLE void setQuery(const QString& text);
  Q_INVOKABLE void select(const QString& source_id);
  Q_INVOKABLE void retry();
  Q_INVOKABLE void selectRow(int row);
  Q_INVOKABLE bool openLink(const QString& url);

 signals:
  void currentSourceChanged();
  void stateChanged();
  void currentRecordChanged();

 private:
  struct SourceResults {
    QString query;
    State state = State::Idle;
    std::optional<holonight_packages_domain::ExternalSearchResult> result;
    QString error_message;
    std::optional<std::int64_t> retry_at;
  };

  [[nodiscard]] std::optional<holonight_packages_domain::SourceDescriptor> currentDescriptor() const;
  [[nodiscard]] QString trimmedQuery() const { return query_.trimmed(); }
  void applyQuery();
  void startSearch();
  void show(const SourceResults& stored);
  void setState(State state, QString error_message = {}, std::optional<std::int64_t> retry_at = {});
  void clearRecord();
  void startDetails();
  void onSearchFinished(quint64 token, const holonight_packages_application::SearchOutcome& outcome);
  void onDetailsFinished(quint64 token, const holonight_packages_application::DetailsOutcome& outcome);
  void onSourcesChanged();

  QPointer<SourcesClient> client_;
  QPointer<LinkOpener> opener_;
  SourceListModel* sources_;
  RemoteResultsModel* results_;
  QString current_;
  QString query_;
  State state_ = State::Idle;
  QString error_message_;
  std::optional<std::int64_t> retry_at_;
  QHash<QString, SourceResults> stored_;
  QTimer search_timer_;
  QTimer details_timer_;
  quint64 search_token_ = 0;
  QString search_source_;
  QString search_query_;
  int current_row_ = -1;
  QVariantMap current_record_;
  QVariantList facts_;
  quint64 details_token_ = 0;
  QHash<QString, QVariantList> details_cache_;  // record id -> facts, for the shown result set only
};
