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

// The probe dialog and its button in Tools, filled from the loaded job file: Main.qml against
// the real GrblEngine and a fake backend. A binary of its own: the policy singleton supports
// one QQmlEngine per process.

#include "../testsupport.h"
#include "grblactivity.h"
#include "grblconnection.h"
#include "grblengine.h"
#include "grblheightmapstore.h"
#include "grbljobfile.h"
#include "grbljobrules.h"
#include "grblprobecontroller.h"
#include "statepolicy.h"
#include "support/fakebackend.h"

#include <QFile>
#include <QFileInfo>
#include <QFontDatabase>
#include <QFontInfo>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQmlProperty>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTranslator>
#include <QtTest>

#include <array>
#include <memory>

using namespace QtGrbl;
using namespace Qt::StringLiterals;

namespace {
using Grid = std::array<QLatin1StringView, 6>;
// 82.4 x 51 mm from work zero: suggests -1, -1, 84.4 x 53, 10 x 7 points.
constexpr QByteArrayView BoardJob = "G0 Z5\nG0 X0 Y0\nG1 X82.4 Y51 F100\n";
constexpr Grid BoardGrid = { "-1"_L1, "-1"_L1, "84.4"_L1, "53"_L1, "10"_L1, "7"_L1 };
// 20 x 10 mm from X10 Y10.
constexpr QByteArrayView SmallJob = "G0 X10 Y10\nG1 X30 Y20 F100\n";
constexpr Grid SmallGrid = { "9"_L1, "9"_L1, "22"_L1, "12"_L1, "4"_L1, "3"_L1 };
// More digits than the fields show.
constexpr QByteArrayView FineJob = "G0 X0.12345 Y0\nG1 X10.98765 Y20 F100\n";
constexpr Grid FineGrid = { "-0.877"_L1, "-1"_L1, "12.864"_L1, "22"_L1, "3"_L1, "4"_L1 };
constexpr QByteArrayView ZeroMovedJob = "G92 X0 Y0\nG0 X10 Y10\nG1 X50 Y50 F100\n";
constexpr QByteArrayView RelativeJob = "G91\nG0 X5 Y5\nG1 X5 F100\n";
constexpr QByteArrayView HeightOnlyJob = "G0 Z5\nG1 Z-1 F100\n";
// Beyond the coordinates a probe can be sent to.
constexpr QByteArrayView FarJob = "G0 X2000000000 Y0\n";
constexpr Grid GridFields = { "probeOriginX"_L1, "probeOriginY"_L1, "probeWidth"_L1,
                              "probeHeight"_L1,  "probeColumns"_L1, "probeRows"_L1 };

QStringList strings(const Grid &values)
{
    return QStringList(values.begin(), values.end());
}
} // namespace

class ProbeDialogTest : public QObject
{
    Q_OBJECT
public slots:
    static void initMain() { QQuickStyle::setStyle("Blueprint"); }
private slots:
    void initTestCase();
    void init();
    void cleanup();

    // The button.
    void buttonInTools();
    void textsFit_data();
    void textsFit();
    void buttonNeedsJob();
    // The fields.
    void fillsFromFile();
    void keepsEdits();
    void fillsAgainForAnotherArea();
    void findZeroKeepsEdits();
    void waitsWhileBusy();
    void useFileArea();
    void spacingFollowsFields();
    void loadingFileAppliesNothing();
    void loadedMapFillsFields();
    void noSuggestionShowsWhy();
    // What it says and allows.
    void cannedCyclesShowWhy();
    void otherCoordinateSystem();
    void warnings();
    void probeGridNeedsJob();

private:
    static QQuickItem *find(QQuickItem *root, const QString &name);
    // An item of the dialog.
    QQuickItem *item(const QString &name) const;
    QString text(const QString &name) const;
    void type(const QString &name, const QString &value) const;
    bool shown(const QString &name) const;
    QStringList grid() const;
    void open() const;
    void close() const;
    QString writeJob(const QString &name, QByteArrayView content) const;
    // Selects the file and waits for its scan.
    void load(const QString &path) const;
    // Reads the selected file again and waits for the scan.
    void rescan() const;
    QUrl mapFile(const QRectF &rect, const GridSize &size) const;
    void setActivity(GrblActivity::Activity activity) const;

