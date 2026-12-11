#include "models/CommitGraph.h"
#include "models/CommitLogModel.h"

#include <QtTest/QtTest>

namespace {
CommitInfo makeCommit(const QString &oid, const QStringList &parents = {}) {
    CommitInfo c;
    c.oid = oid;
    c.parents = parents;
    return c;
}

QStringList visible(const QStringList &lanes) {
    QStringList out;
    for (const QString &lane : lanes)
        if (!lane.isEmpty())
            out << lane;
    return out;
}

QStringList unique(const QStringList &lanes) {
    QStringList out = lanes;
    out.removeDuplicates();
    return out;
}
} // namespace

class TestCommitGraph : public QObject {
    Q_OBJECT
private slots:
    void linearHistoryStaysOnLaneZero() {
        const QList<CommitInfo> commits = {makeCommit("c", {"b"}), makeCommit("b", {"a"}),
                                           makeCommit("a", {})};
        const QList<GraphRow> rows = CommitGraph::layout(commits);
        QCOMPARE(rows.size(), 3);
        for (const GraphRow &r : rows)
            QCOMPARE(r.nodeLane, 0);
        QVERIFY(rows[0].lanesBefore.isEmpty());
        QCOMPARE(rows[2].nodeLane, 0);
        QVERIFY(visible(rows[2].lanesAfter).isEmpty()); // slot kept, lane closed
    }

    void mergeForksAndRejoins() {
        // M merges main-line P and side S.
        const QList<CommitInfo> commits = {makeCommit("M", {"P", "S"}), makeCommit("P", {"R"}),
                                           makeCommit("S", {"R"}), makeCommit("R", {})};
        const QList<GraphRow> rows = CommitGraph::layout(commits);
        QCOMPARE(rows.size(), 4);
        QCOMPARE(rows[0].nodeLane, 0);
        QCOMPARE(rows[0].lanesAfter, QStringList({"P", "S"}));
        QCOMPARE(rows[1].nodeLane, 0);
        QCOMPARE(rows[2].nodeLane, 1);
        // S's parent R is already the tip of lane 0, so lane 1 closes at S
        // instead of being written twice and left behind as a stale lane.
        QCOMPARE(rows[2].lanesAfter, QStringList({"R", ""}));
        QCOMPARE(rows[3].nodeLane, 0);
        QCOMPARE(rows[3].lanesAfter, QStringList({"", ""}));
    }

    void convergingParentsDoNotDuplicateLanes() {
        // Two branches that share a base must not leave a lane pointing at
        // the base after it has been drawn.
        const QList<CommitInfo> commits = {makeCommit("tip2", {"side2"}),
                                           makeCommit("side2", {"side1"}),
                                           makeCommit("side1", {"base"}),
                                           makeCommit("tip1", {"main2"}),
                                           makeCommit("main2", {"main1"}),
                                           makeCommit("main1", {"base"}),
                                           makeCommit("base", {})};
        const QList<GraphRow> rows = CommitGraph::layout(commits);
        for (int i = 0; i < rows.size(); ++i) {
            const QStringList before = visible(rows[i].lanesBefore);
            const QStringList after = visible(rows[i].lanesAfter);
            QCOMPARE(before, unique(before));
            QCOMPARE(after, unique(after));
            for (const QString &parent : commits.at(i).parents)
                QVERIFY2(after.contains(parent),
                         qPrintable(QString("row %1 parent %2 missing").arg(i).arg(parent)));
        }
        // The lane that carried side1 must be gone once base is drawn; the
        // stale duplicate lane from the old algorithm would still list it.
        QVERIFY(!rows.last().lanesAfter.contains("side1"));
        QVERIFY(!rows.last().lanesAfter.contains("side2"));
    }

    void appendingOlderRowsKeepsEarlierLayout() {
        // Pagination appends older commits at the end; the layout of rows
        // already loaded must not change when more pages arrive.
        QList<CommitInfo> commits;
        commits << makeCommit("c120", {"c119"}) << makeCommit("c119", {"c118"});
        // Merge older in, plus an unmerged tip that only appears on page 2.
        commits << makeCommit("merge", {"c118", "feature2"})
                << makeCommit("feature2", {"feature1"})
                << makeCommit("feature1", {"c100"})
                << makeCommit("c100", {"c99"});
        for (int i = 99; i >= 1; --i)
            commits << makeCommit(QString("c%1").arg(i), {i > 1 ? QString("c%1").arg(i - 1) : QString()});
        commits << makeCommit("unmerged", {"c50"});

        const QList<GraphRow> all = CommitGraph::layout(commits);
        QCOMPARE(all.size(), commits.size());
        QCOMPARE(CommitGraph::layout(commits.mid(0, 50)), all.mid(0, 50));
        QCOMPARE(CommitGraph::layout(commits.mid(0, 100)), all.mid(0, 100));
        QCOMPARE(CommitGraph::layout(commits.mid(0, 130)), all.mid(0, 130));
    }

    void laneColorsCycle() {
        QCOMPARE(CommitGraph::laneColor(0), QString("#64b5f6"));
        QCOMPARE(CommitGraph::laneColor(8), QString("#64b5f6"));
        QCOMPARE(CommitGraph::laneColor(3), QString("#e57373"));
    }

    void mapLaneScalesDown() {
        QCOMPARE(CommitGraph::mapLane(2, 3, 12), 2);
        QCOMPARE(CommitGraph::mapLane(11, 12, 4), 3);
        QCOMPARE(CommitGraph::mapLane(0, 12, 4), 0);
    }

    void matchesQueryFields() {
        CommitInfo c;
        c.oid = "abcdef1234567890";
        c.message = "Fix the thing";
        c.author.name = "Jane Doe";
        c.author.email = "jane@example.com";
        c.decorations = QStringList({"HEAD -> main", "tag: v1.0"});
        QVERIFY(CommitLogModel::matchesQuery(c, "fix"));
        QVERIFY(CommitLogModel::matchesQuery(c, "jane"));
        QVERIFY(CommitLogModel::matchesQuery(c, "example.com"));
        QVERIFY(CommitLogModel::matchesQuery(c, "abcdef12"));
        QVERIFY(CommitLogModel::matchesQuery(c, "v1.0"));
        QVERIFY(CommitLogModel::matchesQuery(c, "main"));
        QVERIFY(!CommitLogModel::matchesQuery(c, "unrelated"));
        QVERIFY(CommitLogModel::matchesQuery(c, ""));
    }
};

QTEST_MAIN(TestCommitGraph)
#include "test_commitgraph.moc"
