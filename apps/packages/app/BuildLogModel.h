#pragma once

#include "holonight_packages_domain/build_pipeline.h"

#include <QAbstractListModel>
#include <QString>
#include <QtQmlIntegration/qqmlintegration.h>

#include <cstdint>
#include <deque>

// aur-build-workflow DESIGN 4.7, 5.7: the build log as the GUI shows it. A bounded mirror of the service buffer (at
// most 5 000 lines and 1 MiB, REQ-NF-003): LogLine signals are applied by sequence number; a gap is reported with
// gapDetected(after) and refilled by Attach(after) (REQ-F-035, REQ-F-038); the lines that are not shown give the text
// "N earlier lines are not shown". Line texts are data and are shown as plain text (REQ-F-061).
class BuildLogModel : public QAbstractListModel {
  Q_OBJECT
  QML_ELEMENT
  QML_UNCREATABLE("BuildLogModel is provided by the application")
  Q_PROPERTY(int count READ count NOTIFY countChanged)
  Q_PROPERTY(QString earlierLinesText READ earlierLinesText NOTIFY earlierLinesChanged)

 public:
  static constexpr std::size_t kMaxLines = 5000;
  static constexpr std::uint64_t kMaxBytes = std::uint64_t{1024} * 1024;

  // NOLINTNEXTLINE(cppcoreguidelines-use-enum-class): Qt model role constants.
  enum Role : std::uint16_t { TextRole = Qt::UserRole + 1, SequenceRole };

  explicit BuildLogModel(QObject* parent = nullptr);

  void clear();
  // One LogLine signal. A line after a gap is not added; gapDetected asks for a refill.
  void apply(const holonight_packages_domain::BuildLogLine& line);
  // An Attach reply: the lines after the last one shown, and the count of lines the service no longer holds.
  void refill(const holonight_packages_domain::BuildAttachReply& reply);

  [[nodiscard]] int rowCount(const QModelIndex& parent = QModelIndex()) const override;
  [[nodiscard]] QVariant data(const QModelIndex& index, int role) const override;
  [[nodiscard]] QHash<int, QByteArray> roleNames() const override;
  [[nodiscard]] int count() const { return static_cast<int>(lines_.size()); }
  [[nodiscard]] std::uint64_t lastSequence() const noexcept { return last_; }
  [[nodiscard]] std::uint64_t hiddenLines() const noexcept { return hidden_; }
  [[nodiscard]] QString earlierLinesText() const;

 signals:
  void countChanged();
  void earlierLinesChanged();
  void gapDetected(quint64 after);

 private:
  void append(const holonight_packages_domain::BuildLogLine& line);
  void trim();

  std::deque<holonight_packages_domain::BuildLogLine> lines_;
  std::uint64_t bytes_ = 0;
  std::uint64_t last_ = 0;    // the last sequence number shown
  std::uint64_t hidden_ = 0;  // lines before the first one shown
  bool gap_pending_ = false;
};
