#include "planux_apps.h"
#include "image_decode.h"
#include "image_session.h"
#include <QPdfWriter>
#include "gis_raster.h"
#include <placv/placv.h>
#include <algorithm>
#include <QPainter>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusObjectPath>
#include <webp/encode.h>
#include <webp/mux.h>
#include "desktop_input_router.h"
#include "finder/finder_model.h"
#include "finder/text_document.h"
#include "finder/text_editor_metrics.h"
#include "finder/text_editor_preferences.h"
#include "terminal/terminal_surface.h"
#include "screenshot_selection_overlay.h"
#include "screenshot_file_writer.h"
#include <QQmlComponent>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQuickWindow>
#include <QtTest>
#include <QDirIterator>

class ChooserStub final : public QObject {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.freedesktop.portal.FileChooser")
public:
    bool multiple = false;
    bool cancel = false;
public slots:
    QDBusObjectPath OpenFile(const QString &, const QString &, const QVariantMap &options) {
        auto bus = QDBusConnection::sessionBus();
        multiple = options.value("multiple").toBool() && options.contains("filters");
        const auto handle = "/org/freedesktop/portal/desktop/request/" +
            bus.baseService().mid(1).replace('.', '_') + "/" + options["handle_token"].toString();
        auto response = QDBusMessage::createSignal(handle, "org.freedesktop.portal.Request", "Response");
        response << uint(cancel ? 1 : 0) << QVariantMap{{"uris", QStringList{
            QUrl::fromLocalFile("/tmp/中文 %23 #1.jpg").toString(QUrl::FullyEncoded), "file:///tmp/b.png"}}};
        QTimer::singleShot(10, this, [bus, response] { bus.send(response); });
        return QDBusObjectPath(handle);
    }
};

