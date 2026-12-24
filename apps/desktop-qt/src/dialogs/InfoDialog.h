#pragma once

#include <QDialog>

class KeymapManager;

class InfoDialog : public QDialog {
    Q_OBJECT
public:
    static void showShortcuts(const KeymapManager &keymap, QWidget *parent = nullptr);
    static void showAbout(QWidget *parent = nullptr);
};