    QTemporaryDir m_directory;
    std::unique_ptr<QQmlEngine> m_qml;
    std::unique_ptr<TestSupport::FakeBackend> m_backend;
    std::unique_ptr<QObject> m_main;
    QQuickWindow *m_window = nullptr;
    QObject *m_dialog = nullptr;
};

void ProbeDialogTest::initTestCase()
{
    QStandardPaths::setTestModeEnabled(true);
    QVERIFY(m_directory.isValid());
    StatePolicyCollection::instance();
    m_qml = std::make_unique<QQmlEngine>();
}

void ProbeDialogTest::init()
{
    m_backend = std::make_unique<TestSupport::FakeBackend>();
    GrblEngine::instance()->attach(m_backend.get());
    GrblConnection::instance()->attach(m_backend.get());
    GrblEngine::instance()->setFilePath({ });
    GrblEngine::instance()->probe()->clear();
    QVERIFY(GrblEngine::instance()->probe()->configure(0, 0, 10, 10, 3, 3, 5, -1, 100));

    QQmlComponent component(m_qml.get(), QUrl("qrc:/qt/qml/QtGrbl/Main.qml"));
    QTRY_VERIFY(component.status() != QQmlComponent::Loading);
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    m_main.reset(component.create());
    m_window = qobject_cast<QQuickWindow *>(m_main.get());
    QVERIFY(m_window);
    m_window->showNormal();
    m_window->resize(1280, 800);
    QVERIFY(QTest::qWaitForWindowExposed(m_window));
    m_dialog = m_window->findChild<QObject *>("probeDialog");
    QVERIFY(m_dialog);
}

void ProbeDialogTest::cleanup()
{
    m_dialog = nullptr;
    m_window = nullptr;
    m_main.reset();
    // The engine outlives the backend: leave nothing of this test in it, passed or not.
    emit m_backend->activityChanged(GrblActivity::None);
    emit m_backend->probe->busyChanged(false, false);
    emit m_backend->probe->zeroReferenceChanged(false, { });
    emit m_backend->modalStateReported({ });
    emit m_backend->connectedChanged(false);
    GrblEngine::instance()->setFilePath({ });
    GrblEngine::instance()->attach(nullptr);
    GrblConnection::instance()->attach(nullptr);
    m_backend.reset();
}

QQuickItem *ProbeDialogTest::find(QQuickItem *root, const QString &name)
{
    if (!root || root->objectName() == name)
        return root;
    for (auto *child : root->childItems()) {
        if (auto *found = find(child, name))
            return found;
    }
    return nullptr;
}

QQuickItem *ProbeDialogTest::item(const QString &name) const
{
    auto *found = find(m_dialog->property("contentItem").value<QQuickItem *>(), name);
    if (!found)
        qWarning() << "The dialog has no" << name;
    return found;
}

QString ProbeDialogTest::text(const QString &name) const
{
    const auto *found = item(name);
    return found ? found->property("text").toString() : QString();
}

void ProbeDialogTest::type(const QString &name, const QString &value) const
{
    if (auto *field = item(name))
        field->setProperty("text", value);
}

bool ProbeDialogTest::shown(const QString &name) const
{
    const auto *found = item(name);
    return found && found->isVisible();
}

QStringList ProbeDialogTest::grid() const
{
    QStringList values;
    for (const auto &name : GridFields)
        values << text(name);
    return values;
}

void ProbeDialogTest::open() const
{
    QVERIFY(QMetaObject::invokeMethod(m_dialog, "open"));
    QTRY_VERIFY(m_dialog->property("opened").toBool());
}

void ProbeDialogTest::close() const
{
    QVERIFY(QMetaObject::invokeMethod(m_dialog, "close"));
    QTRY_VERIFY(!m_dialog->property("visible").toBool());
}

QString ProbeDialogTest::writeJob(const QString &name, QByteArrayView content) const
{
    const auto path = m_directory.filePath(name);
    QFile file(path);
    if (!file.open(QFile::WriteOnly) || file.write(content.data(), content.size()) != content.size())
        return { };
    return path;
}

void ProbeDialogTest::load(const QString &path) const
{
    auto *engine = GrblEngine::instance();
    engine->setFilePath(path);
    QTRY_VERIFY(engine->job()->ready() && engine->job()->path() == path);
}

