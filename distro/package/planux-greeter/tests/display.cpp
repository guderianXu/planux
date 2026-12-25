// Only linked into the test executable, never the installed login compositor.
#include <QQuickWindow>
#include <QTest>
#include <QTimer>
#include <unistd.h>

static void inspectLogin()
{
    if (geteuid() == 0 || qEnvironmentVariable("QT_QPA_PLATFORM") != "offscreen")
        qFatal("Expected an isolated offscreen test");
    auto *poll = new QTimer(qApp);
    QObject::connect(poll, &QTimer::timeout, poll, [poll] {
        auto windows = QGuiApplication::topLevelWindows();
        if (windows.size() != 1)
            return;
        auto *window = qobject_cast<QQuickWindow *>(windows.first());
        if (!window || !window->isExposed())
            return;
        const auto image = window->grabWindow();
        QSet<QRgb> colors;
        for (int y = 0; y < image.height(); y += 8)
            for (int x = 0; x < image.width(); x += 8)
                colors.insert(image.pixel(x, y));
        if (colors.size() < 16)
            return;
        poll->stop();
        qInfo() << "Rendered login" << image.size() << colors.size() << "colors";
        auto submit = [window](Qt::Key key) {
            QTest::keyClick(window, key);
            QTest::keyClick(window, Qt::Key_Return);
        };
        const QByteArray page = qgetenv("TEST_LOGIN_PAGE");
        if (page == "--install") {
            QCoreApplication::quit();
            return;
        }
        submit(Qt::Key_A);
        if (page == "--setup") {
            submit(Qt::Key_B);
            submit(Qt::Key_B);
        }
    });
    poll->start(100);
}
Q_COREAPP_STARTUP_FUNCTION(inspectLogin)
