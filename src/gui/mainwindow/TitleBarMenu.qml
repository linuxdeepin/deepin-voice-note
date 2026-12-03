import QtQuick 2.15
import VNote 1.0
import org.deepin.dtk 1.0

Menu {
    Accessible.name: "TitleBarMenu"
    Accessible.role: Accessible.PopupMenu
    signal openPrivacy
    signal openSetting

    width: 200
    x: 0
    y: 0

    MenuItem {
        Accessible.name: "SettingsMenuItem"
        Accessible.onPressAction: settingsControl.triggered()
        id: settingsControl

        text: qsTr("Settings")

        onTriggered: {
            openSetting();
            // if (settingDlgLoader.status === Loader.Null)
            //     settingDlgLoader.setSource("../dialog/SettingDialog.qml");
            // if (settingDlgLoader.status === Loader.Ready)
            //     settingDlgLoader.item.show();
        }
    }

    MenuItem {
        Accessible.name: "PrivacyPolicyMenuItem"
        Accessible.onPressAction: privacyBtn.triggered()
        id: privacyBtn

        text: qsTr("Privacy Policy")

        onTriggered: {
            openPrivacy();
        }
    }

    MenuSeparator {
    }

    ThemeMenu {
        width: 200
    }

    MenuSeparator {
    }

    HelpAction {
    }

    AboutAction {
        aboutDialog: AboutDialog {
            companyLogo: "deepin-voice-note"
            description: qsTr("Voice Notes is a lightweight memo tool to make text notes and voice recordings.")
            productIcon: "deepin-voice-note"
            productName: qsTr("Voice Note")
            version: Qt.application.version
            websiteLink: DTK.deepinWebsiteLink
            websiteName: DTK.deepinWebsiteName

            header: DialogTitleBar {
                enableInWindowBlendBlur: false
                Accessible.name: "DialogTitleBar_2"
            }
        }
    }

    MenuItem {
        Accessible.name: "ExitMenuItem"
        Accessible.onPressAction: exitControl.triggered()
        id: exitControl
        text: qsTr("Exit")
        onTriggered: {
            var win = ApplicationWindow.window;
            if (win) {
                win.close();
            }
        }
    }
}
