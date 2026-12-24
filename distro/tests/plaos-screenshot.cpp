#include <QtTest>
#include <QQuickWindow>
#include <QPainter>
#include "screenshot_selection_overlay.h"
#include "screenshot_processing.h"

using Overlay = ScreenshotSelectionOverlay;
using Action = Overlay::Action;
struct Fixture {
    QQuickWindow window;
    Overlay overlay { &window };
    QTemporaryDir dir;
    QImage frame { 800, 500, QImage::Format_RGB32 }, copied;
    int copies = 0;
    bool accept = true;
    Fixture()
    {
        frame.fill(Qt::white);
        window.resize(frame.size());
        overlay.setPicturesRoot(dir.path());
        overlay.setClipboardPublisher([this](const QByteArray &png) {
            ++copies;
            return accept && copied.loadFromData(png);
        });
        overlay.setCaptureRequest([this](auto done) {
            done(frame);
            return true;
        });
        window.show();
        QCoreApplication::processEvents();
    }
    void drag(QPoint start, QPoint end)
    {
        QTest::mousePress(&window, Qt::LeftButton, { }, start);
        QTest::mouseMove(&window, end);
        QTest::mouseRelease(&window, Qt::LeftButton, { }, end);
    }
    void tool(Action action)
    {
        if (overlay.toolbarButton(action).isEmpty())
            QTest::mouseClick(
                &window, Qt::LeftButton, { }, overlay.toolbarButton(Action::More).center().toPoint());
        QVERIFY(overlay.toolbarButton(action).isValid());
        QTest::mouseClick(&window, Qt::LeftButton, { }, overlay.toolbarButton(action).center().toPoint());
    }
    void key(Qt::Key key, Qt::KeyboardModifiers modifiers = { }) { QTest::keyClick(&window, key, modifiers); }
    void copy() { key(Qt::Key_C, Qt::ControlModifier); }
};

