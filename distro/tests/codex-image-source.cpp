// Clipboard checks and synthetic drag source for the private Xvfb display.
#include <QClipboard>
#include <QDir>
#include <QDrag>
#include <QGuiApplication>
#include <QImage>
#include <QMimeData>
#include <QUrl>
#include <QWindow>
#include <QScreen>

class Source final : public QWindow {
public:
    QList<QUrl> urls;
    void mousePressEvent(QMouseEvent *) override
    {
        auto *mime = new QMimeData;
        mime->setUrls(urls);
        auto *drag = new QDrag(this);
        drag->setMimeData(mime);
        drag->exec(Qt::CopyAction);
    }
};

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    if (argc == 3 && QByteArray(argv[1]) == "--feed") {
        // Exclude the sidebar, clock, cursor and blinking composer caret.
        const auto image = app.primaryScreen()->grabWindow(0, 255, 145, 525, 340).toImage();
        return !image.isNull() && image.save(argv[2]) ? 0 : 1;
    }
    if (argc == 3 && QByteArray(argv[1]) == "--expect-bg") {
        const auto image = app.primaryScreen()->grabWindow(0, 248, 90, 1, 1).toImage();
        return !image.isNull() && image.pixelColor(0, 0) == QColor(argv[2]) ? 0 : 1;
    }
    if (argc == 3 && QByteArray(argv[1]) == "--expect-text")
        return app.clipboard()->text() == QString::fromUtf8(argv[2]) ? 0 : 1;
    if (argc == 2 && QByteArray(argv[1]) == "--login-fixture") {
        app.clipboard()->setText("{\n  \"OPENAI_API_KEY\": \"offline-paste-fixture\"\n}\n");
        return app.exec();
    }
    QImage image(96, 64, QImage::Format_RGB32);
    image.fill(Qt::cyan);
    app.clipboard()->setImage(image);
    Source window;
    for (const auto &name : {"a.png", "b.jpg"}) {
        image.fill(name[0] == 'a' ? Qt::red : Qt::blue);
        const auto path = QDir::home().filePath(name);
        if (!image.save(path)) return 1;
        window.urls.append(QUrl::fromLocalFile(path));
    }
    window.setGeometry(0, 540, 130, 100);
    window.show();
    return app.exec();
}
