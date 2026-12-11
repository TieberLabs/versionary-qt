// Conflict-recovery coverage for interactive rebase (task t_e147f2c7).
//
// Acceptance: a conflict during interactive rebase surfaces in the existing
// ConflictDialog, resolution chains onto `rebase --continue` (pending rewords
// survive the stop), abort restores the pre-rebase state, and no new conflict
// UI is involved.
//
// Fixture repo (all on main, oldest first):
//   base  fileA "one\n"
//   c1    fileA "uno\n"
//   c2    fileA "dos\n" + fileB "new\n"
//   c3    fileA "tres\n"
// Rebasing [pick c2, ...] onto base conflicts: c2's patch expects "uno".

#include "core/AuthStore.h"
#include "core/GitRunner.h"
#include "core/SshStore.h"
#include "git/GitService.h"
#include "git/RebaseSequence.h"
#include "net/ApiClient.h"

#include "ui/ConflictDialog.h"
#include "ui/HistoryWidget.h"
#include "ui/InteractiveRebaseDialog.h"
#include "ui/RepoManager.h"

#include <QApplication>
#include <QComboBox>
#include <QDir>
#include <QFile>
#include <QHash>
#include <QItemSelectionModel>
#include <QListWidget>
#include <QListView>
#include <QMessageBox>
#include <QPushButton>
#include <QTemporaryDir>
#include <QTimer>
#include <QtTest/QtTest>

namespace {

void runGit(const QString &repo, const QStringList &args) {
    const GitResult result = GitRunner().run(args, repo);
    QVERIFY2(result.ok(), qPrintable(result.stderrText));
}

QString readFile(const QString &repo, const QString &name) {
    QFile file(repo + "/" + name);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return QString::fromUtf8(file.readAll());
}

QList<CommitInfo> oldestFirstLog(GitService *git) {
    const QList<CommitInfo> log = git->commitLog(0, 100, "main", {}, false);
    QList<CommitInfo> oldestFirst;
    oldestFirst.reserve(log.size());
    for (int i = log.size() - 1; i >= 0; --i)
        oldestFirst.append(log.at(i));
    return oldestFirst;
}

QVector<QComboBox *> combosFor(QListWidget *list, int count) {
    QVector<QComboBox *> combos;
    combos.reserve(count);
    for (int row = 0; row < count; ++row) {
        QWidget *widget = list->itemWidget(list->item(row));
        combos.append(qobject_cast<QComboBox *>(widget->findChild<QComboBox *>()));
    }
    return combos;
}

QPushButton *buttonWithText(QWidget *parent, const QString &text) {
    for (auto *button : parent->findChildren<QPushButton *>()) {
        if (button->text() == text)
            return button;
    }
    return nullptr;
}

} // namespace

class TestConflictRecovery : public QObject {
    Q_OBJECT

    QTemporaryDir m_tmp;
    AuthStore *m_auth = nullptr;
    SshStore *m_ssh = nullptr;
    ApiClient *m_api = nullptr;

    // Builds the fixture chain above and points git at it. The four commits
    // (oldest first) are returned via commitsOut.
    void initConflictChain(const QString &name, GitService *git,
                           QList<CommitInfo> *commitsOut) {
        const QString repo = m_tmp.filePath(name);
        QVERIFY(QDir().mkpath(repo));
        runGit(repo, {"init", "-q", "-b", "main", "."});
        runGit(repo, {"config", "user.name", "Test"});
        runGit(repo, {"config", "user.email", "test@example.com"});

        auto writeCommit = [&](const QString &subject,
                               const QString &fileA, bool addFileB) {
            {
                QFile file(repo + "/fileA.txt");
                QVERIFY(file.open(QIODevice::WriteOnly));
                file.write(fileA.toUtf8());
            }
            if (addFileB) {
                QFile file(repo + "/fileB.txt");
                QVERIFY(file.open(QIODevice::WriteOnly));
                file.write("new\n");
            }
            runGit(repo, {"add", "."});
            runGit(repo, {"commit", "-q", "-m", subject});
        };
        writeCommit("base", "one\n", false);
        writeCommit("c1", "uno\n", false);
        writeCommit("c2", "dos\n", true);
        writeCommit("c3", "tres\n", false);

        git->setRepoPath(repo);
        const QList<CommitInfo> commits = oldestFirstLog(git);
        QCOMPARE(commits.size(), 4);
        if (commitsOut)
            *commitsOut = commits;
    }

private slots:
    void initTestCase() {
        QVERIFY(m_tmp.isValid());
        m_auth = new AuthStore(m_tmp.filePath("tokens.json"));
        m_ssh = new SshStore(m_tmp.filePath("ssh.json"));
        m_api = new ApiClient(this);
    }