void ProbeDialogTest::rescan() const
{
    auto *job = GrblEngine::instance()->job();
    // Another time stamp, so that the file counts as changed whatever its size.
    QFile file(job->path());
    QVERIFY(file.open(QFile::ReadWrite));
    QVERIFY(file.setFileTime(QFileInfo(file).lastModified().addSecs(60),
                             QFileDevice::FileModificationTime));
    file.close();
    QSignalSpy spy(job, &GrblJobFile::statisticsChanged);
    job->refresh();
    // Cleared, then scanned.
    QTRY_VERIFY(spy.count() >= 2 && job->ready());
}

QUrl ProbeDialogTest::mapFile(const QRectF &rect, const GridSize &size) const
{
    StoredHeightMap stored;
    stored.context = TestSupport::snapshot();
    stored.map = TestSupport::map(rect, size, true);
    const auto path = m_directory.filePath("map.json");
    QString error;
    if (!stored.map.isValid() || !saveHeightMap(path, stored, &error))
        return { };
    return QUrl::fromLocalFile(path);
}

void ProbeDialogTest::setActivity(GrblActivity::Activity activity) const
{
    emit m_backend->activityChanged(activity);
    QCOMPARE(GrblEngine::instance()->busy(), activity != GrblActivity::None);
}

void ProbeDialogTest::buttonInTools()
{
    auto *tools = m_window->findChild<QQuickItem *>("toolsSection");
    const auto buttons = m_window->findChildren<QQuickItem *>("probeButton");
    QVERIFY(tools);
    QCOMPARE(buttons.size(), 1); // The toolbar has none.
    auto *button = buttons.first();
    QVERIFY(tools->isAncestorOf(button));
    QCOMPARE(button->property("text").toString(), QString("Probe surface…"));
    QVERIFY(QQmlProperty(button, "icon.source").read().toUrl().isEmpty());

    // Before Import PCB, on its line.
    auto *import = m_window->findChild<QQuickItem *>("importPcbButton");
    auto *toggle = m_window->findChild<QQuickItem *>("toolsSectionToggle");
    QVERIFY(import && toggle);
    const auto click = [toggle] { QMetaObject::invokeMethod(toggle, "clicked"); };
    const bool folded = tools->property("collapsed").toBool();
    if (folded)
        click();
    const auto fold = qScopeGuard([&] {
        if (folded)
            click();
    });
    QTRY_VERIFY(button->isVisible() && import->isVisible());
    QTRY_COMPARE(button->mapToScene(QPointF(0, 0)).y(), import->mapToScene(QPointF(0, 0)).y());
    const auto left = button->mapToScene(QPointF(button->width(), 0));
    const auto right = import->mapToScene(QPointF(0, 0));
    QVERIFY2(left.x() < right.x(), qPrintable(QString("%1 %2").arg(left.x()).arg(right.x())));

    // Disabled, it still says what it needs.
    const auto toolTip = [button](const char *name) {
        return QQmlProperty(button, QLatin1StringView(name), qmlContext(button)).read();
    };
    QVERIFY(!button->isEnabled());
    QVERIFY(toolTip("ToolTip.text").toString().contains("job file"));
    QTest::mouseMove(m_window, button->mapToScene(QPointF(button->width() / 2,
                                                          button->height() / 2)).toPoint());
    QTRY_VERIFY(toolTip("ToolTip.visible").toBool());
    QTest::mouseMove(m_window, QPoint(m_window->width() / 2, m_window->height() / 2));
    QTRY_VERIFY(!toolTip("ToolTip.visible").toBool());
}

void ProbeDialogTest::buttonNeedsJob()
{
    auto *button = m_window->findChild<QQuickItem *>("probeButton");
    QVERIFY(button);
    QVERIFY(!button->isEnabled());
    // Without a file, a running probe keeps its dialog within reach.
    emit m_backend->probe->busyChanged(true, false);
    QTRY_VERIFY(button->isEnabled());
    emit m_backend->probe->busyChanged(false, false);
    QTRY_VERIFY(!button->isEnabled());

    load(writeJob("button.nc", BoardJob));
    QTRY_VERIFY(button->isEnabled());
    QVERIFY(!m_dialog->property("visible").toBool());
    QVERIFY(QMetaObject::invokeMethod(button, "clicked"));
    QTRY_VERIFY(m_dialog->property("opened").toBool());
}

