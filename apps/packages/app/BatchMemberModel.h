#pragma once

#include "holonight_packages_domain/batch_types.h"

#include <QAbstractListModel>
#include <QVariantMap>
#include <QtQmlIntegration/qqmlintegration.h>

#include <cstdint>
#include <string>
#include <vector>

// aur-bulk-update DESIGN 5.4: the members of the batch shown, for the summary, the progress, the install and the result
// pages: state, reason text and versions, the member that builds now, and on the install step its check and whether a
// rejected preview named it. Texts that the service produced are shown as plain text.
class BatchMemberModel : public QAbstractListModel {
  Q_OBJECT
  QML_ELEMENT
  QML_UNCREATABLE("BatchMemberModel is provided by BatchController")
  Q_PROPERTY(int count READ count NOTIFY countChanged)
  // The number of members in each state, by state name, for the section lists of the pages.
  Q_PROPERTY(QVariantMap stateCounts READ stateCounts NOTIFY membersChanged)

 public:
  // NOLINTNEXTLINE(cppcoreguidelines-use-enum-class): Qt model role constants.
  enum Role : std::uint16_t {
    PkgbaseRole = Qt::UserRole + 1,
    PkgnamesRole,
    StateRole,  // "memberState": the state name (Item.state is not shadowed)
    StateTextRole,
    ReasonTextRole,
    InstalledVersionRole,
    NewVersionRole,
    CurrentRole,
    CheckedRole,
    FlaggedRole,
  };

  explicit BatchMemberModel(QObject* parent = nullptr);

  void setMembers(const holonight_packages_domain::BatchSummary& batch, const std::vector<std::string>& checked,
                  const std::vector<std::string>& flagged);
  // The install step's check of a built member; the flow decides.
  Q_INVOKABLE void setChecked(int row, bool checked);

  [[nodiscard]] int rowCount(const QModelIndex& parent = QModelIndex()) const override;
  [[nodiscard]] QVariant data(const QModelIndex& index, int role) const override;
  [[nodiscard]] QHash<int, QByteArray> roleNames() const override;
  [[nodiscard]] int count() const { return static_cast<int>(rows_.size()); }
  [[nodiscard]] QVariantMap stateCounts() const;
  // The GUI's text of a member state.
  [[nodiscard]] static QString stateText(holonight_packages_domain::MemberState state);

 signals:
  void countChanged();
  void membersChanged();
  void checkRequested(const QString& pkgbase, bool checked);

 private:
  struct Row {
    holonight_packages_domain::MemberSummary member;
    bool current = false;
    bool checked = false;
    bool flagged = false;

    bool operator==(const Row&) const = default;
  };

  std::vector<Row> rows_;
};
