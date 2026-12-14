#include "ui/OnboardingDialog.h"

#include <QElapsedTimer>
#include <QFile>
#include <QProgressBar>
#include <QPushButton>
#include <QTemporaryDir>
#include <QtTest/QtTest>

#include <QLabel>

namespace {

// Writes a fake `git` that runs the given shell body and returns its path.
QString writeFakeGit(const QString &dir, const QString &body) {
    const QString path = dir + "/git";
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly))
        return {};
    f.write("#!/bin/sh\n");
    f.write(body.toUtf8());
    f.close();
    QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner |
                               QFile::ExeOwner);
    return path;
}

} // namespace

class TestOnboardingHangingGit : public QObject {
    Q_OBJECT
private slots:
    void hangingGitDoesNotBlockAndFinishes();
};

void TestOnboardingHangingGit::hangingGitDoesNotBlockAndFinishes() {
#ifdef Q_OS_WIN
    QSKIP("the fake git is a POSIX shell script");
#endif
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    // Stubbed hanging git: never exits on its own. IsGitInstalled() blocks
    // up to 10 s internally, but that must happen off the GUI thread.
    QVERIFY(!writeFakeGit(dir.path(), "sleep 25\nexit 0\n").isEmpty());

    const QString path = QString::fromUtf8(qgetenv("PATH"));
    qputenv("PATH", (dir.path() + ":" + path).toUtf8());

    QElapsedTimer timer;
    timer.start();
    OnboardingDialog dialog;
    QVERIFY2(timer.elapsed() < 1000,
             qPrintable(QString("OnboardingDialog blocked the GUI thread for %1 ms")
                            .arg(timer.elapsed())));

    dialog.show();
    QVERIFY(QTest::qWaitForWindowExposed(&dialog, 5000));

    auto *status = dialog.findChild<QLabel *>("onboardingStatus");
    auto *progress = dialog.findChild<QProgressBar *>("onboardingProgress");
    auto *next = dialog.findChild<QPushButton *>("onboardingNext");
    auto *refresh = dialog.findChild<QPushButton *>("onboardingRefresh");
    QVERIFY(status);
    QVERIFY(progress);
    QVERIFY(next);
    QVERIFY(refresh);

    // Still pending right after construction: GUI thread was not blocked.
    QCOMPARE(status->text(), QString("Checking for Git…"));
    QVERIFY(progress->isVisible());
    QVERIFY(!next->isEnabled());
    QVERIFY(!refresh->isEnabled());

    // The 10 s waitForFinished runs on the worker; the check eventually
    // finishes (git reported not installed) and the UI updates.
    bool finished = false;
    for (int i = 0; i < 300 && !finished; ++i) {
        QTest::qWait(50);
        finished = status->text() != QString("Checking for Git…");
    }
    QVERIFY2(finished, "git check did not finish within 15 s");
    QVERIFY(status->text().contains("Git was not detected"));
    QVERIFY(!next->isEnabled());
    QVERIFY(refresh->isEnabled());
    QVERIFY(progress->isHidden());
}

QTEST_MAIN(TestOnboardingHangingGit)
#include "test_onboarding_hanging_git.moc"