void ProbeDialogTest::fillsFromFile()
{
    load(writeJob("board.nc", BoardJob));
    open();
    QTRY_COMPARE(grid(), strings(BoardGrid));
    const auto shownArea = text("probeFileArea");
    for (const auto *part : { "board.nc", "82.4", "51" })
        QVERIFY2(shownArea.contains(part), qPrintable(shownArea));
    // The ranges, not the size: 20 x 10 mm from X10 Y10.
    load(writeJob("small.nc", SmallJob));
    QTRY_COMPARE(grid(), strings(SmallGrid));
    QVERIFY2(text("probeFileArea").contains("30"), qPrintable(text("probeFileArea")));
    // Rounded to a micrometre, which still covers the file.
    load(writeJob("fine.nc", FineJob));
    QTRY_COMPARE(grid(), strings(FineGrid));
    QVERIFY(item("probeAreaWarning"));
    QVERIFY(!shown("probeAreaWarning"));
}

void ProbeDialogTest::keepsEdits()
{
    load(writeJob("edits.nc", BoardJob));
    open();
    QTRY_COMPARE(grid(), strings(BoardGrid));
    type("probeWidth", "60");
    type("probeColumns", "5");
    const auto edited = strings({ "-1"_L1, "-1"_L1, "60"_L1, "53"_L1, "5"_L1, "7"_L1 });
    close();
    open();
    QCOMPARE(grid(), edited);
    rescan();
    QCOMPARE(grid(), edited);
}

void ProbeDialogTest::fillsAgainForAnotherArea()
{
    const auto board = writeJob("a.nc", BoardJob);
    load(board);
    open();
    QTRY_COMPARE(grid(), strings(BoardGrid));
    // Another file.
    type("probeWidth", "60");
    load(writeJob("b.nc", SmallJob));
    QTRY_COMPARE(grid(), strings(SmallGrid));
    // Back, after a file that suggests nothing: its fields stay until then.
    load(board);
    QTRY_COMPARE(grid(), strings(BoardGrid));
    type("probeWidth", "60");
    load(writeJob("c.nc", RelativeJob));
    QCOMPARE(text("probeWidth"), QString("60"));
    load(board);
    QTRY_COMPARE(grid(), strings(BoardGrid));
    // The same file with another area.
    type("probeWidth", "60");
    QCOMPARE(writeJob("a.nc", SmallJob), board);
    rescan();
    QTRY_COMPARE(grid(), strings(SmallGrid));
}

void ProbeDialogTest::findZeroKeepsEdits()
{
    load(writeJob("zero.nc", BoardJob));
    open();
    QTRY_COMPARE(grid(), strings(BoardGrid));
    type("probeOriginX", "3");
    setActivity(GrblActivity::FindZero);
    setActivity(GrblActivity::None);
    QCOMPARE(text("probeOriginX"), QString("3"));
}

void ProbeDialogTest::waitsWhileBusy()
{
    load(writeJob("busy.nc", BoardJob));
    open();
    QTRY_COMPARE(grid(), strings(BoardGrid));
    // Changed on disk while the grid is probed: filled in when that ends.
    setActivity(GrblActivity::ProbeGrid);
    writeJob("busy.nc", SmallJob);
    rescan();
    QCOMPARE(grid(), strings(BoardGrid));
    setActivity(GrblActivity::None);
    QTRY_COMPARE(grid(), strings(SmallGrid));
}

void ProbeDialogTest::useFileArea()
{
    open();
    auto *button = item("probeUseFileArea");
    QVERIFY(button);
    QVERIFY(!button->isEnabled()); // No file.
    load(writeJob("use.nc", BoardJob));
    QTRY_VERIFY(button->isEnabled());
    type("probeOriginX", "3");
    type("probeRows", "20");
    QVERIFY(QMetaObject::invokeMethod(button, "clicked"));
    QTRY_COMPARE(grid(), strings(BoardGrid));
    setActivity(GrblActivity::FindZero);
    QTRY_VERIFY(!button->isEnabled());
    setActivity(GrblActivity::None);
    QTRY_VERIFY(button->isEnabled());
    load(writeJob("useless.nc", RelativeJob));
    QTRY_VERIFY(!button->isEnabled());
}

void ProbeDialogTest::spacingFollowsFields()
{
    load(writeJob("spacing.nc", BoardJob));
    open();
    QTRY_COMPARE(grid(), strings(BoardGrid));
    // 84.4 / 9 and 53 / 6.
    QVERIFY2(text("probeSpacing").contains("9.4") && text("probeSpacing").contains("8.8"),
             qPrintable(text("probeSpacing")));
    type("probeColumns", "5");
    QTRY_VERIFY(text("probeSpacing").contains("21.1"));
    for (const auto *invalid : { "", "0", "-5" }) {
        type("probeWidth", invalid);
        QTRY_VERIFY2(text("probeSpacing").contains("—"), qPrintable(text("probeSpacing")));
        type("probeWidth", "40");
        QTRY_VERIFY2(text("probeSpacing").contains("10.0"), qPrintable(text("probeSpacing")));
    }
    type("probeRows", "1");
    QTRY_VERIFY(text("probeSpacing").contains("—"));
}

