// Regression test for the async use-after-return crashes (stash pop,
// merge, checkout): worker and completion lambdas must not capture dead
// locals. Drives the real mouse/drop paths against a fixture repository.
#include "core/AuthStore.h"
#include "core/GitRunner.h"
#include "core/RepositoryStore.h"
#include "core/SshStore.h"
#include "git/GitService.h"
#include "net/ApiClient.h"
#include "ui/FileListDelegate.h"
#include "ui/RepoManager.h"
#include "ui/SourceTreeWidget.h"
#include "ui/StagingWidget.h"

#include <QLabel>
#include <QListWidget>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QThreadPool>
#include <QTreeWidget>
#include <QtTest/QtTest>

namespace {
// Must match SourceTreeWidget.cpp roles (tree item contract).
constexpr int kRoleRef = Qt::UserRole + 1;

QTreeWidgetItem *findLeafByRef(QTreeWidget *view, const QString &ref) {
    QList<QTreeWidgetItem *> stack;
    for (int i = 0; i < view->topLevelItemCount(); ++i)
        stack << view->topLevelItem(i);
    while (!stack.isEmpty()) {
        QTreeWidgetItem *item = stack.takeFirst();
        if (item->data(0, kRoleRef).toString() == ref)
            return item;
        for (int i = 0; i < item->childCount(); ++i)
            stack << item->child(i);
    }
    return nullptr;
}

// Drives the branch-merge gesture (press on source, move to target, release)
// the way a mouse does; the tree tracks it without a platform drag loop.
void dragBranch(QTreeWidget *view, QTreeWidgetItem *from, QTreeWidgetItem *to) {
    view->expandAll();
    view->scrollToItem(from);
    const QPoint start = view->visualItemRect(from).center();
    const QPoint end = view->visualItemRect(to).center();
    const QPoint globalStart = view->viewport()->mapToGlobal(start);
    const QPoint globalEnd = view->viewport()->mapToGlobal(end);
    QMouseEvent press(QEvent::MouseButtonPress, QPointF(start), QPointF(globalStart),
                      Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(view->viewport(), &press);
    QMouseEvent move(QEvent::MouseMove, QPointF(end), QPointF(globalEnd), Qt::NoButton,
                     Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(view->viewport(), &move);
    QMouseEvent release(QEvent::MouseButtonRelease, QPointF(end), QPointF(globalEnd),
                        Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(view->viewport(), &release);
}
} // namespace

class TestTreeOps : public QObject {
    Q_OBJECT
private slots:
    void initTestCase() {
        QCoreApplication::setOrganizationName("VersionaryTest");
        QCoreApplication::setApplicationName("VersionaryTest");
        m_tmp = new QTemporaryDir();
        QVERIFY(m_tmp->isValid());
        qputenv("HOME", m_tmp->path().toLatin1());
        qputenv("XDG_CONFIG_HOME", (m_tmp->path() + "/.config").toLatin1());
        qputenv("VERSIONARY_STORAGE_DIR", (m_tmp->path() + "/.Versionary").toLatin1());

        m_repo = m_tmp->path() + "/repo";
        QDir().mkpath(m_repo);
        GitRunner git;
        auto run = [&](const QStringList &args) {
            const GitResult r = git.run(args, m_repo);
            QVERIFY2(r.ok(), qPrintable(r.stderrText));
        };
        run({"init", "-b", "main", "."});
        run({"config", "user.name", "T"});
        run({"config", "user.email", "t@t.t"});
        QFile f(m_repo + "/a.txt");
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Text));
        f.write("hi\n");
        f.close();
        run({"add", "."});
        run({"commit", "-m", "init"});
        run({"checkout", "-qb", "feature"});
        QFile g(m_repo + "/b.txt");
        QVERIFY(g.open(QIODevice::WriteOnly | QIODevice::Text));
        g.write("feat\n");
        g.close();
        run({"add", "."});
        run({"commit", "-m", "feat"});
        run({"checkout", "-q", "main"});
        QFile h(m_repo + "/a.txt");
        QVERIFY(h.open(QIODevice::Append | QIODevice::Text));
        h.write("stashme\n");
        h.close();
        run({"stash", "push", "-m", "test stash"});

        QVector<RepositoryEntry> repos = {{{"fixture", m_repo, {}, 0}}};
        RepositoryStore::save(repos);
    }

    void checkoutMergeAndStashPop() {
        AuthStore auth(m_tmp->path() + "/tokens.json");
        SshStore ssh(m_tmp->path() + "/ssh.json");
        ApiClient api;
        GitService git(&auth, &ssh, &api);
        git.setRepoPath(m_repo);
        RepoManager mgr;
        mgr.load();
        QCOMPARE(mgr.selectedPath(), m_repo);

        SourceTreeWidget tree(&git, &mgr);
        QObject::connect(&tree, &SourceTreeWidget::statusMessage,
                         [](const QString &m, bool e) { qDebug() << "STATUS:" << e << m.left(120); });
        tree.show();
        QVERIFY(QTest::qWaitForWindowExposed(&tree, 15000));
        tree.refresh(); // MainWindow drives this after setting the repo path
        QTreeWidget *view = tree.findChild<QTreeWidget *>();
        QVERIFY(view);

        auto findLeaf = [&](const QString &ref) { return findLeafByRef(view, ref); };
        auto doubleClick = [&](QTreeWidgetItem *item) {
            view->expandAll();
            view->scrollToItem(item);
            const QPointF at(view->visualItemRect(item).center());
            QMouseEvent press(QEvent::MouseButtonPress, at, Qt::LeftButton, Qt::LeftButton,
                              Qt::NoModifier);
            QApplication::sendEvent(view->viewport(), &press);
            QMouseEvent release(QEvent::MouseButtonRelease, at, Qt::LeftButton, Qt::NoButton,
                                Qt::NoModifier);
            QApplication::sendEvent(view->viewport(), &release);
            QMouseEvent dbl(QEvent::MouseButtonDblClick, at, Qt::LeftButton, Qt::LeftButton,
                            Qt::NoModifier);
            QApplication::sendEvent(view->viewport(), &dbl);
            QMouseEvent release2(QEvent::MouseButtonRelease, at, Qt::LeftButton, Qt::NoButton,
                                 Qt::NoModifier);
            QApplication::sendEvent(view->viewport(), &release2);
        };

        // Checkout by double-clicking branch leaves (repeat to shake out
        // lifetime bugs in the async completion handlers).
        for (int i = 0; i < 3; ++i) {
            QTRY_VERIFY_WITH_TIMEOUT(findLeaf("feature"), 15000);
            QSignalSpy changed(&tree, &SourceTreeWidget::branchesChanged);
            doubleClick(findLeaf("feature"));
            QVERIFY(changed.wait(15000));
            QCOMPARE(git.currentBranch(), QString("feature"));
            QSignalSpy back(&tree, &SourceTreeWidget::branchesChanged);
            doubleClick(findLeaf("main"));
            QVERIFY(back.wait(15000));
            QCOMPARE(git.currentBranch(), QString("main"));
        }

        // Merge feature into main via the branch drag gesture (press, move,
        // release), mirroring a real mouse drag.
        QTRY_VERIFY_WITH_TIMEOUT(findLeaf("main"), 15000);
        QTRY_VERIFY_WITH_TIMEOUT(findLeaf("feature"), 15000);
        QSignalSpy merged(&tree, &SourceTreeWidget::branchesChanged);
        dragBranch(view, findLeaf("feature"), findLeaf("main"));
        QVERIFY(merged.wait(15000));
        QCOMPARE(git.commitLog(0, 10, {}, {}, false).size(), 2);

        // Pop the stash by double-clicking it.
        QTreeWidgetItem *anyStash = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT(
            ([&] {
                for (int i = 0; i < view->topLevelItemCount(); ++i) {
                    QTreeWidgetItem *top = view->topLevelItem(i);
                    if (top->text(0) == "Stashes" && top->childCount() > 0) {
                        anyStash = top->child(0);
                        return true;
                    }
                }
                return false;
            })(),
            15000);
        QSignalSpy popped(&tree, &SourceTreeWidget::stashChanged);
        doubleClick(anyStash);
        QVERIFY(popped.wait(15000));
        QVERIFY(git.listChanges().contains("a.txt"));
        // Drain pool workers before the stack widgets die: completions
        // re-arm new workers (refresh cascades), and a straggler would
        // dereference the freed widget/GitService (flaky teardown abort).
        // Mirrors MainWindow::~MainWindow.
        for (int i = 0; i < 20; ++i) {
            QThreadPool::globalInstance()->waitForDone(10000);
            QTest::qWait(50);
            if (QThreadPool::globalInstance()->activeThreadCount() == 0)
                break;
        }
    }

    // A merge that stops on conflicts must still refresh the Changes tab:
    // the panels used to stay on the pre-merge snapshot, so the conflict
    // banner and conflicted file rows never appeared.
    void conflictedMergeSurfacesInStaging() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString repo = tmp.path() + "/repo";
        QDir().mkpath(repo);
        GitRunner runner;
        auto run = [&](const QStringList &args) {
            const GitResult r = runner.run(args, repo);
            QVERIFY2(r.ok(), qPrintable(args.join(' ') + ": " + r.stderrText));
        };
        run({"init", "-b", "main", "."});
        run({"config", "user.name", "T"});
        run({"config", "user.email", "t@t.t"});
        auto write = [&](const QString &text) {
            QFile f(repo + "/a.txt");
            QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Text));
            f.write(text.toUtf8());
        };
        write("base\n");
        run({"add", "."});
        run({"commit", "-m", "base"});
        run({"checkout", "-qb", "feature"});
        write("feature\n");
        run({"add", "."});
        run({"commit", "-m", "feature"});
        run({"checkout", "-q", "main"});
        write("main\n");
        run({"add", "."});
        run({"commit", "-m", "main"});

        AuthStore auth(tmp.path() + "/tokens.json");
        SshStore ssh(tmp.path() + "/ssh.json");
        ApiClient api;
        GitService git(&auth, &ssh, &api);
        git.setRepoPath(repo);
        RepoManager mgr;
        mgr.load();
        mgr.addRepository(repo);
        QCOMPARE(mgr.selectedPath(), repo);

        SourceTreeWidget tree(&git, &mgr);
        StagingWidget staging(&git, &mgr);
        // MainWindow wires worktreeChanged to a full refresh; mirror the
        // part this test asserts (staging must re-read the conflict state).
        QObject::connect(&tree, &SourceTreeWidget::worktreeChanged, &staging,
                         &StagingWidget::refresh);
        tree.show();
        staging.show();
        QVERIFY(QTest::qWaitForWindowExposed(&tree, 15000));
        tree.refresh();
        staging.refresh();

        QTreeWidget *view = tree.findChild<QTreeWidget *>();
        QVERIFY(view);
        QTRY_VERIFY_WITH_TIMEOUT(findLeafByRef(view, "feature"), 15000);
        view->expandAll();
        QTreeWidgetItem *sourceItem = findLeafByRef(view, "feature");
        QVERIFY(sourceItem);
        QTreeWidgetItem *targetItem = findLeafByRef(view, "main");
        QVERIFY(targetItem);

        QSignalSpy refreshed(&tree, &SourceTreeWidget::worktreeChanged);
        dragBranch(view, sourceItem, targetItem);

        QVERIFY2(refreshed.wait(15000), "failed merge never asked for a refresh");
        QVERIFY(git.operationState().merging);

        auto *banner = staging.findChild<QWidget *>("ConflictBanner");
        QVERIFY2(banner, "conflict banner missing");
        QTRY_VERIFY_WITH_TIMEOUT(banner->isVisible(), 15000);
        auto *label = staging.findChild<QLabel *>("ConflictLabel");
        QVERIFY(label);
        QVERIFY2(label->text().contains("conflict", Qt::CaseInsensitive),
                 qPrintable(label->text()));

        bool marked = false;
        for (QListWidget *list : staging.findChildren<QListWidget *>()) {
            for (int i = 0; i < list->count(); ++i) {
                QListWidgetItem *item = list->item(i);
                if (item->data(Qt::UserRole).toString() == "a.txt")
                    marked = item->data(FileListDelegate::ConflictRole).toBool();
            }
        }
        QVERIFY2(marked, "conflicted file row was not flagged");

        for (int i = 0; i < 20; ++i) {
            QThreadPool::globalInstance()->waitForDone(10000);
            QTest::qWait(50);
            if (QThreadPool::globalInstance()->activeThreadCount() == 0)
                break;
        }
    }

    // The checked-out branch keeps its check mark when fully in sync
    // (empty badge map used to skip marking entirely).
    void currentBranchMarkedWhenInSync() {
        QTemporaryDir syncTmp;
        QVERIFY(syncTmp.isValid());
        GitRunner git;
        auto run = [&](const QString &cwd, const QStringList &args) {
            const GitResult r = git.run(args, cwd);
            QVERIFY2(r.ok(), qPrintable(cwd + ": " + r.stderrText));
        };
        run(syncTmp.path(), {"init", "--bare", "-b", "main", "remote.git"});
        const QString work = syncTmp.path() + "/work";
        QDir().mkpath(work);
        run(work, {"init", "-b", "main", "."});
        run(work, {"config", "user.name", "T"});
        run(work, {"config", "user.email", "t@t.t"});
        run(work, {"remote", "add", "origin", syncTmp.path() + "/remote.git"});
        QFile f(work + "/a.txt");
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Text));
        f.write("hi\n");
        f.close();
        run(work, {"add", "."});
        run(work, {"commit", "-m", "init"});
        run(work, {"push", "-u", "origin", "main"});
        QCOMPARE(git.run({"status", "--porcelain", "-b"}, work).stdoutText.split('\n').first(),
                 QString("## main...origin/main"));

        AuthStore auth(syncTmp.path() + "/tokens.json");
        SshStore ssh(syncTmp.path() + "/ssh.json");
        ApiClient api;
        GitService svc(&auth, &ssh, &api);
        svc.setRepoPath(work);
        // Fully in sync: the badge worker finds nothing to report.
        QCOMPARE(svc.aheadBehind("main"), QString("0\t0"));

        RepoManager mgr;
        mgr.load();
        mgr.addRepository(work);
        QCOMPARE(mgr.selectedPath(), work);
        SourceTreeWidget tree(&svc, &mgr);
        tree.show();
        QVERIFY(QTest::qWaitForWindowExposed(&tree, 15000));
        tree.refresh();
        QTreeWidget *view = tree.findChild<QTreeWidget *>();
        QVERIFY(view);
        QTreeWidgetItem *leaf = nullptr;
        for (int i = 0; i < 300; ++i) {
            QTest::qWait(50);
            leaf = findLeafByRef(view, "main");
            if (leaf && leaf->text(0).startsWith(QString("✓")))
                break;
        }
        QVERIFY2(leaf, "main branch leaf missing");
        QVERIFY2(leaf->text(0).startsWith(QString("✓")),
                 qPrintable("unmarked current branch: " + leaf->text(0)));
        for (int i = 0; i < 20; ++i) {
            QThreadPool::globalInstance()->waitForDone(10000);
            QTest::qWait(50);
            if (QThreadPool::globalInstance()->activeThreadCount() == 0)
                break;
        }
    }

    void cleanupTestCase() { delete m_tmp; }

private:
    QTemporaryDir *m_tmp = nullptr;
    QString m_repo;
};

QTEST_MAIN(TestTreeOps)
#include "test_treeops.moc"
