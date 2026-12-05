pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import HolonightPackages

// Common detail layout; callers supply only the fields and sections specific to their page.
ColumnLayout {
    id: root

    required property string name
    required property string sourceLabel
    required property string repository
    required property var metadataRows
    required property string description
    property url iconSource
    property string originLabel: ""
    property string trust: "distribution"
    property bool showActions: true
    property bool showInstalledIndicator: true
    property string actionKind: "remove"
    property bool showMoreOptions: true
    property TransactionController transactionController: null
    property Component extraSections: null
    property Component footerContent: null

    spacing: 16

    PackageDetailHeader {
        name: root.name
        iconSource: root.iconSource
        originLabel: root.originLabel
        trust: root.trust
        sourceLabel: root.sourceLabel
        repository: root.repository
        showActions: root.showActions
        showInstalledIndicator: root.showInstalledIndicator
        actionKind: root.actionKind
        showMoreOptions: root.showMoreOptions
        transactionController: root.transactionController
        Layout.fillWidth: true
        Layout.leftMargin: 16
        Layout.rightMargin: 16
        Layout.topMargin: 16
    }

    PackageDetailMetadataRows {
        rows: root.metadataRows
        Layout.fillWidth: true
        Layout.leftMargin: 16
        Layout.rightMargin: 16
    }

    PackageDetailDescription {
        description: root.description
        Layout.fillWidth: true
        Layout.leftMargin: 16
        Layout.rightMargin: 16
    }

    Loader {
        active: root.extraSections !== null
        sourceComponent: root.extraSections
        Layout.fillWidth: true
        Layout.leftMargin: 16
        Layout.rightMargin: 16
        Layout.bottomMargin: root.footerContent === null ? 16 : 0
    }

    Loader {
        active: root.footerContent !== null
        sourceComponent: root.footerContent
        Layout.fillWidth: true
        Layout.leftMargin: 16
        Layout.rightMargin: 16
        Layout.bottomMargin: 16
    }
}
