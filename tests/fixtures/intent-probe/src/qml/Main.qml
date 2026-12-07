import QtQuick

// Test fixture: tests/intents-module.mjs asks through the backend and reads `outcome`.
Rectangle {
    id: root
    objectName: "probe.root"
    color: "white"

    readonly property var backend: logos.module("eth_wallet_intent_probe")
    property bool ready: false

    Connections {
        target: logos
        function onViewModuleReadyChanged(moduleName, isReady) {
            if (moduleName === "eth_wallet_intent_probe") root.ready = isReady && root.backend !== null
        }
    }
    Component.onCompleted: root.ready = root.backend !== null && logos.isViewModuleReady("eth_wallet_intent_probe")

    Text {
        objectName: "probe.outcome"
        anchors.centerIn: parent
        textFormat: Text.PlainText
        text: root.ready ? "Outcome: " + root.backend.outcome : "Backend: connecting"
    }
}
