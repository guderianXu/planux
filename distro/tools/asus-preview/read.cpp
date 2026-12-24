#include <QDir>
#include <QApplication>
#include <QBuffer>
#include <QClipboard>
#include <QFileDialog>
#include <QFileInfo>
#include <QImageReader>
#include <QLabel>
#include <QPlainTextEdit>
#include <QProcess>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    app.setDesktopFileName("planux-read");
    QWidget window;
    window.setWindowTitle("Planux · 截图文字识别");
    window.resize(640, 400);
    QVBoxLayout layout(&window);
    QLabel status("请先将截图复制为图片，再点「读取剪贴板图片」，或打开本地图片。");
    QHBoxLayout actions;
    QPushButton paste("读取剪贴板图片"), open("打开图片…"), copy("复制文字");
    QPlainTextEdit result;
    result.setReadOnly(true);
    layout.addWidget(&status);
    layout.addWidget(&result);
    layout.addLayout(&actions);
    for (auto button : {&paste, &open, &copy}) actions.addWidget(button);
    copy.setEnabled(false);
    QProcess worker;
    QTimer deadline;
    deadline.setSingleShot(true);
    QByteArray png;
    bool fallback = false;
    QString reason;
    auto run = [&] {
        status.setText(fallback ? "正在使用备用引擎 Tesseract…" : "正在本机识别 · PP-OCRv5…");
        deadline.start(fallback ? 18000 : 12000);
        if (fallback) worker.start("/usr/bin/tesseract", {"stdin", "stdout", "-l", "chi_sim+eng", "--psm", "6"});
        else {
            const QString local = app.applicationDirPath()+"/ocr/planux-ocr";
            const QString installed = QStringLiteral(PREVIEW_OCR);
            worker.start(QFileInfo(local).isExecutable() ? local : installed, QStringList{});
        }
    };
    auto finish = [&](bool ok) {
        deadline.stop();
        auto text = QString::fromUtf8(worker.readAllStandardOutput()).trimmed();
        if ((!ok || text.isEmpty()) && !fallback) {
            reason = worker.error() == QProcess::FailedToStart ? worker.errorString() : QString::number(worker.exitCode()) + " " + QString::fromUtf8(worker.readAllStandardError()).left(110);
            fallback = true;
            QTimer::singleShot(0, &window, run);
            return;
        }
        png.clear();
        open.setEnabled(true);
        paste.setEnabled(true);
        if (!ok || text.isEmpty()) {
            status.setText("未识别出文字，请尝试重新框选。");
            return;
        }
        result.setPlainText(text);
        status.setText(fallback ? "识别完成 · Tesseract（PP-OCRv5: " + reason + "）" : "识别完成 · PP-OCRv5");
        copy.setEnabled(true);
    };
    QObject::connect(&worker, &QProcess::started, [&] { worker.write(png); worker.closeWriteChannel(); });
    QObject::connect(&worker, &QProcess::finished, [&](int code, QProcess::ExitStatus s) {
        finish(s == QProcess::NormalExit && code == 0);
    });
    QObject::connect(&worker, &QProcess::errorOccurred, [&](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart) finish(false);
    });
    QObject::connect(&deadline, &QTimer::timeout, &worker, &QProcess::kill);
    auto recognize = [&](const QImage &image) {
        result.clear();
        copy.setEnabled(false);
        if (image.isNull()) { status.setText("没有可读取的图片。"); return; }
        if (qint64(image.width())*image.height()>10000000) { status.setText("图片超过 1000 万像素，请裁剪。"); return; }
        QBuffer buffer(&png);
        if (!buffer.open(QIODevice::WriteOnly | QIODevice::Truncate) || !image.save(&buffer,"PNG")) {
            status.setText("图片编码失败。"); return;
        }
        paste.setEnabled(false);
        open.setEnabled(false);
        fallback = false;
        run();
    };
    QObject::connect(&paste, &QPushButton::clicked, [&] { recognize(app.clipboard()->image()); });
    QObject::connect(&open, &QPushButton::clicked, [&] {
        auto path = QFileDialog::getOpenFileName(&window,"打开截图",{},"图片 (*.png *.jpg *.jpeg *.webp *.bmp)");
        if (!path.isEmpty()) recognize(QImageReader(path).read());
    });
    QObject::connect(&copy, &QPushButton::clicked, [&] { app.clipboard()->setText(result.toPlainText()); });
    window.show();
    if (argc == 2 && QFileInfo(argv[1]).isFile()) recognize(QImageReader(argv[1]).read());
    int rc = app.exec();
    worker.disconnect();
    if (worker.state() != QProcess::NotRunning) { worker.kill(); worker.waitForFinished(1000); }
    return rc;
}