class ScreenshotTest : public QObject
{
    Q_OBJECT
private slots:
    void compactAndDrag()
    {
        Fixture f;
        f.window.resize(480, 320);
        QTRY_COMPARE(f.overlay.size(), QSizeF(480, 320));
        f.frame = QImage(480, 320, QImage::Format_RGB32);
        f.frame.fill(Qt::white);
        f.overlay.setAppearance({ { "dark", true }, { "accent", "#ff9500" }, { "opaque", true } });
        f.overlay.setReducedMotion(true);
        QVERIFY(f.overlay.start());
        f.drag({ 96, 50 }, { 384, 288 });
        const auto region = f.overlay.toolbarButton(Action::Region);
        QVERIFY(region.bottom() < 50);
        QVERIFY(f.overlay.toolbarButton(Action::More).isValid());
        const auto handle = region.topLeft().toPoint() + QPoint(-10, 18);
        f.drag(handle, handle + QPoint(0, 100));
        QCOMPARE(f.overlay.toolbarButton(Action::Region).top(), region.top() + 100);
        f.tool(Action::More);
        QVERIFY(f.overlay.toolbarButton(Action::Ocr).isValid());
        f.key(Qt::Key_Escape);
        QVERIFY(f.overlay.isSelecting());
        f.tool(Action::Shape);
        f.tool(Action::Rectangle);
        f.tool(Action::Blue);
        f.tool(Action::Thick);
        f.drag({ 150, 185 }, { 260, 218 });
        f.copy();
        QTRY_COMPARE(f.copies, 1);
        QCOMPARE(f.copied.pixelColor(100, 135), QColor("#64d2ff"));
    }
    void nudgeCardAndReveal()
    {
        Fixture f;
        f.frame.setPixelColor(101, 70, Qt::green);
        QString path;
        f.overlay.setReveal([&](QString value) { path = value; });
        QVERIFY(f.overlay.start());
        f.drag({ 100, 60 }, { 700, 360 });
        f.key(Qt::Key_Right);
        f.key(Qt::Key_Down, Qt::ShiftModifier);
        f.tool(Action::Done);
        QTRY_VERIFY(!f.overlay.isActive() && !f.overlay.pendingWrites());
        QCOMPARE(f.copied.pixelColor(0, 0), QColor(Qt::green));
        QVERIFY(!f.overlay.contains({ 2, 2 }));
        QVERIFY(f.overlay.contains(f.overlay.toolbarButton(Action::Reveal).center()));
        f.tool(Action::Reveal);
        QVERIFY(QFileInfo(path).isFile());
        QVERIFY(!f.overlay.isVisible());
        QVERIFY(f.overlay.start());
        f.overlay.revealFinished("late result");
        QVERIFY(f.overlay.isSelecting());
    }
    void previewAndHistory()
    {
        Fixture f;
        QVERIFY(f.overlay.start());
        f.drag({ 100, 60 }, { 700, 360 });
        f.copy();
        QTRY_COMPARE(f.copies, 1);
        f.tool(Action::Edit);
        QVERIFY(f.overlay.isSelecting());
        f.overlay.cancel();
        f.frame.fill(Qt::blue);
        QVERIFY(f.overlay.start());
        f.copy();
        QTRY_COMPARE(f.copies, 2);
        f.tool(Action::Cancel);
        QVERIFY(!f.overlay.isVisible());
        QVERIFY(f.overlay.start());
        f.key(Qt::Key_H);
        f.key(Qt::Key_Right);
        f.tool(Action::Delete);
        f.tool(Action::Copy);
        QTRY_COMPARE(f.copies, 3);
        QCOMPARE(f.copied.pixelColor(0, 0), QColor(Qt::blue));
        f.overlay.resetSession();
        QVERIFY(!f.overlay.isVisible());
    }
    void unfinishedMaskAndRetry()
    {
        Fixture f;
        QVERIFY(f.overlay.start());
        f.drag({ 100, 60 }, { 700, 360 });
        f.tool(Action::Mask);
        QTest::mousePress(&f.window, Qt::LeftButton, { }, { 180, 120 });
        QTest::mouseMove(&f.window, { 280, 200 });
        f.copy();
        f.key(Qt::Key_Return);
        QTest::mouseRelease(&f.window, Qt::LeftButton, { }, { 280, 200 });
        f.accept = false;
        f.copy();
        QTRY_COMPARE(f.copies, 1);
        QVERIFY(f.overlay.isActive());
        f.accept = true;
        f.tool(Action::Mosaic);
        f.drag({ 170, 110 }, { 290, 210 });
        f.copy();
        QTRY_COMPARE(f.copies, 2);
        QCOMPARE(f.copied.size(), QSize(600, 300));
        QCOMPARE(f.copied.pixelColor(110, 90), QColor(Qt::black));
        QVERIFY(!QFileInfo::exists(f.dir.filePath("Screenshots")));
    }
    void windowMoveResizeText()
    {
        Fixture f;
        f.overlay.setWindowList([] { return QList<QRect> { { 100, 80, 350, 160 }, { 0, 0, 750, 450 } }; });
        QVERIFY(f.overlay.start());
        f.key(Qt::Key_Space);
        QTest::mouseClick(&f.window, Qt::LeftButton, { }, { 150, 100 });
        f.drag({ 200, 130 }, { 220, 150 });
        f.drag({ 470, 260 }, { 500, 280 });
        f.tool(Action::Text);
        QTest::mouseClick(&f.window, Qt::LeftButton, { }, { 180, 120 });
        for (char key : QByteArray("Planux"))
            QTest::keyClick(&f.window, key);
        f.key(Qt::Key_Return);
        f.copy();
        QTRY_COMPARE(f.copies, 1);
        QCOMPARE(f.copied.size(), QSize(380, 180));
        int ink = 0;
        for (int y = 20; y < 65; ++y)
            for (int x = 60; x < 180; ++x)
                if (f.copied.pixelColor(x, y) != QColor(Qt::white))
                    ++ink;
        QVERIFY(ink > 10);
    }
    void fileFailureAndHistory()
    {
        Fixture f;
        f.overlay.setPicturesRoot("/dev/null/blocked");
        QVERIFY(f.overlay.start());
        f.drag({ 100, 60 }, { 700, 360 });
        f.key(Qt::Key_S, Qt::ControlModifier);
        QTRY_VERIFY(f.overlay.isSelecting() && !f.overlay.pendingWrites());
        f.overlay.setPicturesRoot(f.dir.path());
        f.key(Qt::Key_S, Qt::ControlModifier);
        QTRY_VERIFY(!f.overlay.isActive());
        QVERIFY(f.overlay.start());
        QTRY_COMPARE(f.overlay.pendingWrites(), 0);
        QVERIFY(f.overlay.isActive());
        QCOMPARE(f.copies, 0);
        QCOMPARE(QDir(f.dir.filePath("Screenshots")).entryList({ "*.png" }, QDir::Files).size(), 1);
        f.key(Qt::Key_H);
        f.copy();
        QTRY_COMPARE(f.copies, 1);
        QCOMPARE(f.copied.size(), QSize(600, 300));
        f.overlay.resetSession();
        QVERIFY(f.overlay.start());
        f.key(Qt::Key_H);
        f.copy();
        QTRY_COMPARE(f.copies, 2);
        QCOMPARE(f.copied.size(), f.frame.size());
    }
    void agentRejectAndLateReply()
    {
        Fixture f;
        Overlay::AgentReply reply;
        QImage shared;
        f.overlay.setAgentPublisher([&](QString path, auto done, auto current) {
            QVERIFY(current());
            QVERIFY(shared.load(path, "PNG"));
            reply = done;
        });
        QVERIFY(f.overlay.start());
        f.drag({ 100, 60 }, { 700, 360 });
        f.tool(Action::Agent);
        QTRY_VERIFY(bool(reply));
        QCOMPARE(shared.size(), QSize(600, 300));
        reply(false);
        reply = { };
        QVERIFY(f.overlay.isActive());
        f.tool(Action::Agent);
        QTRY_VERIFY(bool(reply));
        f.overlay.resetSession();
        QVERIFY(f.overlay.start());
        reply(true);
        QVERIFY(f.overlay.isActive());
        QCOMPARE(f.copies, 0);
    }
    void scroll()
    {
        QImage page(600, 440, QImage::Format_RGB32);
        for (int y = 0; y < 440; ++y)
            for (int x = 0; x < 600; ++x)
                page.setPixel(x, y, qRgb(x * y, y * 31, x + y));
        const auto first = page.copy(0, 0, 600, 300), last = page.copy(0, 140, 600, 300);
        QCOMPARE(ScreenshotProcessing::appendPage(first, last), page);
        QVERIFY(ScreenshotProcessing::appendPage(first, first).isNull());
        QImage blank = first;
        blank.fill(Qt::white);
        QVERIFY(ScreenshotProcessing::appendPage(blank, blank).isNull());
        Fixture f;
        QPainter(&f.frame).drawImage(100, 60, first);
        QVERIFY(f.overlay.start());
        f.drag({ 100, 60 }, { 700, 360 });
        f.tool(Action::Scroll);
        QPainter(&f.frame).drawImage(100, 60, last);
        f.key(Qt::Key_Space);
        QTRY_VERIFY(f.overlay.isVisible());
        f.key(Qt::Key_Return);
        f.copy();
        QTRY_COMPARE(f.copies, 1);
        QCOMPARE(f.copied.convertToFormat(page.format()), page);
    }
    void wideAndPin()
    {
        Fixture f;
        QVERIFY(ScreenshotProcessing::fits({ 10240, 2880 }));
        QVERIFY(!ScreenshotProcessing::fits({ 16384, 8192 }));
        f.frame = QImage(10240, 500, QImage::Format_RGB32);
        f.frame.fill(Qt::green);
        QVERIFY(f.overlay.start());
        f.drag({ 100, 60 }, { 700, 360 });
        f.tool(Action::Pin);
        QTRY_VERIFY(!f.overlay.isActive());
        QCOMPARE(f.copies, 0);
        const auto children = f.window.contentItem()->childItems();
        auto *pin = children.last();
        QVERIFY(pin != &f.overlay && pin->isVisible());
        f.overlay.resetSession();
        QVERIFY(!pin->isVisible());
    }
    void paddleMultiline()
    {
        if (!qEnvironmentVariableIsSet("PLANUX_TEST_OCR_WORKER"))
            QSKIP("Set PLANUX_TEST_OCR_WORKER to the absolute path of the local worker");
        for (bool dark : {false, true}) {
            QImage image(260, 64, QImage::Format_RGB32);
            image.fill(dark ? Qt::black : Qt::white);
            QPainter painter(&image);
            QFont font("Noto Sans CJK SC");
            font.setPixelSize(13);
            painter.setFont(font);
            painter.setPen(dark ? Qt::white : Qt::black);
            painter.drawText(2, 17, "截图文字识别测试 12345");
            painter.drawText(2, 41, "终端设置 Planux 2026");
            painter.end();
            auto text = ScreenshotProcessing::paddleOcr(image);
            QCOMPARE(text.replace(" ", ""), QByteArray("截图文字识别测试12345\n终端设置Planux2026"));
        }
    }

