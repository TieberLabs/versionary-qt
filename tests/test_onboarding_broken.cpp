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

class TestOnboardingBrokenGit : public QObject {
    Q_OBJECT
private slots:
    void brokenGitDoesNotBlockAndShowsStatus();
};

void TestOnboardingBrokenGit::brokenGitDoesNotBlockAndShowsStatus() {
#ifdef Q_OS_WIN
    QSKIP("the fake git is a POSIX shell script");
#endif
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    // Slow *and* failing: exercises the pending state and the error path
    // without the old waitForFinished(10000) call being able to hide it.
    QVERIFY(!writeFakeGit(dir.path(), "sleep 2\nexit 127\n").isEmpty());

    // GitRunner::gitProgram() resolves "git" once per process and caches it,
    // so the fake must be first in PATH before the dialog is constructed.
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

    // Still pending right after construction: the probe runs off-thread.
    QCOMPARE(status->text(), QString("Checking for Git…"));
    QVERIFY(progress->isVisible());
    QVERIFY(!refresh->isEnabled());

    bool finished = false;
    for (int i = 0; i < 200 && !finished; ++i) {
        QTest::qWait(50);
        finished = status->text() != QString("Checking for Git…");
    }
    QVERIFY2(finished, "git check did not finish within 10 s");
    QVERIFY(status->text().contains("Git was not detected"));
    QVERIFY(!next->isEnabled());
    QVERIFY(refresh->isEnabled());
    QVERIFY(progress->isHidden());
}

QTEST_MAIN(TestOnboardingBrokenGit)
#include "test_onboarding_broken.moc"