void ProbeDialogTest::loadingFileAppliesNothing()
{
    auto *probe = GrblEngine::instance()->probe();
    const QRectF rect(2, 3, 40, 30);
    const GridSize size(5, 4);
    QVERIFY(probe->load(mapFile(rect, size)));
    load(writeJob("nothing.nc", BoardJob));
    open();
    QTRY_COMPARE(grid(), strings(BoardGrid));
    QVERIFY(probe->hasMap());
    QCOMPARE(probe->dimentions(), rect);
    QVERIFY(probe->gridSize() == size);
}

void ProbeDialogTest::loadedMapFillsFields()
{
    load(writeJob("map.nc", BoardJob));
    open();
    QTRY_COMPARE(grid(), strings(BoardGrid));
    const auto url = mapFile(QRectF(2.123456, 3, 40.5, 30), GridSize(5, 4));
    QVERIFY(url.isValid());
    auto *dialog = m_dialog->findChild<QObject *>("probeLoadMap");
    QVERIFY(dialog);
    QVERIFY(dialog->setProperty("selectedFile", url));
    QVERIFY(QMetaObject::invokeMethod(dialog, "accepted"));
    QTRY_COMPARE(grid(),
                 strings({ "2.123456"_L1, "3"_L1, "40.5"_L1, "30"_L1, "5"_L1, "4"_L1 }));
    // One that cannot be read leaves them alone.
    type("probeWidth", "41");
    const auto broken = QUrl::fromLocalFile(writeJob("broken.json", "no map"));
    QVERIFY(dialog->setProperty("selectedFile", broken));
    QCOMPARE(dialog->property("selectedFile").toUrl(), broken);
    QVERIFY(QMetaObject::invokeMethod(dialog, "accepted"));
    QCOMPARE(text("probeWidth"), QString("41"));
}

void ProbeDialogTest::textsFit_data()
{
    QTest::addColumn<QString>("language");
    for (const auto *language : { "en", "de", "ru" })
        QTest::newRow(language) << QString::fromLatin1(language);
}

void ProbeDialogTest::textsFit()
{
    QFETCH(QString, language);
    // The application's font: a fallback is narrower.
    const int font = QFontDatabase::addApplicationFont(
            QFINDTESTDATA("../../src/grbl/fonts/IBMPlexMono-Regular.ttf"));
    QVERIFY(font >= 0);
    QTranslator translator;
    if (language != "en"_L1) {
        QVERIFY(translator.load("qtgrbl_"_L1 + language, ":/qtgrbl/i18n"));
        QCoreApplication::installTranslator(&translator);
    }
    m_qml->retranslate();
    auto *probe = m_window->findChild<QQuickItem *>("probeButton");
    auto *import = m_window->findChild<QQuickItem *>("importPcbButton");
    auto *toggle = m_window->findChild<QQuickItem *>("toolsSectionToggle");
    QVERIFY(probe && import && toggle);
    const bool folded = !import->isVisible();
    if (folded)
        QMetaObject::invokeMethod(toggle, "clicked");
    const auto restore = qScopeGuard([&] {
        if (folded)
            QMetaObject::invokeMethod(toggle, "clicked");
        QCoreApplication::removeTranslator(&translator);
        QFontDatabase::removeApplicationFont(font);
        m_qml->retranslate();
    });
    QTRY_VERIFY(import->isVisible());
    QCOMPARE(QFontInfo(probe->property("font").value<QFont>()).family(), QString("IBM Plex Mono"));
    QTest::qWait(100); // The row is laid out again after the texts change.
    const auto place = [](const QQuickItem *button) { return button->mapToScene(QPointF(0, 0)); };
    QVERIFY2(place(import).y() == place(probe).y(),
             qPrintable(QString("%1 + %2").arg(probe->width()).arg(import->width())));
    QVERIFY(place(import).x() >= place(probe).x() + probe->width());

    // The preview beside the dialog's fields is not pushed out.
    open();
    const auto *panels = item("probePanels");
    QVERIFY(panels);
    QTRY_VERIFY2(panels->implicitWidth() <= panels->width(),
                 qPrintable(QString("%1 in %2").arg(panels->implicitWidth())
                                    .arg(panels->width())));
}

