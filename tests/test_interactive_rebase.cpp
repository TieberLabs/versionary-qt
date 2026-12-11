#include "ui/InteractiveRebaseDialog.h"

#include "core/AuthStore.h"
#include "core/GitRunner.h"
#include "core/SshStore.h"
#include "git/GitService.h"
#include "net/ApiClient.h"

#include "ui/HistoryWidget.h"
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
#include <QtTest/QtTest>

namespace {

void runGit(const QString &repo, const QStringList &args) {
    const GitResult result = GitRunner().run(args, repo);
    QVERIFY2(result.ok(), qPrintable(result.stderrText));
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

QHash<QString, QString> fullMessagesFor(GitService *git, const QList<CommitInfo> &commits) {
    QHash<QString, QString> messages;
    for (const CommitInfo &commit : commits)
        messages.insert(commit.oid, git->commitFullMessage(commit.oid));
    return messages;
}

} // namespace

class TestInteractiveRebase : public QObject {
    Q_OBJECT

    QTemporaryDir m_tmp;
    AuthStore *m_auth = nullptr;
    SshStore *m_ssh = nullptr;
    ApiClient *m_api = nullptr;
    GitService *m_git = nullptr;

    void initRepo(const QString &name, int commitCount, QList<CommitInfo> *commitsOut,
                  QHash<QString, QString> *messagesOut) {
        const QString repo = m_tmp.filePath(name);
        QVERIFY(QDir().mkpath(repo));
        runGit(repo, {"init", "-q", "-b", "main", "."});
        runGit(repo, {"config", "user.name", "Test"});
        runGit(repo, {"config", "user.email", "test@example.com"});
        for (int i = 0; i < commitCount; ++i) {
            QFile file(repo + "/file" + QString::number(i) + ".txt");
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write(("content " + QString::number(i) + "\n").toUtf8());
            file.close();
            runGit(repo, {"add", "."});
            runGit(repo, {"commit", "-q", "-m", "c" + QString::number(i)});
        }
        m_git->setRepoPath(repo);
        QList<CommitInfo> commits = oldestFirstLog(m_git);
        QCOMPARE(commits.size(), commitCount);
        if (commitsOut)
            *commitsOut = commits;
        if (messagesOut)
            *messagesOut = fullMessagesFor(m_git, commits);
    }

private slots:
    void initTestCase() {
        QVERIFY(m_tmp.isValid());
        m_auth = new AuthStore(m_tmp.filePath("tokens.json"));
        m_ssh = new SshStore(m_tmp.filePath("ssh.json"));
        m_api = new ApiClient(this);
        m_git = new GitService(m_auth, m_ssh, m_api, this);
    }

    void buildsOldestFirstTodoWithParentBase() {
        QList<CommitInfo> all;
        QHash<QString, QString> messages;
        initRepo("dialog-base", 4, &all, &messages); // base + c1..c3

        QList<CommitInfo> selection(all.mid(1)); // c1..c3, oldest first
        InteractiveRebaseDialog dialog(selection, messages);

        QCOMPARE(dialog.todoList().size(), 3);
        QCOMPARE(dialog.todoList().at(0).shortOid, selection.at(0).shortOid());
        QCOMPARE(dialog.todoList().at(2).shortOid, selection.at(2).shortOid());
        for (const Rebase::TodoEntry &entry : dialog.todoList())
            QCOMPARE(entry.action, Rebase::Action::Pick);
        QCOMPARE(dialog.baseCommit(), all.first().oid); // parent of the oldest selected
        QVERIFY(dialog.isValid());
    }

    void squashDropAndReorderThroughControls() {
        QList<CommitInfo> all;
        QHash<QString, QString> messages;
        initRepo("dialog-squash", 5, &all, &messages); // base + c1..c4

        QList<CommitInfo> selection(all.mid(1)); // c1..c4
        InteractiveRebaseDialog dialog(selection, messages);
        QVERIFY(dialog.isValid());

        auto *list = dialog.findChild<QListWidget *>();
        QVERIFY(list);
        const auto combos = combosFor(list, 4);
        QCOMPARE(combos.size(), 4);

        combos[1]->setCurrentIndex(2); // squash c2 into c1
        combos[3]->setCurrentIndex(4); // drop c4
        QVERIFY(dialog.isValid());

        list->setCurrentRow(2);
        auto *moveUp = dialog.findChild<QPushButton *>("moveUpButton");
        QVERIFY(moveUp);
        moveUp->click();

        // c1, c3, c2(squash into c3), c4(drop)
        QCOMPARE(dialog.todoList().size(), 4);
        QCOMPARE(dialog.todoList().at(1).shortOid, selection.at(2).shortOid());
        QCOMPARE(dialog.todoList().at(2).action, Rebase::Action::Squash);
        QCOMPARE(dialog.todoList().at(3).action, Rebase::Action::Drop);
        QVERIFY(dialog.isValid());

        m_git->rebaseInteractive(dialog.baseCommit(), dialog.todoList());

        const auto log = oldestFirstLog(m_git);
        QCOMPARE(log.size(), 3); // base, c1, c3+c2
        QCOMPARE(log.at(0).message, QString("c0"));
        QCOMPARE(log.at(1).message, QString("c1"));
        QCOMPARE(log.at(2).message, QString("c3"));
        const auto details = m_git->commitDetails(log.at(2).oid);
        QVERIFY(details.body.contains("c2"));
    }

