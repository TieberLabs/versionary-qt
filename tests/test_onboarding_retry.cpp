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

class TestOnboardingRetry : public QObject {
    Q_OBJECT
private slots:
    void refreshRetriesAfterFailureAndRecovers();
};

void TestOnboardingRetry::refreshRetriesAfterFailureAndRecovers() {
#ifdef Q_OS_WIN
    QSKIP("the fake git is a POSIX shell script");
#endif
    QTemporaryDir dir;
    QVERIFY(dir.isValid());

    // First probe fails (git still missing/broken), second succeeds.
    const QString counter = dir.filePath("count");
    const QString body =
        "count=$(cat '" + counter + "' 2>/dev/null || echo 0)\n"
        "count=$((count + 1))\n"
        "echo \"$count\" > '" + counter + "'\n"
        "if [ \"$count\" -lt 2 ]; then exit 127; fi\n"
        "exit 0\n";
    QVERIFY(!writeFakeGit(dir.path(), body).isEmpty());

    // GitRunner::gitProgram() resolves "git" once per process and caches it,
    // so the fake must be first in PATH before the dialog is constructed.
    const QString path = QString::fromUtf8(qgetenv("PATH"));
    qputenv("PATH", (dir.path() + ":" + path).toUtf8());

    OnboardingDialog dialog;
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

    // First probe: broken git -> explicit status, Next stays disabled.
    bool failed = false;
    for (int i = 0; i < 100 && !failed; ++i) {
        QTest::qWait(50);
        failed = status->text() != QString("Checking for Git…");
    }
    QVERIFY2(failed, "git check did not finish within 5 s");
    QVERIFY(status->text().contains("Git was not detected"));
    QVERIFY(!next->isEnabled());
    QVERIFY(refresh->isEnabled());
    QVERIFY(progress->isHidden());

    // Refresh must start a new (non-blocking) check and pick up the fix.
    refresh->click();
    bool recovered = false;
    for (int i = 0; i < 100 && !recovered; ++i) {
        QTest::qWait(50);
        recovered = status->text().contains("Git was detected");
    }
    QVERIFY2(recovered, "refresh did not recover within 5 s");
    QVERIFY(next->isEnabled());
    QVERIFY(progress->isHidden());
}

QTEST_MAIN(TestOnboardingRetry)
#include "test_onboarding_retry.moc"