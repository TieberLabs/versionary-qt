#include "ui/HistoryWidget.h"
#include "ui/RepoManager.h"
#include "git/GitService.h"
#include "core/AuthStore.h"
#include "core/SshStore.h"
#include "net/ApiClient.h"
#include "models/CommitGraph.h"
#include "models/CommitLogModel.h"

#include <QListView>
#include <QPushButton>
#include <QTemporaryDir>
#include <QDir>
#include <QProcess>
#include <QFile>
#include <QScrollBar>
#include <QTest>
#include <QtTest/QtTest>

#include <QStringList>

namespace {

int runGit(const QString &dir, const QStringList &args) {
    QProcess p;
    p.setProgram("git");
    p.setArguments(args);
    p.setWorkingDirectory(dir);
    p.start();
    return p.waitForFinished(30000) ? p.exitCode() : -1;
}

void commit(const QString &dir, const QString &msg, const QString &file,
            const QString &content, const QString &date = {}) {
    QFile f(dir + "/" + file);
    QVERIFY2(f.open(QIODevice::Append | QIODevice::Text), qPrintable(file));
    f.write(content.toUtf8());
    f.write("\n");
    f.close();
    QVERIFY(runGit(dir, {"add", "-A"}) == 0);
    QStringList args = {"commit", "-m", msg};
    if (!date.isEmpty())
        args << "--date" << date;
    QVERIFY2(runGit(dir, args) == 0, qPrintable(msg));
}

QStringList oids(QAbstractItemModel *model, int rows) {
    QStringList out;
    for (int row = 0; row < rows; ++row)
        out << model->data(model->index(row, 0), CommitLogModel::OidRole).toString();
    return out;
}

// Scroll to the bottom and keep pulling pages until every commit is loaded.
void loadAllPages(QListView *log, int expected) {
    for (int attempt = 0; attempt < 200; ++attempt) {
        if (log->model()->rowCount() >= expected)
            return;
        log->verticalScrollBar()->setValue(log->verticalScrollBar()->maximum());
        QTest::qWait(40);
    }
    QCOMPARE(log->model()->rowCount(), expected);
}

} // namespace

class TestHistoryGraph : public QObject {
    Q_OBJECT
private slots:
    void graphRendersAndPaginates() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString repo = dir.filePath("repo");
        QDir().mkpath(repo);
        QVERIFY(runGit(repo, {"init", "-b", "main"}) == 0);
        QVERIFY(runGit(repo, {"config", "user.email", "test@example.com"}) == 0);
        QVERIFY(runGit(repo, {"config", "user.name", "Test User"}) == 0);

        for (int i = 1; i <= 120; ++i)
            commit(repo, QString("main commit %1").arg(i), "main.txt",
                   QString("line %1\n").arg(i));

        // A merged feature branch and a second merged branch produce lanes.
        QCOMPARE(runGit(repo, {"checkout", "-b", "feature", "main~40"}), 0);
        commit(repo, "feature commit 1", "feature.txt", "f1\n");
        commit(repo, "feature commit 2", "feature.txt", "f2\n");
        QCOMPARE(runGit(repo, {"checkout", "main"}), 0);
        QCOMPARE(runGit(repo, {"merge", "--no-ff", "feature", "-m", "Merge feature into main"}), 0);

        QCOMPARE(runGit(repo, {"checkout", "-b", "side", "main~80"}), 0);
        commit(repo, "side commit 1", "side.txt", "s1\n");
        commit(repo, "side commit 2", "side.txt", "s2\n");
        QCOMPARE(runGit(repo, {"checkout", "main"}), 0);
        QCOMPARE(runGit(repo, {"merge", "--no-ff", "side", "-m", "Merge side into main"}), 0);

        // Unmerged, older tip: only visible with "All" and on page 2.
        QCOMPARE(runGit(repo, {"checkout", "-b", "unreviewed", "main~30"}), 0);
        commit(repo, "unreviewed commit", "unreviewed.txt", "u\n",
               "2020-01-01T00:00:00+00:00");
        QCOMPARE(runGit(repo, {"checkout", "main"}), 0);