    // A conflicted interactive rebase with a pending reword: resolve in the
    // ConflictDialog's underlying plumbing (checkout theirs + add), then
    // rebase --continue must finish AND keep the reword prepared before the
    // stop (editor assets outlive rebaseInteractive()).
    void conflictResumeKeepsPendingReword() {
        GitService git(m_auth, m_ssh, m_api, this);
        QList<CommitInfo> commits;
        initConflictChain("resume", &git, &commits);

        // Todo: pick c2 (conflicts on base), reword c3. Base = c0.
        Rebase::TodoList todo = Rebase::generateTodoList({commits.at(2), commits.at(3)});
        todo[1].action = Rebase::Action::Reword;
        todo[1].rewordMessage = "rewritten after conflict\n\nbody survived continue";

        bool threw = false;
        try {
            git.rebaseInteractive(commits.at(0).oid, todo);
        } catch (const std::exception &) {
            threw = true;
        }
        QVERIFY(threw);

        const OperationState stopped = git.operationState();
        QVERIFY(stopped.rebasing);
        QVERIFY(stopped.active());
        QCOMPARE(git.conflictedFiles(), QStringList{"fileA.txt"});

        // ConflictDialog resolution = checkout theirs + stage.
        git.checkoutTheirs("fileA.txt");
        QVERIFY(git.conflictedFiles().isEmpty());

        git.rebaseContinue(); // must not throw
        QVERIFY(!git.operationState().active());

        const QList<CommitInfo> after = oldestFirstLog(&git);
        QCOMPARE(after.size(), 3); // base, c2, reworded c3 (c1 left out)
        QCOMPARE(after.at(1).message, QString("c2"));
        QCOMPARE(after.at(2).message, QString("rewritten after conflict"));
        QVERIFY(git.commitFullMessage(after.at(2).oid).contains("body survived continue"));
        QCOMPARE(readFile(m_tmp.filePath("resume"), "fileA.txt"), QString("tres\n"));
    }

    // A conflict stop ON the reword entry itself: --continue must replay the
    // prepared reword message for the resolved commit (plan line 0 = the
    // stopped entry), not keep the original message and not shift the plan.
    // Fixture: pick c2 resolved with ours leaves fileA="one", so c3's patch
    // (expects "dos") conflict-stops while applying as `reword c3`.
    void conflictStopOnRewordReplaysPreparedMessage() {
        GitService git(m_auth, m_ssh, m_api, this);
        QList<CommitInfo> commits;
        initConflictChain("rewordstop", &git, &commits);

        // Todo: pick c2, reword c3 (prepared message). Base = c0.
        Rebase::TodoList todo = Rebase::generateTodoList({commits.at(2), commits.at(3)});
        todo[1].action = Rebase::Action::Reword;
        todo[1].rewordMessage = "reworded despite stop\n";

        bool threw = false;
        try {
            git.rebaseInteractive(commits.at(0).oid, todo);
        } catch (const std::exception &) {
            threw = true;
        }
        QVERIFY(threw); // stop 1: pick c2 conflicts on base

        // Keep ours ("one") so c3's patch conflicts when the reword applies.
        git.checkoutOurs("fileA.txt");
        QVERIFY(git.conflictedFiles().isEmpty());

        threw = false;
        try {
            git.rebaseContinue();
        } catch (const std::exception &) {
            threw = true;
        }
        QVERIFY(threw); // stop 2: the reword entry conflict-stops on apply

        QCOMPARE(git.conflictedFiles(), QStringList{"fileA.txt"});
        git.checkoutTheirs("fileA.txt");
        QVERIFY(git.conflictedFiles().isEmpty());

        git.rebaseContinue(); // must not throw
        QVERIFY(!git.operationState().active());

        const QList<CommitInfo> after = oldestFirstLog(&git);
        QCOMPARE(after.size(), 3); // base, c2, c3 (reworded)
        QCOMPARE(after.at(1).message, QString("c2"));
        QCOMPARE(after.at(2).message, QString("reworded despite stop"));
        QCOMPARE(readFile(m_tmp.filePath("rewordstop"), "fileA.txt"), QString("tres\n"));
    }

