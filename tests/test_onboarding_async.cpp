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

class TestOnboardingAsync : public QObject {
    Q_OBJECT
private slots:
    void gitDetectedWithoutBlockingGui();
};

void TestOnboardingAsync::gitDetectedWithoutBlockingGui() {
#ifdef Q_OS_WIN
    QSKIP("the fake git is a POSIX shell script");
#endif
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    // Slow-but-succeeding fake git: keeps the pending state observable while
    // never blocking the GUI thread.
    QVERIFY(!writeFakeGit(dir.path(), "sleep 2\nexit 0\n").isEmpty());

    // GitRunner::gitProgram() resolves "git" once per process and caches it,
    // so the fake must be first in PATH before the dialog is constructed.
    const QString path = QString::fromUtf8(qgetenv("PATH"));
    qputenv("PATH", (dir.path() + ":" + path).toUtf8());

    QElapsedTimer timer;
    timer.start();
    OnboardingDialog dialog;
    // The constructor must return immediately: the probe runs off-thread.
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

    // Pending state while the off-thread probe is in flight.
    QCOMPARE(status->text(), QString("Checking for Git…"));
    QVERIFY(progress->isVisible());
    QVERIFY(!next->isEnabled());
    QVERIFY(!refresh->isEnabled());

    bool finished = false;
    for (int i = 0; i < 100 && !finished; ++i) {
        QTest::qWait(50);
        finished = status->text() != QString("Checking for Git…");
    }
    QVERIFY2(finished, "git check did not finish within 5 s");

    QVERIFY(status->text().contains("Git was detected"));
    QVERIFY(next->isEnabled());
    QVERIFY(refresh->isEnabled());
    QVERIFY(progress->isHidden());

    // Successful onboarding completion: Next accepts the dialog.
    dialog.accept();
    QCOMPARE(dialog.result(), QDialog::Accepted);
}

QTEST_MAIN(TestOnboardingAsync)
#include "test_onboarding_async.moc"
