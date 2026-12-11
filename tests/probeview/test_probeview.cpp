/*
 * MIT License
 *
 * Copyright (c) 2026 Alexey Edelev <semlanik@gmail.com>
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

#include "ProbeControl/grblheightmapsurface.h"
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTemporaryDir>
#include <QtTest>
#include <cstring>
#include <memory>

using namespace QtGrbl;
namespace {
struct Vertex
{
    float position[3];
    float normal[3];
    float heightCoordinate[2];
    float gridCoordinate[2];
};
Vertex vertex(const HeightMapSurface &surface, int index)
{
    Vertex result;
    const auto data = surface.vertexData();
    std::memcpy(&result, data.constData() + index * surface.stride(), sizeof(result));
    return result;
}
bool loadGrid(GrblProbeController &controller, const QJsonArray &heights, double origin = 0,
              int columns = 3, int rows = 2)
{
    QTemporaryDir directory;
    QFile file(directory.filePath("grid.json"));
    if (!file.open(QFile::WriteOnly))
        return false;
    const QJsonObject data{
        { "version",          1                     },
        { "units",            "mm"                  },
        { "x",                origin                },
        { "y",                origin                },
        { "width",            columns - 1           },
        { "height",           rows - 1              },
        { "columns",          columns               },
        { "rows",             rows                  },
        { "referenceZ",       0                     },
        { "workOffset",       QJsonArray{ 0, 0, 0 } },
        { "coordinateSystem", 54                    },
        { "reportScale",      1                     },
        { "heights",          heights               }
    };
    file.write(QJsonDocument(data).toJson());
    file.close();
    return controller.load(QUrl::fromLocalFile(file.fileName()));
}
QJsonArray previewHeights()
{
    QJsonArray heights;
    for (int row = 0; row < 7; ++row)
        for (int col = 0; col < 9; ++col)
            heights.append(0.35 * std::sin(col * 0.6) * std::cos(row * 0.6) + 0.06 * row);
    return heights;
}
} // namespace
class TestProbeView : public QObject
{
    Q_OBJECT
private slots:
    void heatmapAndGrid();
    void flatAndOffsetPrecision();
    void controllerLifetime();
    void qmlView();
    void dragKeepsGrip_data();
    void dragKeepsGrip();
    void renderView();
    void renderDialog();
};
void TestProbeView::heatmapAndGrid()
{
    GrblProbeController controller;
    HeightMapSurface surface;
    surface.setController(&controller);
    QSignalSpy changed(&surface, &HeightMapSurface::dataChanged);
    QVERIFY(loadGrid(controller, { 0, 0.25, 0.5, 0.75, 1, 0.5 }));
    QVERIFY(surface.hasData());
    QCOMPARE(changed.size(), 1);
    QCOMPARE(surface.minimumHeight(), 0.0);
    QCOMPARE(surface.maximumHeight(), 1.0);
    QCOMPARE(surface.surfaceWidth(), 2.0);
    QCOMPARE(surface.surfaceHeight(), 1.0);
    QCOMPARE(surface.vertexData().size(), 6 * qsizetype(sizeof(Vertex)));
    QCOMPARE(surface.indexData().size(), 12 * qsizetype(sizeof(quint32)));
    const float expected[6]{ 0, 0.25, 0.5, 0.75, 1, 0.5 };
    for (int i = 0; i < 6; ++i) {
        const auto v = vertex(surface, i);
        for (int axis = 0; axis < 3; ++axis) {
            QVERIFY(std::isfinite(v.position[axis]));
            QVERIFY(std::isfinite(v.normal[axis]));
        }
        QCOMPARE(v.heightCoordinate[0], expected[i]);
        QCOMPARE(v.gridCoordinate[0], float(i % 3));
        QCOMPARE(v.gridCoordinate[1], float(i / 3));
        QVERIFY(std::abs(std::hypot(v.normal[0], v.normal[1], v.normal[2]) - 1) < 1e-6);
    }
    QCOMPARE(surface.boundsMin(), QVector3D(-1, -0.5, -0.5));
    QCOMPARE(surface.boundsMax(), QVector3D(1, 0.5, 0.5));
    surface.setWireframe(true);
    QCOMPARE(surface.primitiveType(), QQuick3DGeometry::PrimitiveType::Lines);
    const auto indices = surface.indexData();
    QCOMPARE(indices.size(), 14 * qsizetype(sizeof(quint32)));
    // Every segment joins adjacent samples in one row or column; no diagonals.
    for (qsizetype i = 0; i < indices.size(); i += 2 * sizeof(quint32)) {
        quint32 pair[2];
        std::memcpy(pair, indices.constData() + i, sizeof(pair));
        QVERIFY(pair[0] < 6 && pair[1] < 6);
        QVERIFY((pair[1] - pair[0] == 1 && pair[0] / 3 == pair[1] / 3) || pair[1] - pair[0] == 3);
    }
    controller.clear();
    QVERIFY(!surface.hasData());
    QVERIFY(surface.vertexData().isEmpty());
    QVERIFY(surface.indexData().isEmpty());
    QCOMPARE(surface.minimumHeight(), 0.0);
    QCOMPARE(surface.maximumHeight(), 0.0);
    QCOMPARE(surface.surfaceWidth(), 0.0);
    QCOMPARE(surface.boundsMax(), QVector3D());
}
void TestProbeView::flatAndOffsetPrecision()
{
    GrblProbeController controller;
    HeightMapSurface surface;
    surface.setController(&controller);
    QVERIFY(loadGrid(controller, { 12, 12, 12, 12, 12, 12 }));
    for (int i = 0; i < 6; ++i) {
        const auto v = vertex(surface, i);
        QCOMPARE(v.position[2], 0.0f);
        QCOMPARE(v.heightCoordinate[0], 0.5f);
    }
    // Float conversion before centering would erase these millimetre differences.
    constexpr double base = 100000000;
    QVERIFY(loadGrid(controller,
                     { base, base + 0.001, base + 0.002, base + 0.003, base + 0.004, base + 0.005 },
                     base));
    QCOMPARE(vertex(surface, 0).position[0], -1.0f);
    QCOMPARE(vertex(surface, 2).position[0], 1.0f);
    QVERIFY(vertex(surface, 0).position[2] < -0.0024f);
    QVERIFY(vertex(surface, 5).position[2] > 0.0024f);
    for (int i = 1; i < 6; ++i)
        QVERIFY(vertex(surface, i).position[2] > vertex(surface, i - 1).position[2]);
    QCOMPARE(controller.map().value(1, 0), base + 0.001);
    surface.setWireframe(true);
    surface.setWireframe(false);
    QCOMPARE(controller.map().value(1, 0), base + 0.001);
}
void TestProbeView::controllerLifetime()
{
    HeightMapSurface surface;
    {
        auto controller = std::make_unique<GrblProbeController>();
        QVERIFY(loadGrid(*controller, { -2, -1, 0, 1, 2, 0 }));
        surface.setController(controller.get());
        QVERIFY(surface.hasData());
    }
    QVERIFY(surface.controller() == nullptr);
    QVERIFY(!surface.hasData());
    QVERIFY(surface.vertexData().isEmpty());
    QCOMPARE(surface.maximumHeight(), 0.0);
    GrblProbeController next;
    QVERIFY(loadGrid(next, { 3, 3, 3, 3, 3, 3 }));
    surface.setController(&next);
    QVERIFY(surface.hasData());
    surface.setController(nullptr);
    QVERIFY(!surface.hasData());
    next.clear();
    QVERIFY(surface.vertexData().isEmpty());
}
void TestProbeView::qmlView()
{
    QQmlEngine engine;
    QSignalSpy warnings(&engine, &QQmlEngine::warnings);
    QQmlComponent component(&engine, QUrl("qrc:/qt/qml/QtGrbl/ProbeControl/ProbeView.qml"));
    QTRY_VERIFY_WITH_TIMEOUT(component.status() != QQmlComponent::Loading, 5000);
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    GrblProbeController controller;
    std::unique_ptr<QObject> view(component.createWithInitialProperties({
        { "controller", QVariant::fromValue(&controller) }
    }));
    QVERIFY2(view != nullptr, qPrintable(component.errorString()));
    QVERIFY(loadGrid(controller, { -1, 0, 1, 0, 1, 2 }));
    QVERIFY(view->setProperty("tilt", -10));
    QVERIFY(view->setProperty("zoom", 2));
    controller.clear();
    QCOMPARE(view->property("tilt").toDouble(), -50.0);
    QCOMPARE(view->property("zoom").toDouble(), 1.0);
    QCOMPARE(warnings.size(), 0);
}
void TestProbeView::dragKeepsGrip_data()
{
    QTest::addColumn<QList<QPoint>>("path");
    QTest::newRow("horizontal") << QList<QPoint>{
        { -12, 0 },
        { -24, 0 },
        { -40, 0 }
    };
    QTest::newRow("vertical") << QList<QPoint>{
        { 0, -12 },
        { 0, -24 },
        { 0, -40 }
    };
    QTest::newRow("diagonal") << QList<QPoint>{
        { -12, -12 },
        { -24, -24 },
        { -40, -40 }
    };
    QTest::newRow("direction-changes") << QList<QPoint>{
        { -12, -12 },
        { -24, -24 },
        { -12, -34 },
        { 12,  -24 },
        { 24,  -20 }
    };
    QTest::newRow("leave-and-reenter") << QList<QPoint>{
        { -12, -12 },
        { -24, -24 },
        { 300, -20 },
        { 12,  -10 },
        { 0,   0   }
    };
}
void TestProbeView::dragKeepsGrip()
{
    QFETCH(QList<QPoint>, path);
    QQmlEngine engine;
    QQmlComponent component(&engine);
    // Match the dialog's scrolling parent, explicitly allowing mouse flicks so
    // this also covers touch-generated mouse input and mouse-enabled styles.
    component.setData(R"(
        import QtQuick
        import QtGrbl
        Flickable {
            id: scroll
            property GrblProbeController controller
            width: 600; height: 360
            contentWidth: 600; contentHeight: 1000
            acceptedButtons: Qt.LeftButton
            boundsBehavior: Flickable.StopAtBounds
            ProbeView {
                objectName: "preview"
                width: 500; height: 440
                controller: scroll.controller
            }
        }
    )",
                      QUrl());
    QTRY_VERIFY_WITH_TIMEOUT(component.status() != QQmlComponent::Loading, 5000);
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    GrblProbeController controller;
    QVERIFY(loadGrid(controller, previewHeights(), 0, 9, 7));
    std::unique_ptr<QObject> object(component.createWithInitialProperties({
        { "controller", QVariant::fromValue(&controller) }
    }));
    auto *scroll = qobject_cast<QQuickItem *>(object.get());
    QVERIFY(scroll);
    auto *view = scroll->findChild<QQuickItem *>("preview");
    QVERIFY(view);
    auto *area = view->findChild<QQuickItem *>("probeRotationArea");
    QVERIFY(area);
    auto *viewport = view->findChild<QQuickItem *>("probeViewport");
    QVERIFY(viewport);
    viewport->setVisible(false); // Real pointer dispatch without requiring 3D GPU rendering.
    QSignalSpy canceled(area, SIGNAL(canceled()));
    QVERIFY(canceled.isValid());
    QQuickWindow window;
    window.resize(600, 360);
    scroll->setParentItem(window.contentItem());
    scroll->setProperty("contentY", 50);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    QTest::qWait(30);
    const QPoint start = area->mapToScene(QPointF(area->width() / 2, area->height() / 2)).toPoint();
    QTest::mousePress(&window, Qt::LeftButton, Qt::NoModifier, start);
    QVERIFY(area->property("pressed").toBool());
    for (const auto &offset : path) {
        QTest::mouseMove(&window, start + offset, 20);
        QTest::qWait(30);
        if (!area->property("pressed").toBool()) {
            QTest::mouseRelease(&window, Qt::LeftButton, Qt::NoModifier, start + offset);
            QFAIL("Scrolling parent stole the mesh rotation drag");
        }
    }
    QTest::mouseRelease(&window, Qt::LeftButton, Qt::NoModifier, start + path.last());
    QCOMPARE(canceled.size(), 0);
    QCOMPARE(scroll->property("contentY").toDouble(), 50.0);
    QVERIFY(std::abs(view->property("azimuth").toDouble() - (-30 + path.last().x() * 0.5)) < 1e-6);
    QVERIFY(std::abs(view->property("tilt").toDouble() - (-50 + path.last().y() * 0.5)) < 1e-6);
    QVERIFY(!area->property("pressed").toBool());
    // Outside the preview, the parent must still accept ordinary scroll drags.
    const QPoint outside(550, 240);
    QTest::mousePress(&window, Qt::LeftButton, Qt::NoModifier, outside);
    for (int dy : { -20, -40, -60 }) {
        QTest::mouseMove(&window, outside + QPoint(0, dy), 20);
        QTest::qWait(30);
    }
    QTest::mouseRelease(&window, Qt::LeftButton, Qt::NoModifier, outside + QPoint(0, -60));
    QVERIFY(scroll->property("contentY").toDouble() > 50);
    scroll->setParentItem(nullptr);
}
void TestProbeView::renderView()
{
    // Opt in on a machine with a working GPU/window backend. The default CTest
    // run validates geometry and QML creation without requiring a display server.
    if (!qEnvironmentVariableIsSet("QTGRBL_RENDER_TEST"))
        QSKIP("Set QTGRBL_RENDER_TEST=1 for GPU rendering");
    QQmlEngine engine;
    QSignalSpy warnings(&engine, &QQmlEngine::warnings);
    QQmlComponent component(&engine, QUrl("qrc:/qt/qml/QtGrbl/ProbeControl/ProbeView.qml"));
    QTRY_VERIFY_WITH_TIMEOUT(component.status() != QQmlComponent::Loading, 5000);
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    GrblProbeController controller;
    QVERIFY(loadGrid(controller, previewHeights(), 0, 9, 7));
    std::unique_ptr<QObject> object(component.createWithInitialProperties({
        { "controller", QVariant::fromValue(&controller) }
    }));
    auto *view = qobject_cast<QQuickItem *>(object.get());
    QVERIFY(view);
    QQuickWindow window;
    window.resize(600, 460);
    view->setParentItem(window.contentItem());
    view->setWidth(600);
    view->setHeight(460);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    QImage image;
    QTRY_VERIFY_WITH_TIMEOUT(!(image = window.grabWindow()).isNull(), 5000);
    // The thin legend alone cannot account for this many saturated pixels.
    auto coloredPixels = [](const QImage &frame) {
        int count = 0;
        const double ratio = frame.height() / 460.0;
        for (int y = int(55 * ratio); y < int(310 * ratio); ++y)
            for (int x = 0; x < frame.width(); ++x) {
                const auto color = frame.pixelColor(x, y);
                if (color.hsvSaturation() > 200 && color.value() > 160)
                    ++count;
            }
        return count;
    };
    QTest::qWait(500);
    image = window.grabWindow();
    if (qEnvironmentVariableIsSet("QTGRBL_RENDER_OUTPUT"))
        QVERIFY(image.save(qEnvironmentVariable("QTGRBL_RENDER_OUTPUT")));
    QTRY_VERIFY_WITH_TIMEOUT(coloredPixels(image = window.grabWindow()) > 3000, 5000);
    if (qEnvironmentVariableIsSet("QTGRBL_RENDER_OUTPUT"))
        QVERIFY(image.save(qEnvironmentVariable("QTGRBL_RENDER_OUTPUT")));
    auto *topButton = view->findChild<QQuickItem *>("topButton");
    auto *gridToggle = view->findChild<QQuickItem *>("gridToggle");
    QVERIFY(topButton && gridToggle);
    QVERIFY(topButton->isEnabled());
    QVERIFY(gridToggle->isEnabled());
    QCOMPARE(topButton->property("contentItem")
                 .value<QQuickItem *>()
                 ->property("color")
                 .value<QColor>(),
             QColor("#e2e8f0"));
    QCOMPARE(gridToggle->property("contentItem")
                 .value<QQuickItem *>()
                 ->property("color")
                 .value<QColor>(),
             QColor("#e2e8f0"));
    QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier,
                      topButton
                          ->mapToScene(QPointF(topButton->width() / 2, topButton->height() / 2))
                          .toPoint());
    QCOMPARE(view->property("tilt").toDouble(), 0.0);
    QCOMPARE(view->property("azimuth").toDouble(), 0.0);
    QTest::qWait(100);
    const auto withGrid = window.grabWindow();
    gridToggle->setProperty("checked", false);
    QTest::qWait(100);
    const auto withoutGrid = window.grabWindow();
    int changedPixels = 0;
    for (int y = int(55 * withGrid.height() / 460.0); y < int(310 * withGrid.height() / 460.0); ++y)
        for (int x = 0; x < withGrid.width(); ++x)
            if (withGrid.pixel(x, y) != withoutGrid.pixel(x, y))
                ++changedPixels;
    QVERIFY2(changedPixels > 200, "Grid toggle must change visible surface pixels");
    QCOMPARE(warnings.size(), 0);
    view->setParentItem(nullptr);
}
void TestProbeView::renderDialog()
{
    if (!qEnvironmentVariableIsSet("QTGRBL_RENDER_TEST"))
        QSKIP("Set QTGRBL_RENDER_TEST=1 for GPU rendering");
    QQmlEngine engine;
    QSignalSpy warnings(&engine, &QQmlEngine::warnings);
    QQuickWindow window;
    window.resize(640, 480);
    GrblProbeController controller;
    QVERIFY(loadGrid(controller, previewHeights(), 0, 9, 7));
    QQmlComponent component(&engine, QUrl("qrc:/qt/qml/QtGrbl/ProbeControl/ProbeDialog.qml"));
    QTRY_VERIFY_WITH_TIMEOUT(component.status() != QQmlComponent::Loading, 5000);
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    std::unique_ptr<QObject> dialog(component.createWithInitialProperties({
        { "probe",         QVariant::fromValue(&controller)          },
        { "parent",        QVariant::fromValue(window.contentItem()) },
        { "contentWidth",  610                                       },
        { "contentHeight", 420                                       }
    }));
    QVERIFY2(dialog != nullptr, qPrintable(component.errorString()));
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    // The 3D preview exists only while the dialog is shown.
    QVERIFY(!dialog->findChild<QQuickItem *>("probeView"));
    QVERIFY(QMetaObject::invokeMethod(dialog.get(), "open"));
    QTest::qWait(300);
    QVERIFY(dialog->property("visible").toBool());
    auto *preview = dialog->findChild<QQuickItem *>("probeView");
    QVERIFY(preview);
    QVERIFY(preview->width() <= 610);
    QVERIFY(preview->height() >= 300);
    if (qEnvironmentVariableIsSet("QTGRBL_RENDER_OUTPUT")) {
        QVERIFY(window.grabWindow().save(qEnvironmentVariable("QTGRBL_RENDER_OUTPUT")
                                         + ".dialog.png"));
    }
    QCOMPARE(warnings.size(), 0);
    QVERIFY(QMetaObject::invokeMethod(dialog.get(), "close"));
    QTRY_VERIFY_WITH_TIMEOUT(!dialog->findChild<QQuickItem *>("probeView"), 2000);
}
int main(int argc, char **argv)
{
    QTemporaryDir directory;
    qputenv("XDG_DATA_HOME", directory.path().toUtf8());
    if (qEnvironmentVariableIsEmpty("QT_QUICK_CONTROLS_STYLE"))
        qputenv("QT_QUICK_CONTROLS_STYLE", "Fusion");
    QGuiApplication app(argc, argv);
    TestProbeView test;
    return QTest::qExec(&test, argc, argv);
}
#include "test_probeview.moc"