    void smallChineseOcr()
    {
        if (!qEnvironmentVariableIsSet("PLANUX_TEST_OCR"))
            QSKIP("Requires local chi_sim+eng Tesseract");
        for (bool dark : { false, true }) {
            QImage image(260, 24, QImage::Format_RGB32);
            image.fill(dark ? Qt::black : Qt::white);
            QPainter painter(&image);
            QFont font("Noto Sans CJK SC");
            font.setPixelSize(13);
            painter.setFont(font);
            painter.setPen(dark ? Qt::white : Qt::black);
            painter.drawText(2, 17, "截图文字识别测试 12345");
            painter.end();
            const auto text = ScreenshotProcessing::recognize(image);
            QVERIFY2(text.contains("识别测试") && text.contains("12345"), text.constData());
        }
    }

    void ocr()
    {
        if (!qEnvironmentVariableIsSet("PLANUX_TEST_OCR"))
            QSKIP("Requires local chi_sim+eng Tesseract");
        Fixture f;
        QPainter p(&f.frame);
        QFont font("DejaVu Sans");
        font.setPixelSize(70);
        p.setFont(font);
        p.drawText(150, 200, "PLANUX 123");
        p.end();
        QByteArray text;
        f.overlay.setTextPublisher([&](QByteArray bytes) {
            text = bytes;
            return true;
        });
        QVERIFY(f.overlay.start());
        f.drag({ 100, 60 }, { 700, 360 });
        f.tool(Action::Ocr);
        QTRY_VERIFY_WITH_TIMEOUT(!f.overlay.isActive(), 35000);
        QVERIFY2(text.contains("123"), text.constData());
        QCOMPARE(f.copies, 0);
    }
};
QTEST_MAIN(ScreenshotTest)
#include "plaos-screenshot.moc"