    void rewordUsesEditedFullMessage() {
        QList<CommitInfo> all;
        QHash<QString, QString> messages;
        initRepo("dialog-reword", 4, &all, &messages); // base + c1..c3

        QList<CommitInfo> selection(all.mid(1)); // c1..c3
        InteractiveRebaseDialog dialog(selection, messages);
        QVERIFY(dialog.isValid());

        auto *list = dialog.findChild<QListWidget *>();
        QVERIFY(list);
        const auto combos = combosFor(list, 3);

        combos[1]->setCurrentIndex(1); // reword c2
        QVERIFY(dialog.todoList().at(1).rewordMessage.contains("c2")); // prefilled original
        dialog.setRewordMessage(1, "rewritten c2\n\nrewritten body");
        QCOMPARE(dialog.todoList().at(1).message, QString("rewritten c2"));
        QCOMPARE(dialog.todoList().at(1).rewordMessage,
                 QString("rewritten c2\n\nrewritten body"));
        QVERIFY(dialog.isValid());
        m_git->rebaseInteractive(dialog.baseCommit(), dialog.todoList());

        const auto log = oldestFirstLog(m_git);
        QCOMPARE(log.size(), 4); // base, c1, rewritten c2, c3
        QCOMPARE(log.at(2).message, QString("rewritten c2"));
        const auto details = m_git->commitDetails(log.at(2).oid);
        QVERIFY(details.body.contains("rewritten body"));
    }

    void squashThenRewordUsesCorrectMessage() {
        QList<CommitInfo> all;
        QHash<QString, QString> messages;
        initRepo("dialog-squash-then-reword", 5, &all, &messages); // base + c1..c4

        QList<CommitInfo> selection(all.mid(1)); // c1..c4
        InteractiveRebaseDialog dialog(selection, messages);
        QVERIFY(dialog.isValid());

        auto *list = dialog.findChild<QListWidget *>();
        QVERIFY(list);
        auto combos = combosFor(list, 4); // refreshed after row rebuilds

        combos[0]->setCurrentIndex(1); // reword c1
        dialog.setRewordMessage(0, "rewritten c1\n\nrewritten c1 body");
        combos = combosFor(list, 4); // setRewordMessage rebuilds the rows
        combos[1]->setCurrentIndex(2); // squash c2 into c1
        combos[2]->setCurrentIndex(1); // reword c3
        dialog.setRewordMessage(2, "rewritten c3\n\nrewritten c3 body");
        QVERIFY(dialog.isValid());
        QVERIFY2(dialog.todoList().at(1).action == Rebase::Action::Squash,
                 qUtf8Printable(Rebase::todoListToText(dialog.todoList())));

        m_git->rebaseInteractive(dialog.baseCommit(), dialog.todoList());
        const auto log = oldestFirstLog(m_git);
        QCOMPARE(log.size(), 4); // base, rewritten c1, rewritten c3, c4
        QCOMPARE(log.at(1).message, QString("rewritten c1"));
        QVERIFY(m_git->commitDetails(log.at(1).oid).body.contains("rewritten c1 body"));
        QCOMPARE(log.at(2).message, QString("rewritten c3"));
        QVERIFY(m_git->commitDetails(log.at(2).oid).body.contains("rewritten c3 body"));
        QCOMPARE(log.at(3).message, QString("c4"));
    }

