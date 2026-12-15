#include "ui/WorktreeUtils.h"
#include "models/GitTypes.h"

#include <QTemporaryDir>
#include <QtTest/QtTest>

class TestWorktreeUtils : public QObject {
    Q_OBJECT
private slots:
    void initTestCase() {
        QCoreApplication::setOrganizationName("VersionaryTest");
        QCoreApplication::setApplicationName("VersionaryTest");
    }

    void parseWorktreeList_basic() {
        const QString output =
            "worktree /path/to/main\n"
            "HEAD abc1234\n"
            "branch refs/heads/main\n"
            "\n"
            "worktree /path/to/wt1\n"
            "HEAD def5678\n"
            "branch refs/heads/feature\n"
            "\n"
            "worktree /path/to/wt2\n"
            "HEAD ghi9012\n"
            "branch refs/heads/hotfix\n"
            "locked\n"
            "\n";

        QList<WorktreeInfo> result = WorktreeUtils::parseWorktreeList(output);
        QCOMPARE(result.size(), 3);

        QCOMPARE(result[0].path, QString("/path/to/main"));
        QCOMPARE(result[0].commit, QString("abc1234"));
        QCOMPARE(result[0].branch, QString("main"));
        QVERIFY(!result[0].bare);
        QVERIFY(!result[0].locked);
        QVERIFY(!result[0].prunable);

        QCOMPARE(result[1].path, QString("/path/to/wt1"));
        QCOMPARE(result[1].commit, QString("def5678"));
        QCOMPARE(result[1].branch, QString("feature"));
        QVERIFY(!result[1].locked);

        QCOMPARE(result[2].path, QString("/path/to/wt2"));
        QCOMPARE(result[2].commit, QString("ghi9012"));
        QCOMPARE(result[2].branch, QString("hotfix"));
        QVERIFY(result[2].locked);
    }

    void parseWorktreeList_emptyBranch_detached() {
        const QString output =
            "worktree /path/to/detached\n"
            "HEAD abc1234\n"
            "\n";

        QList<WorktreeInfo> result = WorktreeUtils::parseWorktreeList(output);
        QCOMPARE(result.size(), 1);
        QCOMPARE(result[0].path, QString("/path/to/detached"));
        QCOMPARE(result[0].commit, QString("abc1234"));
        QVERIFY(result[0].branch.isEmpty());
    }

    void parseWorktreeList_bareAndPrunable() {
        const QString output =
            "worktree /path/to/bare\n"
            "HEAD abc1234\n"
            "bare\n"
            "\n"
            "worktree /path/to/prunable\n"
            "HEAD def5678\n"
            "branch refs/heads/old\n"
            "prunable\n"
            "\n";

        QList<WorktreeInfo> result = WorktreeUtils::parseWorktreeList(output);
        QCOMPARE(result.size(), 2);
        QVERIFY(result[0].bare);
        QVERIFY(!result[0].prunable);
        QVERIFY(!result[1].bare);
        QVERIFY(result[1].prunable);
    }

    void buildAddArgs_newBranch() {
        QStringList args = WorktreeUtils::buildAddArgs("/path/to/wt", "feature-branch", true, "main");
        QCOMPARE(args, QStringList({"worktree", "add", "-b", "feature-branch", "main"}));
    }

    void buildAddArgs_newBranch_defaultStartPoint() {
        QStringList args = WorktreeUtils::buildAddArgs("/path/to/wt", "feature-branch", true, "");
        QCOMPARE(args, QStringList({"worktree", "add", "-b", "feature-branch", "HEAD"}));
    }

    void buildAddArgs_existingRef() {
        QStringList args = WorktreeUtils::buildAddArgs("/path/to/wt", "existing-branch", false, "");
        QCOMPARE(args, QStringList({"worktree", "add", "/path/to/wt", "existing-branch"}));
    }

    void buildRemoveArgs_withoutForce() {
        QStringList args = WorktreeUtils::buildRemoveArgs("/path/to/wt", false);
        QCOMPARE(args, QStringList({"worktree", "remove", "/path/to/wt"}));
    }

    void buildRemoveArgs_withForce() {
        QStringList args = WorktreeUtils::buildRemoveArgs("/path/to/wt", true);
        QCOMPARE(args, QStringList({"worktree", "remove", "--force", "/path/to/wt"}));
    }
};

QTEST_MAIN(TestWorktreeUtils)
#include "test_worktreeutils.moc"
