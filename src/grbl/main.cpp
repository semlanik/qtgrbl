/*
 * MIT License
 *
 * Copyright (c) 2020 Alexey Edelev <semlanik@gmail.com>
 *
 * This file is part of QtGrbl project https://github.com/semlanik/qtgrbl
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy of this
 * software and associated documentation files (the "Software"), to deal in the Software
 * without restriction, including without limitation the rights to use, copy, modify,
 * merge, publish, distribute, sublicense, and/or sell copies of the Software, and
 * to permit persons to whom the Software is furnished to do so, subject to the following
 * conditions:
 *
 * The above copyright notice and this permission notice shall be included in all copies
 * or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR
 * PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE
 * FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR
 * OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
 * DEALINGS IN THE SOFTWARE.
 */
#include <QFontDatabase>
#include <QGuiApplication>
#include <QIcon>
#include <QQmlApplicationEngine>
#include <QQuickStyle>

#include "grblconnection.h"
#include "grblconsole.h"
#include "grblengine.h"
#include "grbllanguage.h"
#include "machine/machinebackendhost.h"
#include "machine/machinebackendregistry.h"

int main(int argc, char *argv[])
{
    QGuiApplication app(argc, argv);
    QIcon appIcon;
    for (const int size : { 16, 32, 48, 64, 128, 256 }) {
        appIcon.addFile(QStringLiteral(":/qtgrbl/res/icon/qtgrbl-%1.png").arg(size),
                        QSize(size, size));
    }
    app.setWindowIcon(appIcon);
    for (const auto *font : { "DSEG14.ttf", "IBMPlexMono-Regular.ttf", "IBMPlexMono-Medium.ttf",
                              "IBMPlexMono-SemiBold.ttf", "ArchitectsDaughter-Regular.ttf" })
        QFontDatabase::addApplicationFont(QStringLiteral(":/qtgrbl/fonts/")
                                          + QLatin1StringView(font));
    // Blueprint drawing style; controls it does not define fall back to Basic.
    QQuickStyle::setStyle(QStringLiteral("Blueprint"));
    // All talking to the controller runs in its own thread: the backend and
    // its transport (jobs, probing, stops, polling), so a busy GUI never
    // delays a stop or a deadline. The GUI side follows it through queued
    // signals: the engine, the port for QML, the console and the firmware
    // choice (the host attaches them all).
    QtGrbl::registerMachineTypes();
    QtGrbl::MachineBackendHost host;
    host.setFacades(QtGrbl::GrblEngine::instance(), QtGrbl::GrblConnection::instance(),
                    QtGrbl::GrblConsole::instance());
    host.start(QtGrbl::MachineBackendRegistry::create(QStringLiteral("grbl-family")));
    // Static destructors run after the event loop, too late to send anything:
    // leave a moving machine safe and close the port now, then join the thread.
    QObject::connect(&app, &QCoreApplication::aboutToQuit, &host,
                     &QtGrbl::MachineBackendHost::shutdown);
    app.setFont(QFont("IBM Plex Mono", 10));

    // The saved language, else the system's; switchable at runtime.
    QtGrbl::GrblLanguage::instance()->initialize();

    QQmlApplicationEngine engine;
    QtGrbl::GrblLanguage::instance()->setEngine(&engine);
    QObject::connect(
        &engine, &QQmlApplicationEngine::objectCreationFailed, &app,
        []() { QCoreApplication::exit(-1); }, Qt::QueuedConnection);
    engine.loadFromModule("QtGrbl", "Main");
    return app.exec();
}
