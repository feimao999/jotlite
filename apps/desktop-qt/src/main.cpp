#include <QApplication>
#include <QDir>
#include <QMessageBox>
#include <QStandardPaths>

#include "MainWindow.h"
#include "core/JotClient.h"
#include "core/ThemeManager.h"

static QString resolveDataDir() {
    const QString envOverride = qEnvironmentVariable("JOTLITE_DATA_DIR").trimmed();
    if (!envOverride.isEmpty()) {
        return envOverride;
    }
    // Share the exact same AppData folder as JotLite Desktop (`io.github.feimao999.jotlite`)
    // so existing notes, settings, sync tokens, and resources load seamlessly with zero migration!
    const QString base = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
    return QDir(base).filePath(QStringLiteral("io.github.feimao999.jotlite"));
}

int main(int argc, char *argv[]) {
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("JotLite"));
    app.setOrganizationName(QStringLiteral("JotLite"));
    app.setApplicationVersion(QStringLiteral("0.3.0"));
    app.setWindowIcon(QIcon(QStringLiteral(":/icon.png")));
    app.setQuitOnLastWindowClosed(false);
    ThemeManager::registerBundledFonts();
    QFont uiFont = ThemeManager::editorFont(QString(), 12);
    app.setFont(uiFont);

    JotClient client;
    QString err;
    const QString dataDir = resolveDataDir();
    if (!client.open(dataDir, &err)) {
        QMessageBox::critical(
            nullptr,
            QStringLiteral("JotLite 启动失败"),
            QStringLiteral("无法打开本地数据库 (%1):\n%2").arg(dataDir, err)
        );
        return 1;
    }

    MainWindow win(&client);
    if (!win.shouldStartMinimized()) {
        win.show();
    }

    const int code = app.exec();
    client.close();
    return code;
}
