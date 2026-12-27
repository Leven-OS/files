// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "drives.h"
#include "spots.h"
#include "previews.h"
#include "work.h"
#include "folder.h"
#include "sharing.h"
#include "launches.h"
#include "selection.h"
#include <KWindowSystem>
#include <poppler-qt6.h>
#include <cstdlib>
#include <QTimer>

int main(int argc, char **argv)
{
    return runApp(argc, argv, "files", "FilesApp", [](QApplication &app, QQmlApplicationEngine &engine) {

        auto *work = new Work(&app);
        auto *spots = new Spots(new Drives(false, &app), &app);
        auto *folder = new Folder(work, spots, &app);
        qmlRegisterSingletonInstance("FilesApp.Core", 1, 0, "Work", work);
        qmlRegisterSingletonInstance("FilesApp.Core", 1, 0, "Spots", spots);
        qmlRegisterSingletonInstance("FilesApp.Core", 1, 0, "Folder", folder);
        auto *sharing = new Sharing(&app);
        qmlRegisterSingletonInstance("FilesApp.Core", 1, 0, "Sharing", sharing);
        // "Send to" menu needs names, the window does not wait for them
        QTimer::singleShot(600, sharing, &Sharing::wake);
        engine.addImageProvider(QStringLiteral("preview"), new Previews);
        QStringList arguments = app.arguments().mid(1);
        const bool isSelecting = arguments.removeAll(QStringLiteral("--selection")) > 0;
        auto *selection = new Selection(folder, isSelecting, &app);
        qmlRegisterSingletonInstance("FilesApp.Core", 1, 0, "Selection", selection);
        if (isSelecting) {
            // Keeps its own size, the picker window is usually smaller than Files
            app.setApplicationName(app.applicationName() + QStringLiteral(".selection"));
            // The asking program waits for us to exit; memory cleanup would delay over a second
            QObject::connect(&app, &QCoreApplication::aboutToQuit, &app, [] { std::_Exit(0); });
            QObject::connect(&engine, &QQmlApplicationEngine::objectCreated, &app, [selection](QObject *o) {
                if (auto *window = qobject_cast<QWindow *>(o); window && !selection->owner().isEmpty())
                    KWindowSystem::setMainWindow(window, selection->owner());
            });
        }
        Poppler::setDebugErrorFunction([](const QString &, const QVariant &) {}, {});
        folder->begin(arguments);
    });
}
