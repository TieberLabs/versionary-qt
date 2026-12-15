#include "ui/WorktreeModel.h"
#include "models/GitTypes.h"

#include <QtTest/QtTest>

class TestWorktreeModel : public QObject {
    Q_OBJECT
private slots:
    void initTestCase() {
        QCoreApplication::setOrganizationName("VersionaryTest");
        QCoreApplication::setApplicationName("VersionaryTest");
    }

    void setWorktrees_and_data() {
        WorktreeModel model;

        QList<WorktreeInfo> worktrees;
        WorktreeInfo w1;
        w1.path = "/path/to/main";
        w1.branch = "main";
        w1.commit = "abc1234";
        worktrees << w1;

        WorktreeInfo w2;
        w2.path = "/path/to/wt1";
        w2.branch = "feature";
        w2.commit = "def5678";
        worktrees << w2;

        model.setWorktrees(worktrees);
        QCOMPARE(model.rowCount(), 2);

        // Test data for first worktree (main)
        QModelIndex idx0 = model.index(0, 0);
        QCOMPARE(idx0.data(WorktreeModel::PathRole).toString(), QString("/path/to/main"));
        QCOMPARE(idx0.data(WorktreeModel::BranchRole).toString(), QString("main"));
        QCOMPARE(idx0.data(WorktreeModel::CommitRole).toString(), QString("abc1234"));
        QVERIFY(idx0.data(WorktreeModel::IsMainRole).toBool());
        QCOMPARE(idx0.data(WorktreeModel::DisplayNameRole).toString(), QString("main [main]"));

        // Test data for second worktree
        QModelIndex idx1 = model.index(1, 0);
        QCOMPARE(idx1.data(WorktreeModel::PathRole).toString(), QString("/path/to/wt1"));
        QCOMPARE(idx1.data(WorktreeModel::BranchRole).toString(), QString("feature"));
        QCOMPARE(idx1.data(WorktreeModel::CommitRole).toString(), QString("def5678"));
        QVERIFY(!idx1.data(WorktreeModel::IsMainRole).toBool());
        QCOMPARE(idx1.data(WorktreeModel::DisplayNameRole).toString(), QString("wt1 [feature]"));
    }

    void setWorktrees_detachedHead() {
        WorktreeModel model;

        QList<WorktreeInfo> worktrees;
        WorktreeInfo w;
        w.path = "/path/to/detached";
        w.branch = "";
        w.commit = "abc1234";
        worktrees << w;

        model.setWorktrees(worktrees);
        QCOMPARE(model.rowCount(), 1);

        QModelIndex idx = model.index(0, 0);
        QCOMPARE(idx.data(WorktreeModel::BranchRole).toString(), QString(""));
        QCOMPARE(idx.data(WorktreeModel::CommitRole).toString(), QString("abc1234"));
        QCOMPARE(idx.data(WorktreeModel::DetachedOidRole).toString(), QString("abc1234"));
        QCOMPARE(idx.data(WorktreeModel::DisplayNameRole).toString(), QString("detached @abc1234"));
    }

    void updateStatus() {
        WorktreeModel model;

        QList<WorktreeInfo> worktrees;
        WorktreeInfo w;
        w.path = "/path/to/wt";
        w.branch = "feature";
        w.commit = "abc1234";
        worktrees << w;

        model.setWorktrees(worktrees);

        QVariantMap status;
        status["dirty"] = true;
        status["ahead"] = 3;
        status["behind"] = 1;
        status["upstream"] = "origin/feature";
        status["merging"] = false;
        status["rebasing"] = true;

        model.updateStatus(0, status);

        QModelIndex idx = model.index(0, 0);
        QVERIFY(idx.data(WorktreeModel::DirtyRole).toBool());
        QCOMPARE(idx.data(WorktreeModel::AheadRole).toInt(), 3);
        QCOMPARE(idx.data(WorktreeModel::BehindRole).toInt(), 1);
        QCOMPARE(idx.data(WorktreeModel::UpstreamRole).toString(), QString("origin/feature"));
        QVERIFY(!idx.data(WorktreeModel::MergingRole).toBool());
        QVERIFY(idx.data(WorktreeModel::RebasingRole).toBool());
    }

    void clear() {
        WorktreeModel model;

        QList<WorktreeInfo> worktrees;
        WorktreeInfo w;
        w.path = "/path/to/wt";
        w.branch = "feature";
        worktrees << w;

        model.setWorktrees(worktrees);
        QCOMPARE(model.rowCount(), 1);

        model.clear();
        QCOMPARE(model.rowCount(), 0);
        QVERIFY(model.worktrees().isEmpty());
    }

    void roleNames() {
        WorktreeModel model;
        QHash<int, QByteArray> roles = model.roleNames();

        QVERIFY(roles.contains(WorktreeModel::PathRole));
        QVERIFY(roles.contains(WorktreeModel::BranchRole));
        QVERIFY(roles.contains(WorktreeModel::CommitRole));
        QVERIFY(roles.contains(WorktreeModel::IsMainRole));
        QVERIFY(roles.contains(WorktreeModel::DirtyRole));
        QVERIFY(roles.contains(WorktreeModel::AheadRole));
        QVERIFY(roles.contains(WorktreeModel::BehindRole));
        QVERIFY(roles.contains(WorktreeModel::UpstreamRole));
        QVERIFY(roles.contains(WorktreeModel::MergingRole));
        QVERIFY(roles.contains(WorktreeModel::RebasingRole));
        QVERIFY(roles.contains(WorktreeModel::LockedRole));
        QVERIFY(roles.contains(WorktreeModel::PrunableRole));
        QVERIFY(roles.contains(WorktreeModel::DetachedOidRole));
        QVERIFY(roles.contains(WorktreeModel::DisplayNameRole));
    }
};

QTEST_MAIN(TestWorktreeModel)
#include "test_worktreemodel.moc"