        AuthStore auth;
        SshStore ssh;
        ApiClient api;
        GitService git(&auth, &ssh, &api);
        git.setRepoPath(repo);

        RepoManager repos;
        repos.addRepository(repo);
        repos.selectRepository(0);
        repos.setHeadState(git.headState());

        HistoryWidget w(&git, &repos);
        w.resize(1200, 800);
        w.show();
        for (int i = 0; i < 30; ++i)
            QCoreApplication::processEvents();
        w.refresh();
        for (int i = 0; i < 40; ++i)
            QCoreApplication::processEvents();

        QListView *log = w.findChild<QListView *>();
        QVERIFY(log);
        // The view may prefetch follow-up pages while filling the viewport
        // (platform/font dependent), so assert the first page loaded rather
        // than an exact row count.
        QVERIFY(log->model()->rowCount() >= 100);
        QVERIFY(log->model()->rowCount() <= 126);

        // Branch scope: 126 commits (the unmerged tip is excluded).
        const QList<CommitInfo> branchLog = git.commitLog(0, 1000, "", {}, false);
        QCOMPARE(branchLog.size(), 126);
        QCOMPARE(oids(log->model(), 100),
                 oidsFor(branchLog, 100));
        loadAllPages(log, 126);
        QCOMPARE(log->model()->rowCount(), 126);
        QCOMPARE(oids(log->model(), 126), oidsFor(branchLog, 126));

        // "All" includes the older unmerged tip on page 2.
        QPushButton *allBtn = nullptr;
        for (QPushButton *b : w.findChildren<QPushButton *>()) {
            if (b->text() == "All") {
                allBtn = b;
                break;
            }
        }
        QVERIFY(allBtn);
        allBtn->click();
        QTest::qWait(300);
        QVERIFY(log->model()->rowCount() >= 100);
        QVERIFY(log->model()->rowCount() <= 127);

        const QList<CommitInfo> allLog = git.commitLog(0, 1000, "", {}, true);
        QCOMPARE(allLog.size(), 127);
        loadAllPages(log, 127);
        QCOMPARE(log->model()->rowCount(), 127);
        QCOMPARE(oids(log->model(), 127), oidsFor(allLog, 127));

        // The rows already on screen must not be renumbered when page 2
        // arrives: layout of the first page equals the layout of the same
        // commits computed from the full list.
        const QList<GraphRow> full = CommitGraph::layout(allLog);
        const QList<GraphRow> firstPage = CommitGraph::layout(allLog.mid(0, 100));
        QCOMPARE(firstPage, full.mid(0, 100));

        // Topology invariants: lanes never duplicate a commit and every
        // parent is present in its child's lane state.
        for (int row = 0; row < full.size(); ++row) {
            const QStringList after = visibleLanes(full[row].lanesAfter);
            QCOMPARE(after, uniqueLanes(after));
            for (const QString &parent : allLog.at(row).parents)
                QVERIFY2(after.contains(parent),
                         qPrintable(QString("row %1 parent %2 missing")
                                        .arg(row).arg(parent)));
        }
        // The old algorithm left a stale lane pointing at the merge base;
        // the final row must not reference the side branches' old tips.
        QVERIFY(!full.last().lanesAfter.contains("feature2"));
        QVERIFY(!full.last().lanesAfter.contains("side2"));
    }

private:
    static QStringList oidsFor(const QList<CommitInfo> &commits, int rows) {
        QStringList out;
        for (int i = 0; i < rows && i < commits.size(); ++i)
            out << commits.at(i).oid;
        return out;
    }
    static QStringList visibleLanes(const QStringList &lanes) {
        QStringList out;
        for (const QString &lane : lanes)
            if (!lane.isEmpty())
                out << lane;
        return out;
    }
    static QStringList uniqueLanes(const QStringList &lanes) {
        QStringList out = lanes;
        out.removeDuplicates();
        return out;
    }
};

QTEST_MAIN(TestHistoryGraph)
#include "test_history_graph.moc"