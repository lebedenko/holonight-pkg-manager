pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import Holonight.Controls
import HolonightPackages

PackageDetailFrame {
    id: root

    required property InstalledPackagesFilterModel filterModel
    // Optional TransactionController; null leaves the Remove control disabled.
    property TransactionController transactionController: null
    // Optional (external-sources-aur): opens the links of a foreign package's status; null hides them.
    property LinkOpener linkOpener: null
    // Optional (aur-build-workflow): Update and Rebuild of a foreign package; null hides them.
    property BuildsController buildsController: null

    hasSelection: root.filterModel.currentRow >= 0
    detailContent: detailContentComponent
    // A fully-keyed fallback (not just `{}`) so that PackageDetailHeader/MetadataRows/DependencySections'
    // bindings never see `undefined` for a role -- including during the Loader's activate/deactivate
    // transition, where these bindings can still evaluate once more against the just-cleared value.
    readonly property var emptyPackage: ({
        name: "", sourceLabel: "", originLabel: "", foreignStatus: ({}), repository: "", installDate: new Date(0),
        installedVersion: "",
        sizeLabel: "", installReason: "explicit", description: "", requiredByCount: 0, requiredByList: [],
        optionalDependencies: [], configFileCount: 0,
    })
    readonly property var currentPackage: root.hasSelection ? root.filterModel.currentPackage
                                                             : root.emptyPackage
    readonly property var metadataRows: [
        { label: qsTr("Installed"), value: Qt.formatDateTime(root.currentPackage.installDate, "MMM d, yyyy HH:mm") },
        { label: qsTr("Version"), value: root.currentPackage.installedVersion },
        { label: qsTr("Size"), value: root.currentPackage.sizeLabel },
        { label: qsTr("Reason"), value: root.currentPackage.installReason === "explicit" ? qsTr("Explicit")
                                                                                         : qsTr("Dependency") }
    ]

    Component {
        id: detailContentComponent

        PackageDetailContent {
            name: root.currentPackage.name
            sourceLabel: root.currentPackage.sourceLabel
            repository: root.currentPackage.repository
            metadataRows: root.metadataRows
            description: root.currentPackage.description
            actionKind: "remove"
            transactionController: root.transactionController
            originLabel: root.currentPackage.originLabel ?? ""
            extraSections: Component {
                ColumnLayout {
                    spacing: 16

                    ForeignStatusSection {
                        objectName: "foreignStatusSection"
                        status: root.currentPackage.foreignStatus ?? ({})
                        linkOpener: root.linkOpener
                        packageName: root.currentPackage.name
                        buildsController: root.buildsController
                        Layout.fillWidth: true
                    }

                    PackageDetailDependencySections {
                        description: root.currentPackage.description
                        showDescription: false
                        requiredByCount: root.currentPackage.requiredByCount
                        requiredByList: root.currentPackage.requiredByList
                        optionalDependencies: root.currentPackage.optionalDependencies
                        configFileCount: root.currentPackage.configFileCount
                        Layout.fillWidth: true
                    }
                }
            }

            footerContent: Component {
                PackageDetailFooterLinks {}
            }
        }
    }
}