void ProbeDialogTest::noSuggestionShowsWhy()
{
    open();
    const auto without = grid();
    QCOMPARE(without, strings({ "0"_L1, "0"_L1, "10"_L1, "10"_L1, "3"_L1, "3"_L1 }));
    const auto none = text("probeFileArea");
    // One name for all, so that only the reason differs.
    const auto path = writeJob("reason.nc", RelativeJob);
    load(path);
    QTRY_VERIFY(text("probeFileArea").contains("G91"));
    QCOMPARE(grid(), without);
    const auto relative = text("probeFileArea");
    QCOMPARE(writeJob("reason.nc", ZeroMovedJob), path);
    rescan();
    QTRY_VERIFY(text("probeFileArea").contains("G92"));
    QVERIFY(!item("probeUseFileArea")->isEnabled());
    QVERIFY(!shown("probeAreaWarning"));
    QCOMPARE(grid(), without);
    QCOMPARE(writeJob("reason.nc", HeightOnlyJob), path);
    rescan();
    QTRY_VERIFY(text("probeFileArea") != relative && text("probeFileArea") != none);
    QVERIFY(!text("probeFileArea").contains("G91"));
    QCOMPARE(grid(), without);
    const auto heightOnly = text("probeFileArea");
    QCOMPARE(writeJob("reason.nc", FarJob), path);
    rescan();
    QVERIFY(GrblEngine::instance()->job()->statistics().hasArea);
    QTRY_VERIFY(text("probeFileArea") != heightOnly);
    QVERIFY(!text("probeFileArea").contains("G91"));
    QVERIFY(!text("probeFileArea").contains("2000000000")); // Not its ranges.
    QVERIFY(!item("probeUseFileArea")->isEnabled());
    QCOMPARE(grid(), without);
}

void ProbeDialogTest::cannedCyclesShowWhy()
{
    auto *job = GrblEngine::instance()->job();
    MachineIdentity identity;
    identity.dialectId = QStringLiteral("grblhal");
    identity.detectedDialectId = QStringLiteral("grblhal");
    identity.firmware = QStringLiteral("grblHAL");
    job->setJobRules(grblHalJobRules(identity));
    const auto restore = qScopeGuard([job] { job->setJobRules(grbl11JobRules()); });
    open();
    const auto without = grid();
    load(writeJob("drill.nc", "G0 X0 Y0 Z5\nG81 X10 Y10 Z-1 R1 F100\nX50 Y50\nG80\nG0 X0 Y0\n"));
    QVERIFY(job->statistics().hasArea); // Without the holes.
    QTRY_VERIFY(text("probeFileArea").contains("canned cycles"));
    QVERIFY(!item("probeUseFileArea")->isEnabled());
    QCOMPARE(grid(), without);
}

void ProbeDialogTest::otherCoordinateSystem()
{
    const auto activate = [this](int system) {
        ModalState state;
        state.valid = true;
        state.coordinateSystem = system;
        emit m_backend->modalStateReported(state);
    };
    open();
    emit m_backend->connectedChanged(true);
    StatePolicyCollection::instance()->enterState("accessoriesOff");
    const auto leave = qScopeGuard(
            [] { StatePolicyCollection::instance()->exitState("accessoriesOff"); });
    emit m_backend->probe->zeroReferenceChanged(true, { 54, 0, QPointF() });
    activate(54);
    load(writeJob("system.nc", QByteArray("G55\n") + BoardJob));
    // The scan would run about the zero of G54.
    QTRY_VERIFY(text("probeFileArea").contains("G55") && text("probeFileArea").contains("G54"));
    QTRY_COMPARE(text("probeWidth"), QString("84.4")); // The file's numbers all the same.
    auto *probeGrid = item("probeGridButton");
    QVERIFY(probeGrid);
    QVERIFY(!probeGrid->isEnabled());
    // Named before what else the file does: it is what disables the button.
    load(writeJob("both.nc", QByteArray("G55\nG92 X0 Y0\n") + BoardJob));
    QTRY_VERIFY(text("probeFileArea").contains("both.nc"));
    QVERIFY(text("probeFileArea").contains("G54"));
    load(writeJob("system.nc", QByteArray("G55\n") + BoardJob));
    QTRY_VERIFY(text("probeFileArea").contains("system.nc"));
    type("probeWidth", "90");
    activate(591);
    QTRY_VERIFY(text("probeFileArea").contains("G59.1"));
    QVERIFY(!probeGrid->isEnabled());
    activate(55);
    QTRY_VERIFY(probeGrid->isEnabled());
    // Not read: nothing to compare with. Edits outlast it all.
    emit m_backend->modalStateReported({ });
    QTRY_VERIFY(!text("probeFileArea").contains("active"));
    QTest::qWait(50);
    QCOMPARE(text("probeWidth"), QString("90"));
}

