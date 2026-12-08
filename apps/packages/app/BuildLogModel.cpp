#include "BuildLogModel.h"

BuildLogModel::BuildLogModel(QObject* parent) : QAbstractListModel(parent) {}

void BuildLogModel::clear() {
  beginResetModel();
  lines_.clear();
  endResetModel();
  bytes_ = 0;
  last_ = 0;
  hidden_ = 0;
  gap_pending_ = false;
  emit countChanged();
  emit earlierLinesChanged();
}

void BuildLogModel::apply(const holonight_packages_domain::BuildLogLine& line) {
  if (line.sequence <= last_) {
    return;  // already shown (a refill and a signal may carry the same line)
  }
  if (line.sequence != last_ + 1) {
    if (!gap_pending_) {
      gap_pending_ = true;
      emit gapDetected(last_);
    }
    return;
  }
  append(line);
  trim();
  emit countChanged();
}

void BuildLogModel::refill(const holonight_packages_domain::BuildAttachReply& reply) {
  gap_pending_ = false;
  bool added = false;
  if (lines_.empty() && last_ == 0 && reply.dropped > 0) {
    hidden_ = reply.dropped;  // the service no longer holds these (REQ-F-035)
    emit earlierLinesChanged();
  }
  for (const auto& line : reply.lines) {
    if (line.sequence <= last_) {
      continue;
    }
    if (line.sequence != last_ + 1 && last_ != 0) {
      hidden_ += line.sequence - last_ - 1;  // lines the service dropped between two shown ones
    } else if (last_ == 0 && line.sequence > 1 && reply.dropped == 0) {
      hidden_ = line.sequence - 1;
    }
    append(line);
    added = true;
  }
  trim();
  if (added) {
    emit countChanged();
    emit earlierLinesChanged();
  }
}

void BuildLogModel::append(const holonight_packages_domain::BuildLogLine& line) {
  const int row = count();
  beginInsertRows(QModelIndex(), row, row);
  lines_.push_back(line);
  bytes_ += line.text.size() + 1;
  last_ = line.sequence;
  endInsertRows();
}

void BuildLogModel::trim() {
  std::size_t excess = 0;
  std::uint64_t bytes = bytes_;
  while (lines_.size() - excess > kMaxLines || (bytes > kMaxBytes && lines_.size() - excess > 1)) {
    bytes -= lines_[excess].text.size() + 1;
    ++excess;
  }
  if (excess == 0) {
    return;
  }
  beginRemoveRows(QModelIndex(), 0, static_cast<int>(excess) - 1);
  lines_.erase(lines_.begin(), lines_.begin() + static_cast<std::ptrdiff_t>(excess));
  endRemoveRows();
  bytes_ = bytes;
  hidden_ += excess;
  emit earlierLinesChanged();
}

QString BuildLogModel::earlierLinesText() const {
  return hidden_ == 0 ? QString() : QStringLiteral("%1 earlier lines are not shown").arg(hidden_);
}

int BuildLogModel::rowCount(const QModelIndex& parent) const { return parent.isValid() ? 0 : count(); }

QVariant BuildLogModel::data(const QModelIndex& index, int role) const {
  if (!index.isValid() || index.row() < 0 || index.row() >= count()) {
    return {};
  }
  const auto& line = lines_[static_cast<std::size_t>(index.row())];
  switch (role) {
    case Qt::DisplayRole:
    case TextRole:
      return QString::fromStdString(line.text);
    case SequenceRole:
      return QVariant::fromValue(static_cast<qulonglong>(line.sequence));
    default:
      return {};
  }
}

QHash<int, QByteArray> BuildLogModel::roleNames() const { return {{TextRole, "text"}, {SequenceRole, "sequence"}}; }