    // `--skip` after a conflict stop with a pending reword: the stopped entry
    // is dropped and the plan starts at the remaining todo — the reword that
    // applies next must replay its prepared message. Fixture: c2's patch
    // expects c1 (conflicts when rebased onto base); c3 creates a brand-new
    // file, so it applies cleanly once c2 is skipped.
    void conflictSkipDropsStoppedEntryAndKeepsReword() {
        const QString repo = m_tmp.filePath("skip");
        QVERIFY(QDir().mkpath(repo));
        runGit(repo, {"init", "-q", "-b", "main", "."});
        runGit(repo, {"config", "user.name", "Test"});
        runGit(repo, {"config", "user.email", "test@example.com"});
        auto writeCommit = [&](const QString &subject, const QString &name,
                               const QString &content) {
            {
                // Scoped: the handle must be closed (content flushed) before
                // git runs, exactly like initConflictChain's writeCommit.
                QFile file(repo + "/" + name);
                QVERIFY(file.open(QIODevice::WriteOnly));
                file.write(content.toUtf8());
            }
            runGit(repo, {"add", "."});
            runGit(repo, {"commit", "-q", "-m", subject});
        };
        writeCommit("base", "fileA.txt", "one\n");
        writeCommit("c1", "fileA.txt", "uno\n");
        writeCommit("c2", "fileA.txt", "dos\n");
        writeCommit("c3", "fileB.txt", "brand-new\n");

        GitService git(m_auth, m_ssh, m_api, this);
        git.setRepoPath(repo);
        const QList<CommitInfo> commits = oldestFirstLog(&git);
        QCOMPARE(commits.size(), 4);

        // Todo onto base: pick c2 (conflicts), reword c3 (prepared message).
        Rebase::TodoList todo = Rebase::generateTodoList({commits.at(2), commits.at(3)});
        todo[1].action = Rebase::Action::Reword;
        todo[1].rewordMessage = "reworded after skip\n";

        bool threw = false;
        try {
            git.rebaseInteractive(commits.at(0).oid, todo);
        } catch (const std::exception &) {
            threw = true;
        }
        QVERIFY(threw); // stop 1: pick c2 conflicts on base
        QVERIFY(git.operationState().rebasing);

        git.rebaseSkip(); // must not throw
        QVERIFY(!git.operationState().active());

        const QList<CommitInfo> after = oldestFirstLog(&git);
        QCOMPARE(after.size(), 2); // base + reworded c3; c1 and c2 dropped
        QCOMPARE(after.at(0).message, QString("base"));
        QCOMPARE(after.at(1).message, QString("reworded after skip"));
        QCOMPARE(readFile(repo, "fileB.txt"), QString("brand-new\n"));
        QCOMPARE(readFile(repo, "fileA.txt"), QString("one\n")); // c2 never applied
    }

    // Aborting a conflicted interactive rebase restores the pre-rebase state.
    void conflictAbortRestoresBranch() {
        GitService git(m_auth, m_ssh, m_api, this);
        QList<CommitInfo> commits;
        initConflictChain("abort", &git, &commits);

        Rebase::TodoList todo = Rebase::generateTodoList({commits.at(2), commits.at(3)});
        bool threw = false;
        try {
            git.rebaseInteractive(commits.at(0).oid, todo);
        } catch (const std::exception &) {
            threw = true;
        }
        QVERIFY(threw);
        QVERIFY(git.operationState().rebasing);

        git.rebaseAbort(); // must not throw
        QVERIFY(!git.operationState().active());

        const QList<CommitInfo> after = oldestFirstLog(&git);
        QCOMPARE(after.size(), 4);
        QCOMPARE(after.at(0).message, QString("base"));
        QCOMPARE(after.at(3).message, QString("c3"));
        QCOMPARE(readFile(m_tmp.filePath("abort"), "fileA.txt"), QString("tres\n"));
        // fileB.txt is tracked by the pre-rebase HEAD (c3), so abort restores
        // it — it must not be left behind as an untracked artifact.
        QCOMPARE(readFile(m_tmp.filePath("abort"), "fileB.txt"), QString("new\n"));
    }

