// Regression test for the async use-after-return crashes (stash pop,
// merge, checkout): worker and completion lambdas must not capture dead
// locals. Drives the real mouse/drop paths against a fixture repository.
#include "core/AuthStore.h"
#include "core/GitRunner.h"
#include "core/RepositoryStore.h"
#include "core/SshStore.h"
#include "git/GitService.h"
#include "net/ApiClient.h"
#include "ui/RepoManager.h"
#include "ui/SourceTreeWidget.h"

#include <QDropEvent>
#include <QMenu>
#include <QMimeData>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QThreadPool>
#include <QTimer>
#include <QTreeWidget>
#include <QtTest/QtTest>

#include <functional>

namespace {
// Must match SourceTreeWidget.cpp roles/mime (tree item contract).
constexpr int kRoleRef = Qt::UserRole + 1;
const char *kBranchMime = "application/x-versionary-branch";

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

        // Merge feature into main via branch drag-and-drop (enter then
        // drop, mirroring a real drag sequence).
        QTRY_VERIFY_WITH_TIMEOUT(findLeaf("main"), 15000);
        QSignalSpy merged(&tree, &SourceTreeWidget::branchesChanged);
        auto *mime = new QMimeData();
        mime->setData(kBranchMime, "feature");
        const QPoint target = view->visualItemRect(findLeaf("main")).center();
        QDragEnterEvent enterEv(target, Qt::CopyAction, mime, Qt::LeftButton, {});
        QApplication::sendEvent(view->viewport(), &enterEv);
        QDropEvent drop(QPointF(target), Qt::CopyAction, mime, Qt::LeftButton, {});
        QApplication::sendEvent(view->viewport(), &drop);
        delete mime;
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

    // Regression: right-click "New Branch…" on a branch leaf must emit that
    // branch's ref so the dialog/service can create from the selection.
    // Selecting the checked-out branch keeps the old behavior (ref == current
    // branch); the toolbar path (empty ref) stays HEAD-based by default.
    void newBranchContextMenuEmitsSelectedRef() {
        AuthStore auth(m_tmp->path() + "/tokens-treeops.json");
        SshStore ssh(m_tmp->path() + "/ssh-treeops.json");
        ApiClient api;
        GitService git(&auth, &ssh, &api);
        git.setRepoPath(m_repo);
        // Fixture state from initTestCase: HEAD on main, feature not checked out.
        QCOMPARE(git.currentBranch(), QString("main"));

        RepoManager mgr;
        mgr.load();
        // A previous test in this binary may have left another repo
        // selected; make sure the fixture repo is the active one.
        const auto repos = mgr.repositories();
        int fixtureIndex = -1;
        for (int i = 0; i < repos.size(); ++i) {
            if (repos[i].path == m_repo) {
                fixtureIndex = i;
                break;
            }
        }
        QVERIFY2(fixtureIndex >= 0, "fixture repo missing from repository store");
        mgr.selectRepository(fixtureIndex);
        QCOMPARE(mgr.selectedPath(), m_repo);

        SourceTreeWidget tree(&git, &mgr);
        tree.show();
        QVERIFY(QTest::qWaitForWindowExposed(&tree, 15000));
        tree.refresh();
        QTreeWidget *view = tree.findChild<QTreeWidget *>();
        QVERIFY(view);

        QSignalSpy spy(&tree, &SourceTreeWidget::addBranchRequested);
        QVERIFY(spy.isValid());

        QString problem;
        int attempts = 0;
        // Fires inside the menu's nested event loop (QMenu::exec) and
        // picks "New Branch…".
        std::function<void()> triggerNewBranch;
        triggerNewBranch = [&]() {
            QMenu *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
            if (!menu) {
                for (QWidget *w : QApplication::topLevelWidgets()) {
                    auto *m = qobject_cast<QMenu *>(w);
                    if (m && m->isVisible()) {
                        menu = m;
                        break;
                    }
                }
            }
            if (!menu) {
                if (++attempts < 10) {
                    QTimer::singleShot(50, this, triggerNewBranch);
                    return;
                }
                problem = "context menu did not open";
                return;
            }
            for (QAction *a : menu->actions()) {
                if (a->text().contains("New Branch")) {
                    a->trigger();
                    // Close the menu explicitly: QMenu::exec must return
                    // before the next right-click in this test.
                    menu->close();
                    return;
                }
            }
            problem = "context menu has no New Branch action";
        };

        // Drives the real right-click path: a context-menu event on the item's
        // viewport position runs QTreeWidget -> customContextMenuRequested ->
        // onContextMenu, and the menu's nested loop lets the timer above
        // trigger "New Branch…". The signal is already recorded when this
        // returns.
        auto openBranchMenu = [&](const QString &ref) -> bool {
            view->expandAll();
            QTreeWidgetItem *item = findLeafByRef(view, ref);
            if (!item)
                return false;
            view->scrollToItem(item);
            const QPoint at = view->visualItemRect(item).center();
            problem.clear();
            attempts = 0;
            QTimer::singleShot(100, this, triggerNewBranch);
            // The event must carry the item position in both coordinates:
            // Qt maps the global position into the viewport, and mixing
            // the two offsets the hit test (when the window is offset).
            QContextMenuEvent ctx(QContextMenuEvent::Mouse, at, at);
            QApplication::sendEvent(view->viewport(), &ctx);
            return true;
        };

        auto expectRef = [&](const QString &ref, const QString &expected) {
            QTRY_VERIFY_WITH_TIMEOUT(findLeafByRef(view, ref) != nullptr, 15000);
            QVERIFY(openBranchMenu(ref));
            if (spy.count() == 0)
                QFAIL(problem.isEmpty() ? "no New Branch action triggered"
                                       : qPrintable(problem));
            QCOMPARE(spy.takeFirst().at(0).toString(), expected);
        };

        expectRef("feature", QString("feature")); // non-checked-out selection
        expectRef("main", QString("main"));       // checked-out selection

        // Drain pool workers before the widget dies (see above).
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
