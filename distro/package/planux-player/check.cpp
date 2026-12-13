#include "player.h"
#include "PlanuxFinder.h"
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickWindow>
#include <QtTest>

class PlayerCheck : public QObject {
    Q_OBJECT
    const QString first = QDir::current().absoluteFilePath("片段 #1 100%.mp4");
    const QString next = QDir::current().absoluteFilePath("next.mkv");
    const QString broken = QDir::current().absoluteFilePath("broken.mp4");

private slots:
    void initTestCase() {
        QCoreApplication::setOrganizationName("PlanuxTest");
        qmlRegisterType<Player>("Planux.Video", 1, 0, "VideoSurface");
    }

    void playback() {
        PlanuxFinder finder;
        QQmlApplicationEngine engine;
        engine.rootContext()->setContextProperty("planuxFinder", &finder);
        engine.load(QUrl("qrc:/Main.qml"));
        QCOMPARE(engine.rootObjects().size(), 1);
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        auto *player = window->findChild<Player *>();
        QVERIFY(player);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        QVERIFY(player->path().isEmpty());
        if (qEnvironmentVariableIsSet("PLAYER_CHECK_CAPTURE"))
            window->grabWindow().save(qEnvironmentVariable("PLAYER_CHECK_CAPTURE") + "/empty.png");
        player->open({QUrl("https://example.invalid/video.mp4")}, false);
        QVERIFY(player->path().isEmpty());
        player->open({QUrl::fromLocalFile(first), QUrl::fromLocalFile(next)}, false);
        QCOMPARE(player->files().size(), 2);
        QTRY_VERIFY_WITH_TIMEOUT(player->position() > 0.25, 8000);
        QCOMPARE(player->path(), first);
        QVERIFY(player->duration() > 11);
        QVERIFY(player->error().isEmpty());
        QTRY_COMPARE(player->audioTracks().size(), 2);
        QTest::keyClick(window, Qt::Key_Space);
        QTRY_VERIFY(player->paused());
        QTest::qWait(180);
        const auto position = player->position();
        QTest::qWait(180);
        QVERIFY(qAbs(player->position() - position) < .1);
        const auto image = window->grabWindow();
        QVERIFY(!image.isNull());
        QCOMPARE(image.pixelColor(image.width() / 3, image.height() / 2).alpha(), 255);
        QVERIFY(image.pixelColor(image.width() / 3, image.height() / 2) !=
                image.pixelColor(2 * image.width() / 3, image.height() / 2));
        if (qEnvironmentVariableIsSet("PLAYER_CHECK_CAPTURE"))
            image.save(qEnvironmentVariable("PLAYER_CHECK_CAPTURE") + "/playing.png");
        QTest::keyClick(window, Qt::Key_L, Qt::ControlModifier);
        QTRY_VERIFY(window->property("queueOpen").toBool());
        auto *optionsButton = window->findChild<QQuickItem *>("optionsButton");
        auto *options = window->findChild<QObject *>("playbackOptions");
        QVERIFY(optionsButton && options);
        QTest::qWait(100);
        QTest::mouseClick(window, Qt::LeftButton, {}, optionsButton->mapToScene(optionsButton->boundingRect().center()).toPoint());
        QTRY_VERIFY(options->property("visible").toBool());
        QTest::qWait(150);
        if (qEnvironmentVariableIsSet("PLAYER_CHECK_CAPTURE"))
            window->grabWindow().save(qEnvironmentVariable("PLAYER_CHECK_CAPTURE") + "/options.png");
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!options->property("visible").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!window->property("queueOpen").toBool());
        auto *timeline = window->findChild<QQuickItem *>("timeline");
        QVERIFY(timeline);
        QTest::mouseClick(window, Qt::LeftButton, {}, timeline->mapToScene(timeline->boundingRect().center()).toPoint());
        QTRY_VERIFY(qAbs(player->position() - 6) < .25);
        player->setSpeed(1.5);
        QTRY_COMPARE(player->speed(), 1.5);
        player->setVolume(34);
        QTRY_COMPARE(player->volume(), 34);
        player->setMuted(true);
        QTRY_VERIFY(player->muted());
        player->chooseTrack(false, 2);
        QTRY_COMPARE(player->audioId(), 2);
        player->addSubtitle(QUrl::fromLocalFile(QDir::current().absoluteFilePath("测试 #1.srt")));
        QTRY_VERIFY(player->subtitleId() > 0);
        player->chooseTrack(true, 0);
        QTRY_COMPARE(player->subtitleId(), 0);
        player->seek(11.7);
        player->toggle();
        QTRY_COMPARE_WITH_TIMEOUT(player->path(), next, 4000);
        QTRY_VERIFY_WITH_TIMEOUT(player->ended(), 5000);
        player->toggle();
        QTRY_VERIFY(!player->ended() && player->position() > 0);
        player->open({QUrl::fromLocalFile(broken)}, false);
        QTRY_VERIFY(!player->error().isEmpty());
        player->open({QUrl::fromLocalFile(first)}, false);
        QTRY_VERIFY(player->position() > .2);
        QVERIFY(player->error().isEmpty());
        const auto longer = QUrl::fromLocalFile(QDir::current().absoluteFilePath("long.mkv"));
        player->open({longer, longer}, true);
        QCOMPARE(player->files().size(), 2);
        player->playAt(1);
        QTRY_VERIFY(player->duration() >= 70);
        player->seek(15);
        QTRY_VERIFY(player->position() >= 14);
        player->playAt(0);
        QTRY_VERIFY(player->ready() && player->position() > 0);
        player->playAt(1);
        QTRY_VERIFY(player->position() >= 14 && player->position() < 20);
        player->removeAt(0);
        QCOMPARE(player->index(), 0);
        QCOMPARE(player->path(), longer.toLocalFile());
        player->removeAt(0);
        QVERIFY(player->files().isEmpty());
        QVERIFY(!player->ready());
        player->open({QUrl::fromLocalFile(broken), QUrl::fromLocalFile(next)}, false);
        player->playAt(1);
        QTRY_VERIFY(player->ready() && player->path() == next);
        QVERIFY(player->error().isEmpty());
        player->setRepeatMode(2);
        player->open({QUrl::fromLocalFile(first), QUrl::fromLocalFile(next)}, false);
        player->playAt(1);
        QTRY_VERIFY(player->ready() && player->duration() < 3 && player->duration() > 0);
        player->seek(1.7);
        QTRY_VERIFY(player->ready() && player->path() == first);
        QTRY_COMPARE(player->audioTracks().size(), 2);
        player->setRepeatMode(1);
        player->seek(11);
        QTRY_VERIFY(player->position() > 10);
        QTRY_VERIFY(player->ready() && player->position() < 2 && player->path() == first);
        window->close();
    }
};

QTEST_MAIN(PlayerCheck)
#include "check.moc"