class AppsTest : public QObject {
    Q_OBJECT
    const QString home = QDir::homePath();
    static QByteArray read(const QString &path) {
        QFile file(path);
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    }
    static bool write(const QString &path, const QByteArray &data) {
        QFile file(path);
        return file.open(QIODevice::WriteOnly) && file.write(data) == data.size();
    }
private slots:
    void bigTiff() {
        QTemporaryDir dir;
        const QString path = dir.filePath("航测 影像 #01.TIF");
        QVERIFY(QFile::copy("sparse.tif", path));
        const auto oldSize = QFileInfo(path).size();
        QVERIFY(oldSize < (32 << 20));
        const auto meter = std::make_shared<Picture::Meter>();
        QElapsedTimer elapsed;
        elapsed.start();
        const auto preview = Picture::read(path, 1536, 1, {}, meter);
        QVERIFY2(!preview.image.isNull(), qPrintable(preview.error));
        QCOMPARE(preview.size, QSize(320000, 240000));
        QVERIFY(preview.info["格式"].toString().contains("BigTIFF"));
        QVERIFY(preview.raster.sparse);
        QCOMPARE(preview.raster.transform.size(), 6);
        QCOMPARE(preview.raster.transform.at(2).toDouble(), 0.1);
        QVERIFY(Picture::readRaster(path, 1536, {}, meter, {}, true).image.isNull());
        QVERIFY(preview.bytes() <= 1536 * 1536 * 4);
        const auto tile = Picture::read(path, 1024, 1, QRect(301345, 220678, 2, 2), meter);
        QCOMPARE(tile.image.size(), QSize(2, 2));
        QCOMPARE(tile.image.pixelColor(0, 0).alpha(), 0);
        QVERIFY(tile.image.pixelColor(1, 1).red() > tile.image.pixelColor(1, 0).red());
        QVERIFY(preview.info["坐标系"].toString().contains("32650"));
        QCOMPARE(QFileInfo(path).size(), oldSize);
        QVERIFY(!QFileInfo::exists(path + ".ovr"));
        qInfo() << "Sparse BigTIFF: preview and pixel window" << elapsed.elapsed() << "ms";
    }
    void floatElevation() {
        QTemporaryDir dir;
        const auto path = dir.filePath("高程.tif");
        placv::Image elevation(4, 1, placv::PixelType::Float32);
        const float data[] = {-9999, -70, 15, 100};
        std::copy_n(data, 4, elevation.row<float>(0).begin());
        placv::ImageMetadata metadata;
        metadata.bands.resize(1);
        metadata.bands[0].noData = -9999;
        elevation.setMetadata(std::move(metadata));
        placv::writeImage(path.toStdString(), elevation);
        auto meter = std::make_shared<Picture::Meter>();
        const auto preview = Picture::readRaster(path, 512, {}, meter);
        QCOMPARE(preview.image.pixelColor(0, 0).alpha(), 0);
        QCOMPARE(preview.image.pixelColor(1, 0), QColor(Qt::black));
        QCOMPARE(preview.image.pixelColor(2, 0).red(), 128);
        QCOMPARE(preview.image.pixelColor(3, 0), QColor(Qt::white));
        const auto single = Picture::readRaster(path, 512, QRect(2, 0, 1, 1), meter, preview.raster);
        QCOMPARE(single.image.pixelColor(0, 0).red(), 128);
    }
    void rasterPyramids() {
        QTemporaryDir dir;
        const QString path = dir.filePath("多光谱 #1.tiff");
        placv::Image image(4096, 2048, placv::PixelType::UInt8, 4);
        for (size_t y = 0; y < image.height(); ++y) {
            auto row = image.row<uint8_t>(y);
            for (size_t i = 0; i < row.size(); ++i) row[i] = uint8_t((1 + i % 4) * 32);
        }
        placv::writeImage(path.toStdString(), image);
        const auto source = read(path);
        auto meter = std::make_shared<Picture::Meter>();
        const auto rgb = Picture::readRaster(path, 1024, {}, meter);
        QCOMPARE(rgb.raster.bands, 4);
        QCOMPARE(rgb.image.pixelColor(5, 5).red(), 32);
        QCOMPARE(rgb.image.pixelColor(5, 5).blue(), 96);
        Picture::RasterStyle style;
        style.selected = 2;
        const auto gray = Picture::readRaster(path, 512, {}, meter, style);
        QCOMPARE(gray.image.pixelColor(4, 4).red(), 64);
        QCOMPARE(gray.image.pixelColor(4, 4).blue(), 64);
        meter->stop = true;
        QVERIFY(!Picture::buildPyramid(path, meter).isEmpty());
        meter->stop = false;
        const auto error = Picture::buildPyramid(path, meter);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        const auto cached = Picture::readRaster(path, 512, {}, meter);
        QVERIFY(cached.raster.cached);
        QVERIFY(cached.info["读取层级"].toString().startsWith("本地金字塔"));
        QCOMPARE(cached.image.size(), QSize(512, 256));
        QCOMPARE(cached.image.pixelColor(5, 5).red(), 32);
        const auto detail = Picture::readRaster(path, 800, QRect(1200, 900, 800, 600), meter);
        QVERIFY(detail.info["读取层级"].toString().startsWith("原文件"));
        QVERIFY(Picture::removePyramid(path));
        QCOMPARE(read(path), source);
        QVERIFY(!QFileInfo::exists(path + ".ovr"));
        placv::TiffPyramidOptions config;
        config.maxLastEdge = 512;
        QVERIFY(placv::buildTiffPyramid(path.toStdString(), (path + ".ovr").toStdString(), config));
        QVERIFY(QFileInfo::exists(path + ".ovr"));
        const auto internal = Picture::readRaster(path + ".ovr", 512, {}, meter);
        QCOMPARE(internal.info["源概览层数"].toString(), QString("2"));
        QVERIFY(internal.info["读取层级"].toString().contains("512 × 256"));
        const auto existing = Picture::readRaster(path, 512, {}, meter);
        QCOMPARE(existing.info["源概览层数"].toString(), QString("3"));
        QVERIFY(existing.info["读取层级"].toString().contains("512 × 256"));
        QCOMPARE(read(path), source);
    }
    void chooser() {
        if (!qEnvironmentVariableIsSet("PLANUX_ISOLATED_CHOOSER_TEST")) QSKIP("Requires disposable session bus");
        auto bus = QDBusConnection::sessionBus();
        ChooserStub stub;
        QVERIFY(bus.registerService("org.freedesktop.portal.Desktop"));
        QVERIFY(bus.registerObject("/org/freedesktop/portal/desktop", &stub, QDBusConnection::ExportAllSlots));
        ImageSession session(this);
        QSignalSpy chosen(&session, &ImageSession::chosen);
        const auto desktop = qgetenv("PLANUX_DESKTOP");
        qputenv("PLANUX_DESKTOP", "plaos");
        QVERIFY(session.choose("open", "/tmp/中文 %23 #1.jpg", ""));
        QTRY_COMPARE(chosen.size(), 1);
        QCOMPARE(chosen.first().at(1).toStringList(), QStringList({"/tmp/中文 %23 #1.jpg", "/tmp/b.png"}));
        QVERIFY(stub.multiple);
        stub.cancel = true;
        QVERIFY(session.choose("open", "", ""));
        QTRY_VERIFY(!session.choosing());
        QCOMPARE(chosen.size(), 1);
        qputenv("PLANUX_DESKTOP", desktop);
        bus.unregisterObject("/org/freedesktop/portal/desktop");
        bus.unregisterService("org.freedesktop.portal.Desktop");
    }
    void largeJpeg() {
        QTemporaryDir dir;
        const auto path = dir.filePath("large.jpg");
        QImage original(12000, 8000, QImage::Format_Grayscale8);
        original.fill(Qt::gray);
        QVERIFY(original.save(path, "JPEG"));
        original = {};
        auto progress = std::make_shared<Picture::Meter>();
        const auto preview = Picture::read(path, 1536, 1, {}, progress);
        QVERIFY2(!preview.image.isNull(), qPrintable(preview.error));
        QCOMPARE(preview.size, QSize(12000, 8000));
        QCOMPARE(preview.image.size(), QSize(1536, 1024));
        QVERIFY(preview.bytes() <= 1536 * 1024 * 4);
        const auto tile = Picture::read(path, 1200, 1, QRect(5200, 3600, 1200, 800), progress);
        QCOMPARE(tile.image.size(), QSize(1200, 800));
        ImageSession session(this);
        QTimer heartbeat;
        QSignalSpy ticks(&heartbeat, &QTimer::timeout);
        QSignalSpy changes(&session, &ImageSession::progressChanged);
        heartbeat.start(5);
        session.load(path, 1536, 1);
        QVERIFY(!session.task().isEmpty());
        QTRY_VERIFY_WITH_TIMEOUT(session.task().isEmpty(), 10000);
        QVERIFY(!ticks.isEmpty());
        QVERIFY(changes.size() >= 2);
        QCOMPARE(session.dimensions(), preview.size);
        QVERIFY(session.canDetail());
    }
    void picturePipeline() {
        QTemporaryDir dir;
        const auto path = dir.filePath("大图 #2.png");
        QImage image(6400, 3200, QImage::Format_RGB32);
        image.fill(Qt::blue);
        image.setPixelColor(131, 77, Qt::red);
        QVERIFY(image.save(path));
        auto meter = std::make_shared<Picture::Meter>();
        const auto small = Picture::read(path, 800, 1, {}, meter);
        QCOMPARE(small.size, image.size());
        QCOMPARE(small.image.size(), QSize(800, 400));
        QVERIFY(meter->percent > 0);
        const auto tile = Picture::read(path, 300, 1, QRect(100, 50, 200, 200), meter);
        QCOMPARE(tile.image.pixelColor(31, 27), QColor(Qt::red));
        meter->stop = true;
        QVERIFY(Picture::read(path, 800, 1, {}, meter).image.isNull());
        QVariantList edits{QVariantMap{{"kind", "rotate"}}, QVariantMap{{"kind", "crop"},
            {"x", 0.0}, {"y", 0.0}, {"w", 0.5}, {"h", 1.0}}};
        const auto edited = Picture::apply(small.image, edits);
        QCOMPARE(edited.size(), QSize(200, 800));
        const auto dest = dir.filePath("导出.jpg");
        QVERIFY(Picture::save(edited, dest, 85, false).isEmpty());
        QVERIFY(!Picture::save(edited, dest, 85, false).isEmpty());
        QCOMPARE(QImage(dest).size(), edited.size());
        QCOMPARE(QImage(path).size(), image.size());
        const auto pdf = dir.filePath("两页.pdf");
        {
            QPdfWriter writer(pdf);
            QPainter painter(&writer);
            painter.drawText(100, 500, "one");
            QVERIFY(writer.newPage());
            painter.drawText(100, 500, "two");
        }
        auto page = Picture::read(pdf, 640, 2, {}, std::make_shared<Picture::Meter>());
        QCOMPARE(page.pages, 2);
        QVERIFY(!page.image.isNull());
    }
    void viewerOrder() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString first = dir.filePath("图 2.png"), last = dir.filePath("图 10.png");
        QVERIFY(write(last, "a"));
        QVERIFY(write(first, "b"));
        auto result = FileJob::run("images", {last}, {}, false, std::make_shared<std::atomic_bool>(false));
        QCOMPARE(result["paths"].toStringList(), QStringList({first, last}));
    }
    void viewerTools() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QImage original(900, 220, QImage::Format_RGB32);
        original.fill(Qt::white);
        QPainter paint(&original);
        paint.setFont(QFont("DejaVu Sans", 64));
        paint.drawText(original.rect(), Qt::AlignCenter, "PLANUX 2026");
        paint.end();
        auto progress = std::make_shared<Picture::Meter>();
        QString error;
        const auto letters = Picture::recognize(original, progress, error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QVERIFY2(letters.contains("2026"), qPrintable(letters));
        const auto path = dir.filePath("测试 #01.png");
        const auto other = dir.filePath("测试 %02.png");
        QVERIFY(original.save(path));
        QVERIFY(original.copy(0, 0, 80, 60).save(other));
        ImageSession session(this);
        QSignalSpy notices(&session, &ImageSession::notice);
        QSignalSpy failed(&session, &ImageSession::failed);
        session.load(path, 1800, 1);
        session.load(other, 1800, 1);
        QTRY_VERIFY(session.task().isEmpty());
        QCOMPARE(session.dimensions(), QSize(80, 60));
        session.render({QVariantMap{{"kind", "rotate"}}});
        QTRY_VERIFY(session.task().isEmpty());
        QCOMPARE(session.dimensions(), QSize(60, 80));
        session.exportTo(dir.filePath("a.png"), 0, 90, false);
        QTRY_VERIFY(session.task().isEmpty());
        QCOMPARE(QImage(dir.filePath("a.png")).size(), QSize(60, 80));
        session.batch({path, other}, dir.path(), "jpg", 300, 90);
        QTRY_VERIFY(session.task().isEmpty());
        QCOMPARE(QImage(dir.filePath("测试 #01-导出.jpg")).width(), 300);
        QCOMPARE(QImage(dir.filePath("测试 %02-导出.jpg")).size(), QSize(80, 60));
        QCOMPARE(notices.size(), 1);
        session.load(path, 1800, 1);
        session.cancel();
        QTest::qWait(100);
        QVERIFY(session.dimensions().isEmpty());
        QCOMPARE(failed.size(), 0);
    }
    void animatedImages() {
        QTemporaryDir dir;
        const auto path = dir.filePath("two.gif");
        const auto gif = QByteArray::fromHex("47494638396101000100800000000000ffffff"
            "21f90400050000002c0000000001000100000202440100"
            "21f90400080000002c00000000010001000002024c01003b");
        QVERIFY(write(path, gif));
        const auto frame = Picture::read(path, 1536, 1, {}, std::make_shared<Picture::Meter>());
        QCOMPARE(frame.animation.size(), 2);
        QVERIFY(frame.animation[0].pixelColor(0, 0) != frame.animation[1].pixelColor(0, 0));
        QCOMPARE(frame.delays, QList<int>({50, 80}));
        const auto still = dir.filePath("test.webp");
        const uint8_t pixels[] = {255, 0, 0, 0, 255, 0};
        uint8_t *encoded = nullptr;
        const auto length = WebPEncodeLosslessRGB(pixels, 2, 1, 6, &encoded);
        QVERIFY(length > 0);
        QVERIFY(write(still, QByteArray(reinterpret_cast<char *>(encoded), length)));
        WebPFree(encoded);
        const auto webp = Picture::read(still, 1024, 1, {}, std::make_shared<Picture::Meter>());
        QCOMPARE(webp.image.pixelColor(1, 0), QColor(Qt::green));
        auto *encoder = WebPAnimEncoderNew(2, 1, nullptr);
        QVERIFY(encoder);
        for (int index = 0; index < 2; ++index) {
            WebPPicture picture;
            QVERIFY(WebPPictureInit(&picture));
            picture.width = 2;
            picture.height = 1;
            picture.use_argb = 1;
            const uint8_t blue[] = {0, 0, 255, 0, 0, 255};
            QVERIFY(WebPPictureImportRGB(&picture, index ? blue : pixels, 6));
            QVERIFY(WebPAnimEncoderAdd(encoder, &picture, index * 100, nullptr));
            WebPPictureFree(&picture);
        }
        QVERIFY(WebPAnimEncoderAdd(encoder, nullptr, 200, nullptr));
        WebPData data{};
        QVERIFY(WebPAnimEncoderAssemble(encoder, &data));
        WebPAnimEncoderDelete(encoder);
        QVERIFY(write(still, QByteArray(reinterpret_cast<const char *>(data.bytes), data.size)));
        WebPDataClear(&data);
        const auto movie = Picture::read(still, 1024, 1, {}, std::make_shared<Picture::Meter>());
        QCOMPARE(movie.animation.size(), 2);
        QCOMPARE(movie.delays, QList<int>({100, 100}));
    }
    void documents() {
        const QString dest = home + "/note.txt";
        TextDocument doc;
        doc.open("");
        QVERIFY(doc.writable());
        doc.setText("第 1 行\nhello");
        doc.saveAs(dest);
        QTRY_VERIFY(!doc.busy());
        QCOMPARE(doc.path(), dest);
        QCOMPARE(read(dest), doc.text().toUtf8());
        QVERIFY(!doc.modified());
        QVERIFY(write(dest, "other"));
        doc.setText("unsaved");
        doc.save();
        QTRY_VERIFY(!doc.busy());
        QVERIFY(doc.modified() && !doc.error().isEmpty());
        QCOMPARE(read(dest), "other");
        doc.saveAs(home + "/copy.txt");
        QTRY_VERIFY(!doc.busy());
        QCOMPARE(read(home + "/copy.txt"), "unsaved");
        doc.saveAs(dest);
        QTRY_VERIFY(!doc.busy());
        QCOMPARE(read(dest), "other");
        QVERIFY(!doc.error().isEmpty());
    }
    void files() {
        const auto stop = std::make_shared<std::atomic_bool>(false);
        const auto root = home + "/资料";
        QVERIFY(QDir().mkpath(root + "/sub"));
        QVERIFY(write(root + "/sub/Hello.txt", "hello"));
        QVERIFY(write(root + "/.hidden", "data"));
        const auto search = FileJob::run("search", {root}, "HELLO", false, stop);
        QCOMPARE(search["paths"].toStringList(), QStringList{root + "/sub/Hello.txt"});
        const auto zip = FileJob::run("zip", {root}, "资料.zip", false, stop);
        QVERIFY2(zip.contains("path"), qPrintable(zip["error"].toString()));
        const auto unpack = FileJob::run("extract", {zip["path"].toString()}, "", false, stop);
        QVERIFY2(unpack.contains("path"), qPrintable(unpack["error"].toString()));
        QCOMPARE(unpack["path"].toString(), home + "/资料 (2)");
        QCOMPARE(read(unpack["path"].toString() + "/资料/sub/Hello.txt"), "hello");
        QCOMPARE(read(unpack["path"].toString() + "/资料/.hidden"), "data");
        QVERIFY(FileJob::run("extract", {home + "/escape.zip"}, "", false, stop).contains("error"));
        QVERIFY(!QFileInfo::exists(home + "/escape"));
        QCOMPARE(QDir(home).entryList({".planux-*"}, QDir::Hidden | QDir::Dirs).size(), 0);
        *stop = true;
        QVERIFY(FileJob::run("zip", {root}, "cancelled.zip", false, stop).contains("error"));
        QVERIFY(!QFileInfo::exists(home + "/cancelled.zip"));
    }
    void terminal() {
        TerminalSurface pane;
        pane.setSize({800, 400});
        QVERIFY(!pane.connectHost("-oProxyCommand=bad"));
        QVERIFY(!pane.connectHost("host; false"));
        QVERIFY(!pane.composeAgent(""));
        QVERIFY(pane.start(home));
        pane.sendText("printf 'Planux%s\\n' 'SearchResult'\r");
        QTRY_VERIFY_WITH_TIMEOUT(pane.findText("planuxsearchresult", false), 5000);
        QCOMPARE(pane.selectedText(), "PlanuxSearchResult");
        if (QFileInfo(qEnvironmentVariable("SHELL")).fileName()=="bash" && !qEnvironmentVariableIsSet("PLANUX_PLAIN_SHELL")) {
            QTRY_VERIFY_WITH_TIMEOUT(!pane.commandBlocks().isEmpty(), 5000);
            auto block=pane.commandBlocks().first().toMap();
            QVERIFY(block["command"].toString().startsWith("printf"));
            QCOMPARE(block["output"].toString(), "PlanuxSearchResult");
            pane.sendText("false\r");
            QTRY_COMPARE(pane.commandBlocks().size(), 2);
            QCOMPARE(pane.commandBlocks().first().toMap()["status"].toInt(), 1);
            pane.clearScrollback();
            QVERIFY(pane.commandBlocks().isEmpty());
        }
        QVERIFY(pane.findText("PLANUXSEARCHRESULT", true));
        QVERIFY(!pane.pastePaths({QUrl::fromLocalFile("/tmp/a\nb")}));
        QVERIFY(pane.pastePaths({QUrl::fromLocalFile("/tmp/a'b")}));
        pane.closeSession();
    }
    void finderScreenshots() {
        if (!qEnvironmentVariableIsSet("PLANUX_ISOLATED_CHOOSER_TEST")) QSKIP("Needs isolated HOME");
        FinderModel finder;
        const auto folder = home + "/我的 图片/Screenshots";
        QCOMPARE(finder.screenshotsPath(), folder);
        const int originalColumn = finder.sortColumn();
        const bool originalDescending = finder.sortDescending();
        QVERIFY(!QFileInfo::exists(folder));
        QVERIFY(finder.setPath(folder));
        QTRY_VERIFY(!finder.loading());
        QVERIFY(QFileInfo(folder).isDir());
        QCOMPARE(finder.rowCount(), 0);
        QImage frame(32, 32, QImage::Format_RGB32);
        frame.fill(Qt::green);
        const auto first = ScreenshotFileWriter::save(frame);
        QVERIFY(first.ok);
        QCOMPARE(QFileInfo(first.path).absolutePath(), folder);
        QFile old(first.path);
        QVERIFY(old.open(QIODevice::ReadWrite));
        QVERIFY(old.setFileTime(QDateTime::currentDateTime().addDays(-1), QFileDevice::FileModificationTime));
        old.close();
        QTRY_COMPARE(finder.rowCount(), 1);
        const auto second = ScreenshotFileWriter::save(frame);
        QVERIFY(second.ok);
        QTRY_COMPARE(finder.rowCount(), 2);
        QCOMPARE(finder.pathAt(0), second.path);
        QCOMPARE(finder.pathAt(1), first.path);
        finder.sortByColumn(1);
        QTRY_COMPARE(finder.pathAt(0), first.path);
        QVERIFY(finder.setPath(home));
        QCOMPARE(finder.sortColumn(), originalColumn);
        QCOMPARE(finder.sortDescending(), originalDescending);
        FinderModel reopened;
        QVERIFY(reopened.setPath(folder));
        QTRY_COMPARE(reopened.pathAt(0), second.path);
    }
    void capture() {
        QQuickWindow window;
        window.resize(800, 500);
        ScreenshotSelectionOverlay overlay(&window);
        const auto folder = home + "/pictures";
        overlay.setPicturesRoot(folder);
        QImage copied;
        overlay.setClipboardPublisher([&](const QByteArray &png) { return copied.loadFromData(png); });
        overlay.setCaptureRequest([](auto deliver) {
            QImage frame(800, 500, QImage::Format_RGB32);
            frame.fill(Qt::white);
            deliver(frame);
            return true;
        });
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        QVERIFY(overlay.start());
        auto drag = [&](QPoint from, QPoint to) {
            QTest::mousePress(&window, Qt::LeftButton, {}, from);
            QTest::mouseMove(&window, to);
            QTest::mouseRelease(&window, Qt::LeftButton, {}, to);
        };
        drag({100, 60}, {700, 360});
        using Action = ScreenshotSelectionOverlay::Action;
        const auto button = [&](Action action) { return overlay.toolbarButton(action).center().toPoint(); };
        QTest::mouseClick(&window, Qt::LeftButton, {}, button(Action::Mask));
        drag({180, 120}, {280, 200});
        QTest::keyClick(&window, Qt::Key_Z, Qt::ControlModifier);
        QTest::keyClick(&window, Qt::Key_Z, Qt::ControlModifier | Qt::ShiftModifier);
        QTest::mouseClick(&window, Qt::LeftButton, {}, button(Action::Arrow));
        drag({310, 200}, {450, 200});
        QTest::keyClick(&window, Qt::Key_C, Qt::ControlModifier);
        QTRY_VERIFY(!overlay.isActive());
        QCOMPARE(copied.size(), QSize(600,300));
        QCOMPARE(copied.pixelColor(110,90), QColor(Qt::black));
        QVERIFY(copied.pixelColor(250,140) != QColor(Qt::white));
        QVERIFY(!QFileInfo::exists(folder));
        QVERIFY(overlay.start());
        QTest::keyClick(&window, Qt::Key_Return);
        QTRY_VERIFY(!overlay.isActive());
        QTRY_COMPARE(overlay.pendingWrites(), 0);
        QCOMPARE(copied.size(), QSize(800,500));
        QDirIterator png(folder, {"*.png"}, QDir::Files, QDirIterator::Subdirectories);
        QVERIFY(png.hasNext());
    }
    void shortcutGuide() {
        QQmlEngine engine;
        engine.addImportPath(QDir::currentPath() + "/linux-desktop/qml");
        engine.rootContext()->setContextProperty("assetProvider", QVariantMap{});
        QQmlComponent component(&engine);
        component.setData(R"(
import QtQuick
import QtQuick.Window
import PlaosDesktop 1.0
Window {
    id: host
    width: 740; height: 620; visible: true
    property int matchCount: guide.matches.length
    property bool guideOpen: guide.fixtureVisible
    property string scopes: guide.matches.map(row => row.scope).join(",")
    property bool discoverable: sidebar.filteredEntries().includes("键盘快捷键")
    SettingsSidebar {
        id: sidebar
        width: 232; height: parent.height; searchText: "快捷键"
        onShortcutGuideRequested: guide.present()
    }
    SettingsCatalogPane {
        id: keyboard
        anchors.left: sidebar.right; anchors.right: parent.right
        height: parent.height
        pageTitle: "键盘"; pageKind: "键盘"
        onShortcutGuideRequested: guide.present()
    }
    ShortcutGuide { id: guide; parentWindow: host }
    BuiltinMenuCommands { id: commands }
    function checkScopes() {
        guide.category = guide.categories.indexOf("终端")
        if (guide.matches.length !== 1 || guide.matches[0].scope !== "终端") return false
        guide.query = "不存在的快捷键"
        if (guide.matches.length !== 0) return false
        commands.run("clearFilter", guide, null)
        return guide.category === 0 && !guide.query && guide.matches.length > 60
    }
})", QUrl::fromLocalFile(QDir::currentPath() + "/ShortcutGuideTest.qml"));
        QTRY_VERIFY(!component.isLoading());
        QVERIFY2(component.isReady(), qPrintable(component.errorString()));
        QScopedPointer<QObject> root(component.create());
        auto *host = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(host && QTest::qWaitForWindowExposed(host));
        auto *guide = root->findChild<QQuickWindow *>("shortcutGuideWindow");
        QVERIFY(guide);
        QVERIFY(root->property("discoverable").toBool());
        QVERIFY(!root->property("guideOpen").toBool());
        // Activate the real first keyboard settings row, including its pointer handler.
        QTest::mouseClick(host, Qt::LeftButton, {}, QPoint(330, 42));
        QTRY_VERIFY(root->property("guideOpen").toBool());
        QVERIFY(QTest::qWaitForWindowExposed(guide));
        guide->setProperty("query", "ctrl + shift + f");
        QCOMPARE(root->property("scopes").toString(), "访达,终端");
        QVariant checked;
        QVERIFY(QMetaObject::invokeMethod(root.data(), "checkScopes", Q_RETURN_ARG(QVariant, checked)));
        QVERIFY(checked.toBool());
        guide->setProperty("query", "旋转");
        QCOMPARE(root->property("scopes").toString(), "图片查看器");
        guide->setProperty("query", "Ctrl+Shift+S");
        QCOMPARE(root->property("scopes").toString(), "截图");
        QTest::keyClick(guide, Qt::Key_Escape);
        QTRY_VERIFY(root->property("matchCount").toInt() > 60);
        QTest::keyClick(guide, Qt::Key_Escape);
        QTRY_VERIFY(!root->property("guideOpen").toBool());
    }
    void windows() {
        qmlRegisterType<TextDocument>("PlaosDocuments",1,0,"TextDocument");
        qmlRegisterType<TextEditorMetrics>("PlaosDocuments",1,0,"TextEditorMetrics");
        qmlRegisterType<TerminalSurface>("PlaosTerminal",1,0,"TerminalSurface");
        PlanuxApps services;
        TextEditorPreferences preferences;
        FinderModel finder;
        DesktopInputRouter input;
        QQmlEngine engine;
        engine.rootContext()->setContextProperty("inputRouter", &input);
        engine.addImportPath(QDir::currentPath() + "/linux-desktop/qml");
        engine.rootContext()->setContextProperty("planuxApps", &services);
        engine.rootContext()->setContextProperty("textEditorPreferences", &preferences);
        engine.rootContext()->setContextProperty("fileModel", &finder);
        engine.rootContext()->setContextProperty("assetProvider", QVariantMap{});
        const auto settings = QJsonDocument::fromJson(read("linux-desktop/data/fixtures/settings.json")).object();
        engine.rootContext()->setContextProperty("settingsFixture", settings.toVariantMap());
        QImage pic(120, 80, QImage::Format_RGB32);
        pic.fill(Qt::green);
        const auto path = home + "/a.png";
        QVERIFY(pic.save(path));
        QVERIFY(pic.save(home + "/b.png"));
        QSignalSpy imageRequest(&finder, &FinderModel::imageRequested);
        QVERIFY(finder.openWith(path, "builtin:image-viewer"));
        QCOMPARE(imageRequest.size(), 1);
        QCOMPARE(imageRequest.at(0).first().toString(), path);
        engine.rootContext()->setContextProperty("imagePath", path);
        QTemporaryDir geoDir;
        const auto geoPath = geoDir.filePath("地图 #1.tif");
        QVERIFY(QFile::copy("sparse.tif", geoPath));
        engine.rootContext()->setContextProperty("geoPath", geoPath);
        QQmlComponent component(&engine);
        component.setData(R"(
import QtQuick
import QtQuick.Window
import PlaosDesktop 1.0
Window {
    id: root
    width: 1050; height: 800; visible: true
    property point contentGlobalOrigin: Qt.point(0, 0)
    property int count: host.editorWindows.length
    property bool loaded: viewer.ready && viewer.siblings.length === 2
    property bool geoLoaded: viewer.ready && viewer.raster && viewer.session.sparse
    property bool geoDetail: viewer.ready && viewer.raster && !viewer.session.sparse
        && viewer.session.region.x <= 301345 && viewer.session.region.x + viewer.session.region.width > 301345
        && viewer.session.region.y <= 220678 && viewer.session.region.y + viewer.session.region.height > 220678
    function openGeo() { viewer.openImage(geoPath) }
    function inspectGeo() {
        viewer.jumpTo(301345, 220678)
        return viewer.coordinates(1, 2)
    }
    function restorePhoto() { viewer.openImage(imagePath) }
    property bool opened: picker.visible && !!picker.browser
    property bool splitOK: terminal.split && terminal.sessionCount === 2
    property bool nightOK: terminal.currentSurface !== null && terminal.currentSurface.backgroundColor.toString() === "#09111e"
        && terminal.currentSurface.cursorColor.toString() === "#54ebde"
    property int routes: sidebar.allRoutes().length
    SettingsSidebar { id: sidebar; entries: settingsFixture.sections; width: 230; height: parent.height }
    TerminalWindow { id: terminal; parentWindow: root }
    BuiltinMenuCommands { id: commands }
    EditorHost { id: host; parentWindow: root; transitionDock: null }
    ImageViewerWindow { id: viewer; parentWindow: root }
    PlanuxFileDialog { id: picker; parent: root.contentItem }
    FinderTools { id: tools; parent: root.contentItem; browser: fileModel; storage: null }
    Component.onCompleted: {
        host.editText("")
        host.editText("")
        viewer.openImage(imagePath)
        picker.choose(false, "")
        terminal.showTerminal("")
        terminal.toggleSplit()
        terminal.openTools()
    }
    function testRotate() { viewer.command("rotate"); return viewer.rotated }
    function testPhoto() {
        viewer.command("nextImage")
        viewer.command("prevImage")
        viewer.command("info")
        viewer.editing = true
        return viewer.path === imagePath && viewer.inspector
    }
    function testZoom() {
        viewer.resizeView(16)
        viewer.resizeView(20, 123, 140)
        return viewer.factor
    }
    function testEditor() {
        const w = host.editorWindows[0]
        w.textEditorItem.text = "one two one"
        w.textEditorItem.select(0, 3)
        commands.run("findText", w, w.textEditorItem)
        return w.findNext(false) && w.textEditorItem.selectionStart === 8
    }
    function testTools() {
        picker.reject()
        tools.showMode("search")
        return tools.visible && tools.search
    }
})", QUrl::fromLocalFile(QDir::currentPath() + "/Test.qml"));
        QTRY_VERIFY(!component.isLoading());
        QVERIFY2(component.isReady(), qPrintable(component.errorString()));
        QScopedPointer<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        QCOMPARE(root->property("count").toInt(), 2);
        QTRY_VERIFY(root->property("loaded").toBool());
        auto *window = root->findChild<QQuickWindow *>("imageViewerWindow");
        QVERIFY(window);
        auto *viewport = window->findChild<QObject *>("photoViewport");
        QVERIFY(viewport);
        QVariant zoom;
        QVERIFY(QMetaObject::invokeMethod(root.data(), "testZoom", Q_RETURN_ARG(QVariant, zoom)));
        QCOMPARE(zoom.toDouble(), 20.0);
        const auto viewportWidth = viewport->property("width").toDouble();
        const auto anchor = (viewport->property("contentX").toDouble() + 123) / 20;
        QVERIFY(qAbs(anchor - (60 + (123 - viewportWidth / 2) / 16)) < 0.5);
        QVERIFY(root->property("opened").toBool());
        QVERIFY(root->property("splitOK").toBool());
        QVERIFY(root->property("nightOK").toBool());
        auto *panel=root->findChild<QObject *>("terminalTools");
        QVERIFY(panel);
        QTRY_VERIFY(panel->property("visible").toBool());
        for(int page=1;page<=4;page++) {
            QVERIFY(panel->setProperty("page",page));
            QCoreApplication::processEvents();
        }
        QVERIFY(QMetaObject::invokeMethod(panel,"close"));
        QVERIFY(root->property("routes").toInt() >= 20);
        QVariant checked;
        QVERIFY(QMetaObject::invokeMethod(root.data(), "testEditor", Q_RETURN_ARG(QVariant, checked)));
        QVERIFY(checked.toBool());
        QVERIFY(QMetaObject::invokeMethod(root.data(), "testTools", Q_RETURN_ARG(QVariant, checked)));
        QVERIFY(checked.toBool());
        QVariant rotated;
        QVERIFY(QMetaObject::invokeMethod(root.data(), "testPhoto", Q_RETURN_ARG(QVariant, checked)));
        QVERIFY(checked.toBool());
        QTRY_VERIFY(root->property("loaded").toBool());
        QVERIFY(QMetaObject::invokeMethod(root.data(), "openGeo"));
        QTRY_VERIFY(root->property("geoLoaded").toBool());
        QVariant coordinates;
        QVERIFY(QMetaObject::invokeMethod(root.data(), "inspectGeo", Q_RETURN_ARG(QVariant, coordinates)));
        QVERIFY(coordinates.toString().contains("300001.000000"));
        QVERIFY(coordinates.toString().contains("3999999.050000"));
        QTRY_VERIFY(root->property("geoDetail").toBool());
        QVERIFY(QMetaObject::invokeMethod(root.data(), "restorePhoto"));
        QTRY_VERIFY(root->property("loaded").toBool());
        QVERIFY(QMetaObject::invokeMethod(root.data(), "testRotate", Q_RETURN_ARG(QVariant, rotated)));
        QVERIFY(rotated.toBool());
        services.refreshVolumes();
        QTRY_VERIFY(!services.volumes().isEmpty());
    }
};
QTEST_MAIN(AppsTest)
#include "plaos-apps.moc"
