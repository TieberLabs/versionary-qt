#include <QtTest/QtTest>
#include <QFile>
#include <QProcess>

#ifndef CHECK_SCRIPT
#error "CHECK_SCRIPT must be defined by CMake (tests/CMakeLists.txt)"
#endif
#ifndef CHECK_UI_DIR
#error "CHECK_UI_DIR must be defined by CMake (tests/CMakeLists.txt)"
#endif

class TestGrepGateSyncGitRunner : public QObject {
    Q_OBJECT
private slots:
    void gatePassesOnCleanTree();
};

void TestGrepGateSyncGitRunner::gatePassesOnCleanTree() {
    const QString script = QString::fromLatin1(CHECK_SCRIPT);
    const QString uiDir = QString::fromLatin1(CHECK_UI_DIR);
    QVERIFY2(QFile::exists(script),
             qPrintable(QString("grep gate script not found: %1").arg(script)));
    QVERIFY2(QFile::exists(uiDir + "/OnboardingDialog.cpp"),
             qPrintable(QString("UI source dir not found: %1").arg(uiDir)));

    const int exitCode = QProcess::execute(script, {uiDir});
    QVERIFY2(exitCode == 0,
             qPrintable(QString("grep gate reported synchronous GitRunner calls (exit %1)").arg(exitCode)));
}

QTEST_MAIN(TestGrepGateSyncGitRunner)
#include "test_grep_gate_sync_gitrunner.moc"
