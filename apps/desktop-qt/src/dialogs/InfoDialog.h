#pragma once

#include <QDialog>
#include <QString>
#include <functional>

class KeymapManager;

class InfoDialog : public QDialog {
    Q_OBJECT
public:
    static void showShortcuts(const KeymapManager &keymap, QWidget *parent = nullptr);
    static void showSearchHelp(QWidget *parent = nullptr, std::function<void(const QString &)> onApplySyntax = {});
    static void showAbout(QWidget *parent = nullptr);
};