    // End-to-end through the real widgets: interactive rebase conflicts, the
    // EXISTING ConflictDialog opens, each resolution chains onto continue, a
    // second conflict stop reopens the dialog, and the rebase result prompt
    // follows. Two stops: first resolved with ours, then with theirs.
    void historyWidgetResolvesConflictsViaDialog() {
        GitService git(m_auth, m_ssh, m_api, this);
        initConflictChain("gui", &git, nullptr);

        RepoManager repos;
        repos.addRepository(m_tmp.filePath("gui"));
        repos.selectRepository(0);

        HistoryWidget widget(&git, &repos);
        widget.resize(1100, 700);
        widget.show();
        QVERIFY(QTest::qWaitForWindowExposed(&widget, 5000));
        widget.refresh();

        auto *log = widget.findChild<QListView *>();
        QVERIFY(log);
        QTRY_COMPARE(log->model()->rowCount(), 4);

        // Newest-first rows: c3, c2, c1, base. Select the contiguous run
        // including HEAD (rows 0..2) so the dialog base is c0.
        auto *selection = log->selectionModel();
        QVERIFY(selection);
        const auto flags = QItemSelectionModel::SelectionFlag::Select;
        for (int row = 0; row <= 2; ++row)
            selection->select(log->model()->index(row, 0), flags);
        QCOMPARE(selection->selectedRows(0).size(), 3);

        auto *rebaseButton = widget.findChild<QPushButton *>("interactiveRebaseButton");
        QVERIFY(rebaseButton);
        rebaseButton->click();

        int conflictDialogsSeen = 0;
        int resolutionsDone = 0;
        bool rebaseDialogTouched = false;
        bool done = false;

        auto *tick = new QTimer(&widget);
        tick->setInterval(100);
        QObject::connect(tick, &QTimer::timeout, &widget, [&] {
            if (done)
                return;
            QWidget *modal = QApplication::activeModalWidget();
            if (!modal)
                return;
            if (auto *dialog = qobject_cast<InteractiveRebaseDialog *>(modal)) {
                if (rebaseDialogTouched)
                    return;
                rebaseDialogTouched = true;
                auto *list = dialog->findChild<QListWidget *>("rebaseTodoList");
                if (!list)
                    return;
                // Rows oldest-first: c1, c2, c3. Drop c1 so the todo is
                // [pick c2, pick c3] onto base — c2's patch conflicts.
                auto combos = combosFor(list, 3);
                combos[0]->setCurrentIndex(4); // drop
                // Defer the click: accepting opens the confirmation
                // synchronously and would re-enter the slot.
                QTimer::singleShot(0, &widget, [&] {
                    auto *m = qobject_cast<InteractiveRebaseDialog *>(
                        QApplication::activeModalWidget());
                    auto *go = m ? m->findChild<QPushButton *>("rebaseButton") : nullptr;
                    if (go)
                        go->click();
                });
                return;
            }
            if (auto *conflict = qobject_cast<ConflictDialog *>(modal)) {
                // Stack-allocated dialogs can reuse the same address, so mark
                // handled dialogs with a property instead of comparing pointers.
                if (conflict->property("tickHandled").toBool())
                    return;
                conflict->setProperty("tickHandled", true);
                conflictDialogsSeen++;
                // Stop 1: keep ours ("one"); stop 2: take theirs ("tres").
                QPushButton *btn = buttonWithText(
                    conflict, resolutionsDone == 0 ? "Use Ours" : "Use Theirs");
                QVERIFY2(btn, "ConflictDialog resolution button missing");
                QTest::mouseClick(btn, Qt::MouseButton::LeftButton);
                resolutionsDone++;
                return;
            }
            if (auto *box = qobject_cast<QMessageBox *>(modal)) {
                if (box->windowTitle().contains("Confirm", Qt::CaseInsensitive)) {
                    if (auto *yes = box->button(QMessageBox::Yes))
                        QTest::mouseClick(yes, Qt::MouseButton::LeftButton);
                    return;
                }
                if (box->windowTitle().contains("Rebase complete", Qt::CaseInsensitive)) {
                    QPushButton *close = buttonWithText(box, "Close");
                    if (close) {
                        QTest::mouseClick(close, Qt::MouseButton::LeftButton);
                        done = true;
                    }
                }
            }
        });
        tick->start();

        QTRY_VERIFY_WITH_TIMEOUT(done, 60000);
        tick->stop();

        // Both conflict stops went through the existing ConflictDialog.
        QCOMPARE(conflictDialogsSeen, 2);
        QCOMPARE(resolutionsDone, 2);
        QVERIFY(!git.operationState().active());

        const QList<CommitInfo> after = oldestFirstLog(&git);
        QCOMPARE(after.size(), 3); // base, resolved c2, resolved c3
        QCOMPARE(after.at(1).message, QString("c2"));
        QCOMPARE(after.at(2).message, QString("c3"));
        QCOMPARE(readFile(m_tmp.filePath("gui"), "fileA.txt"), QString("tres\n"));
        QVERIFY(QFile::exists(m_tmp.filePath("gui") + "/fileB.txt"));
    }
};

QTEST_MAIN(TestConflictRecovery)
#include "test_conflict_recovery.moc"