void ProbeDialogTest::warnings()
{
    auto *probe = GrblEngine::instance()->probe();
    load(writeJob("warnings.nc", BoardJob));
    open();
    QTRY_COMPARE(grid(), strings(BoardGrid));
    QVERIFY(item("probeAreaWarning") && item("probeMapWarning"));
    QVERIFY(!shown("probeAreaWarning"));
    QVERIFY(!shown("probeMapWarning"));
    // The entered area is too small, then the stored map as well.
    type("probeWidth", "60");
    QTRY_VERIFY(shown("probeAreaWarning"));
    QVERIFY(!shown("probeMapWarning"));
    QVERIFY(probe->load(mapFile(QRectF(0, 0, 40, 30), GridSize(5, 4))));
    QTRY_VERIFY(shown("probeMapWarning"));
    QVERIFY(shown("probeAreaWarning"));
    // They block nothing.
    emit m_backend->connectedChanged(true);
    StatePolicyCollection::instance()->enterState("accessoriesOff");
    const auto leave = qScopeGuard(
            [] { StatePolicyCollection::instance()->exitState("accessoriesOff"); });
    emit m_backend->probe->zeroReferenceChanged(true, { 54, 0, QPointF() });
    auto *probeGrid = item("probeGridButton");
    QVERIFY(probeGrid);
    QTRY_VERIFY(probeGrid->isEnabled());
    // An emptied field is not an area of 0.
    type("probeOriginX", "");
    QTRY_VERIFY(!shown("probeAreaWarning"));
    QVERIFY(shown("probeMapWarning"));
    type("probeOriginX", "-1");
    QTRY_VERIFY(shown("probeAreaWarning"));
    for (const auto *noSide : { "0", "-5" }) {
        type("probeWidth", noSide);
        QTRY_VERIFY(!shown("probeAreaWarning"));
        type("probeWidth", "60");
        QTRY_VERIFY(shown("probeAreaWarning"));
    }
    // Nothing to cover.
    load(writeJob("unknown.nc", RelativeJob));
    QTRY_VERIFY(!shown("probeAreaWarning"));
    QVERIFY(!shown("probeMapWarning"));
    // A map that covers the file.
    load(writeJob("warnings.nc", BoardJob));
    QTRY_VERIFY(shown("probeMapWarning"));
    QVERIFY(probe->load(mapFile(QRectF(-1, -1, 84.4, 53), GridSize(5, 4))));
    QTRY_VERIFY(!shown("probeMapWarning"));
}

void ProbeDialogTest::probeGridNeedsJob()
{
    open();
    emit m_backend->connectedChanged(true);
    StatePolicyCollection::instance()->enterState("accessoriesOff");
    const auto leave = qScopeGuard(
            [] { StatePolicyCollection::instance()->exitState("accessoriesOff"); });
    emit m_backend->probe->zeroReferenceChanged(true, { 54, 0, QPointF() });
    auto *probeGrid = item("probeGridButton");
    auto *findZero = item("probeFindZeroButton");
    QVERIFY(probeGrid && findZero);
    // Find Z 0 needs no file.
    QTRY_VERIFY(findZero->isEnabled());
    QVERIFY(!probeGrid->isEnabled());
    load(writeJob("grid.nc", BoardJob));
    QTRY_VERIFY(probeGrid->isEnabled());
    // It runs with what the fields say.
    QVERIFY(QMetaObject::invokeMethod(probeGrid, "clicked"));
    QCOMPARE(m_backend->count("startProbing"), 1);
    QCOMPARE(m_backend->probeSettings.rect, QRectF(-1, -1, 84.4, 53));
    QVERIFY(m_backend->probeSettings.size == GridSize(10, 7));
}

QTEST_MAIN(ProbeDialogTest)
#include "test_probedialog.moc"
