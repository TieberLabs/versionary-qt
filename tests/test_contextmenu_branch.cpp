// End-to-end regression for the reported bug: right-click "New Branch…" on a
// non-checked-out branch in the source tree must create the new branch from
// that selection (not from HEAD). Drives the real context menu, MainWindow
// slot, dialog and git service.
#include "core/GitRunner.h"
#include "ui/BranchDialog.h"
#include "ui/MainWindow.h"
#include "ui/SourceTreeWidget.h"

#include <QApplication>
#include <QDialogButtonBox>
#include <QLabel>
#include <QPushButton>
#include <QDir>
#include <QFile>
#include <QLineEdit>
#include <QMenu>
#include <QTemporaryDir>
#include <QTimer>
#include <functional>
#include <QTreeWidget>
#include <QtTest/QtTest>

namespace {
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

QString dialogBaseLabel(BranchDialog *dlg) {
    for (QLabel *l : dlg->findChildren<QLabel *>()) {
        if (l->text().startsWith(QStringLiteral("⑂ ")))
            return l->text();
    }
    return QString();
}
} // namespace

class TestContextMenuBranch : public QObject {
    Q_OBJECT

    QTemporaryDir *m_tmp = nullptr;
    QString m_repo;
    GitRunner m_git;

private slots:
    void initTestCase() {
        m_tmp = new QTemporaryDir();
        QVERIFY(m_tmp->isValid());
        qputenv("XDG_CONFIG_HOME", (m_tmp->path() + "/config").toUtf8());
        qputenv("VERSIONARY_STORAGE_DIR", (m_tmp->path() + "/storage").toUtf8());
        QDir().mkpath(m_tmp->path() + "/storage");

        m_repo = m_tmp->path() + "/repo";
        QDir().mkpath(m_repo);
        GitRunner git;
        auto run = [&](const QStringList &args) {
            const GitResult r = git.run(args, m_repo);
            QVERIFY2(r.ok(), qPrintable(r.stderrText));
        };
        auto write = [&](const QString &name, const QString &content) {
            QFile f(m_repo + "/" + name);
            QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Text));
            f.write(content.toUtf8());
            f.close();
        };
        run({"init", "-b", "main", "."});
        run({"config", "user.name", "T"});
        run({"config", "user.email", "t@t.t"});
        write("a.txt", "hi\n");
        run({"add", "."});
        run({"commit", "-m", "init"});
        // feature is one commit ahead and NOT checked out: the bug scenario.
        run({"checkout", "-qb", "feature"});
        write("b.txt", "feat\n");
        run({"add", "."});
        run({"commit", "-m", "feat"});
        run({"checkout", "-q", "main"});

        QFile repos(m_tmp->path() + "/storage/repositories.json");
        QVERIFY(repos.open(QIODevice::WriteOnly | QIODevice::Text));
        repos.write(QString("[{\"name\":\"repo\",\"path\":\"%1\",\"branch\":\"\",\"group\":0}]")
                        .arg(m_repo)
                        .toUtf8());
        repos.close();
    }

    // The exact reported flow: right-click "New Branch…" on the non-checked-out
    // "feature" leaf; the resulting branch must point at feature's tip while
    // HEAD stays on main.
    void contextMenuNewBranchForksFromSelectedBranch() {
        MainWindow w;
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w, 15000));
        QTRY_VERIFY_WITH_TIMEOUT(!w.isBusy(), 15000);

        auto *tree = w.findChild<SourceTreeWidget *>();
        QVERIFY(tree);
        tree->refresh();
        QTreeWidget *view = tree->findChild<QTreeWidget *>();
        QVERIFY(view);

        QTreeWidgetItem *leaf = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT(leaf = findLeafByRef(view, "feature"), 15000);
        QVERIFY(leaf);
        view->expandAll();

        const GitResult feat = m_git.run({"rev-parse", "feature"}, m_repo);
        QVERIFY2(feat.ok(), qPrintable(feat.stderrText));
        const QString featureTip = feat.stdoutText.trimmed();

        QString seenBase;
        bool menuTriggered = false;
        bool dialogAccepted = false;
        QString failure;

        // Trigger the real context menu and pick "New Branch…" from inside
        // its nested event loop. The dialog it opens is modal, so the fill
        // timer must already be armed before the menu event below blocks.
        std::function<void()> trigger;
        int attempts = 0;
        trigger = [&] {
            QMenu *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
            if (!menu) {
                for (QWidget *w2 : QApplication::topLevelWidgets()) {
                    auto *m = qobject_cast<QMenu *>(w2);
                    if (m && m->isVisible()) {
                        menu = m;
                        break;
                    }
                }
            }
            if (!menu) {
                if (++attempts < 40) {
                    QTimer::singleShot(50, this, trigger);
                    return;
                }
                failure = "context menu did not open";
                return;
            }
            for (QAction *a : menu->actions()) {
                if (a->text().contains("New Branch")) {
                    menuTriggered = true;
                    a->trigger(); // opens the modal dialog; blocks until closed
                    menu->close();
                    return;
                }
            }
            failure = "context menu has no New Branch action";
        };

        const QRect leafRect = view->visualItemRect(leaf);
        QTimer::singleShot(200, this, trigger);
        QTimer::singleShot(300, this, [&] {
            int tries = 0;
            std::function<void()> poll;
            poll = [&]() {
                auto *dlg = qobject_cast<BranchDialog *>(QApplication::activeModalWidget());
                if (!dlg) {
                    if (++tries < 200)
                        QTimer::singleShot(50, this, poll);
                    else
                        failure = "branch dialog did not open";
                    return;
                }
                seenBase = dialogBaseLabel(dlg);
                auto *name = dlg->findChild<QLineEdit *>();
                if (!name) {
                    failure = "branch name field not found";
                    return;
                }
                name->setText("from-contextmenu");
                if (auto *buttons = dlg->findChild<QDialogButtonBox *>()) {
                    if (auto *ok = buttons->button(QDialogButtonBox::Ok))
                        ok->click();
                    dialogAccepted = true;
                    return;
                }
                failure = "dialog has no OK button";
            };
            poll();
        });

        QContextMenuEvent ctx(QContextMenuEvent::Mouse, leafRect.center(), leafRect.center());
        QApplication::sendEvent(view->viewport(), &ctx);
        QTRY_VERIFY_WITH_TIMEOUT(menuTriggered, 10000);
        QVERIFY2(failure.isEmpty(), qPrintable(failure));

        QTRY_VERIFY_WITH_TIMEOUT(dialogAccepted, 15000);
        QTRY_VERIFY_WITH_TIMEOUT(!w.isBusy(), 15000);
        QCOMPARE(seenBase, QStringLiteral("⑂ feature"));

        const GitResult newBranch = m_git.run({"rev-parse", "from-contextmenu"}, m_repo);
        QVERIFY2(newBranch.ok(), qPrintable(newBranch.stderrText));
        QCOMPARE(newBranch.stdoutText.trimmed(), featureTip);
        QCOMPARE(m_git.run({"symbolic-ref", "--short", "HEAD"}, m_repo).stdoutText.trimmed(),
                 QString("main"));
    }

};

QTEST_MAIN(TestContextMenuBranch)
#include "test_contextmenu_branch.moc"