    void rewordWithoutEditKeepsOriginalBody() {
        const QString repo = m_tmp.filePath("dialog-keep-body");
        QVERIFY(QDir().mkpath(repo));
        runGit(repo, {"init", "-q", "-b", "main", "."});
        runGit(repo, {"config", "user.name", "Test"});
        runGit(repo, {"config", "user.email", "test@example.com"});
        for (int i = 0; i < 3; ++i) {
            QFile file(repo + "/file" + QString::number(i) + ".txt");
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write(("content " + QString::number(i) + "\n").toUtf8());
            file.close();
            runGit(repo, {"add", "."});
            if (i == 1)
                runGit(repo, {"commit", "-q", "-m", "c1", "-m", "body for c1"});
            else
                runGit(repo, {"commit", "-q", "-m", "c" + QString::number(i)});
        }
        m_git->setRepoPath(repo);

        QList<CommitInfo> all = oldestFirstLog(m_git);
        QHash<QString, QString> messages = fullMessagesFor(m_git, all);
        QList<CommitInfo> selection(all.mid(1)); // c1..c2

        InteractiveRebaseDialog dialog(selection, messages);
        auto *list = dialog.findChild<QListWidget *>();
        QVERIFY(list);
        const auto combos = combosFor(list, 2);
        combos[0]->setCurrentIndex(1); // reword c1 without editing

        const QString original = messages.value(all.at(1).oid);
        QVERIFY(original.contains("body for c1"));
        QCOMPARE(dialog.todoList().at(0).rewordMessage, original);

        m_git->rebaseInteractive(dialog.baseCommit(), dialog.todoList());
        const auto log = oldestFirstLog(m_git);
        QCOMPARE(log.size(), 3);
        QVERIFY(log.at(1).message == "c1");
        QVERIFY(m_git->commitDetails(log.at(1).oid).body.contains("body for c1"));
    }

    void droppingOldestKeepsOriginalBase() {
        QList<CommitInfo> all;
        QHash<QString, QString> messages;
        initRepo("dialog-drop-oldest", 4, &all, &messages); // base + c1..c3

        QList<CommitInfo> selection(all.mid(1)); // c1..c3
        InteractiveRebaseDialog dialog(selection, messages);
        QCOMPARE(dialog.baseCommit(), all.first().oid);

        auto *list = dialog.findChild<QListWidget *>();
        QVERIFY(list);
        const auto combos = combosFor(list, 3);
        combos[0]->setCurrentIndex(4); // drop the oldest selected commit
        QVERIFY(dialog.isValid());
        QCOMPARE(dialog.baseCommit(), all.first().oid); // base unchanged

        m_git->rebaseInteractive(dialog.baseCommit(), dialog.todoList());
        const auto log = oldestFirstLog(m_git);
        QCOMPARE(log.size(), 3); // base, c2, c3 (c1 gone)
        QCOMPARE(log.at(1).message, QString("c2"));
        QCOMPARE(log.at(2).message, QString("c3"));
    }

    void refusesInvalidTodoAndResetRestoresPicks() {
        QList<CommitInfo> all;
        QHash<QString, QString> messages;
        initRepo("dialog-invalid", 4, &all, &messages); // base + c1..c3

        QList<CommitInfo> selection(all.mid(1));
        InteractiveRebaseDialog dialog(selection, messages);
        QVERIFY(dialog.isValid());

        auto *list = dialog.findChild<QListWidget *>();
        QVERIFY(list);
        const auto combos = combosFor(list, 3);

        combos[0]->setCurrentIndex(2); // squash as the first commit: invalid
        QVERIFY(!dialog.isValid());
        auto *rebase = dialog.findChild<QPushButton *>("rebaseButton");
        QVERIFY(rebase);
        QVERIFY(!rebase->isEnabled());

        combos[1]->setCurrentIndex(4); // drop c2
        combos[2]->setCurrentIndex(4); // drop c3
        QVERIFY(!dialog.isValid()); // nothing left to apply

        auto *reset = dialog.findChild<QPushButton *>("resetButton");
        QVERIFY(reset);
        reset->click();
        QVERIFY(dialog.isValid());
        for (const Rebase::TodoEntry &entry : dialog.todoList())
            QCOMPARE(entry.action, Rebase::Action::Pick);
    }

    void historyWidgetRejectsNonContiguousSelection() {
        const QString repo = m_tmp.filePath("history-invalid");
        QList<CommitInfo> all;
        QHash<QString, QString> messages;
        initRepo("history-invalid", 4, &all, &messages);

        GitService git(m_auth, m_ssh, m_api, this);
        git.setRepoPath(repo);
        RepoManager repos;
        repos.addRepository(repo);
        repos.selectRepository(0);

        HistoryWidget widget(&git, &repos);
        widget.show();
        QVERIFY(QTest::qWaitForWindowExposed(&widget, 5000));
        widget.refresh();
        auto *log = widget.findChild<QListView *>();
        QVERIFY(log);
        auto *selection = log->selectionModel();
        QVERIFY(selection);
        QString lastStatus;
        bool lastError = false;
        QObject::connect(&widget, &HistoryWidget::statusMessage, &widget,
                         [&](const QString &m, bool e) { lastStatus = m; lastError = e; });
        auto *button = widget.findChild<QPushButton *>("interactiveRebaseButton");
        QVERIFY(button);

        // Rows 1..3 exclude HEAD (row 0) — invalid.
        selection->clearSelection();
        for (int row = 1; row <= 3; ++row)
            selection->select(log->model()->index(row, 0),
                              QItemSelectionModel::SelectionFlag::Select);
        button->click();
        QVERIFY(lastError);
        QVERIFY(lastStatus.contains("contiguous"));

        // Rows 0 and 2 leave a gap (row 1 unselected) — invalid.
        lastStatus.clear();
        selection->clearSelection();
        selection->select(log->model()->index(0, 0), QItemSelectionModel::SelectionFlag::Select);
        selection->select(log->model()->index(2, 0), QItemSelectionModel::SelectionFlag::Select);
        button->click();
        QVERIFY(lastError);
        QVERIFY(lastStatus.contains("contiguous"));

        for (QWidget *w : QApplication::topLevelWidgets())
            QVERIFY(!qobject_cast<InteractiveRebaseDialog *>(w));
    }

    void historyWidgetCanRewordFromSelection() {
        // Drive the real History widget: select a contiguous range including
        // HEAD, open the dialog from its button, reword a commit, accept the
        // confirmation, and verify the rewritten history. The modal dialogs
        // run nested event loops, so a repeating timer drives them instead of
        // polling from the test thread.
        const QString repo = m_tmp.filePath("history-e2e");
        QList<CommitInfo> all;
        QHash<QString, QString> messages;
        initRepo("history-e2e", 4, &all, &messages); // base + c1..c3

        GitService git(m_auth, m_ssh, m_api, this);
        git.setRepoPath(repo);
        RepoManager repos;
        repos.addRepository(repo);
        repos.selectRepository(0);

        HistoryWidget widget(&git, &repos);
        widget.resize(1100, 700);
        widget.show();
        QVERIFY(QTest::qWaitForWindowExposed(&widget, 5000));
        widget.refresh();

        auto *log = widget.findChild<QListView *>();
        QVERIFY(log);
        QCOMPARE(log->model()->rowCount(), 4);

        // Rows are newest-first: c3, c2, c1. Select the contiguous run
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

        bool dialogTouched = false;
        bool done = false;
        auto *tick = new QTimer(&widget);
        tick->setInterval(100);
        QObject::connect(tick, &QTimer::timeout, &widget, [&] {
            if (done)
                return;
            if (auto *dialog = qobject_cast<InteractiveRebaseDialog *>(QApplication::activeModalWidget())) {
                if (!dialogTouched) {
                    dialogTouched = true;
                    auto *list = dialog->findChild<QListWidget *>();
                    if (!list)
                        return;
                    auto combos = combosFor(list, 3);
                    combos[1]->setCurrentIndex(1); // reword c2
                    dialog->setRewordMessage(1, "rewritten from GUI\n\nGUI body");
                    // Defer the click: accepting the dialog opens the
                    // confirmation synchronously and would re-enter the slot.
                    QTimer::singleShot(0, &widget, [&] {
                        auto *d = qobject_cast<InteractiveRebaseDialog *>(
                            QApplication::activeModalWidget());
                        auto *go = d ? d->findChild<QPushButton *>("rebaseButton") : nullptr;
                        if (go)
                            go->click();
                    });
                }
                return;
            }
            if (auto *modal = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) {
                if (modal->windowTitle().contains("Confirm", Qt::CaseInsensitive)) {
                    if (auto *yes = modal->button(QMessageBox::Yes))
                        QTest::mouseClick(yes, Qt::MouseButton::LeftButton);
                    return;
                }
                if (modal->windowTitle().contains("Rebase complete", Qt::CaseInsensitive)) {
                    QPushButton *close = nullptr;
                    for (auto *button : modal->findChildren<QPushButton *>()) {
                        if (button->text() == "Close") {
                            close = button;
                            break;
                        }
                    }
                    if (close) {
                        QTest::mouseClick(close, Qt::MouseButton::LeftButton);
                        done = true;
                    }
                }
            }
        });
        tick->start();

        QTRY_VERIFY_WITH_TIMEOUT(done, 30000);
        tick->stop();

        const auto after = oldestFirstLog(&git);
        QCOMPARE(after.size(), 4); // base, c1, rewritten c2, c3
        QCOMPARE(after.at(2).message, QString("rewritten from GUI"));
        QVERIFY(git.commitDetails(after.at(2).oid).body.contains("GUI body"));
    }
};

QTEST_MAIN(TestInteractiveRebase)
#include "test_interactive_rebase.moc"