#include "core/AuthStore.h"
#include "core/GitRunner.h"
#include "core/SshStore.h"
#include "git/GitService.h"
#include "git/WorktreeController.h"
#include "net/ApiClient.h"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QtTest/QtTest>

// Backend wiring for the worktree panel: GitService worktree primitives plus
// the guarded WorktreeController actions (create / teardown / merge-back).
class TestWorktree : public QObject {
    Q_OBJECT
private slots:
    void init();
    void cleanup();

    // GitService primitives
    void listsMainCheckout();
    void listsCreatedWorktrees();
    void removeCleanWorktree();
    void removeDirtyRefusedWithoutForce();
    void removeDirtyWithForce();
    void lockAndUnlock();

    // WorktreeController::createWorktree
    void createFromExistingBranch();
    void createNewBranch();
    void createRejectsEmptyDest();
    void createRejectsExistingDest();
    void createPropagatesGitError();

    // WorktreeController::guardState
    void guardStates();

    // WorktreeController::teardownWorktree (dirty guard)
    void teardownCancelIsNoop();
    void teardownDirtyRemoveRefused();
    void teardownDirtyForce();
    void teardownDirtyStashAndRemove();
    void teardownLockedRefused();

    // WorktreeController::mergeBack (dirty guard on main)
    void mergeBackFastForwards();
    void mergeBackGuardDirtyMain();
    void mergeBackDeleteAfter();

private:
    static void writeFile(const QString &path, const QString &content) {
        QFile f(path);
        QVERIFY2(f.open(QIODevice::WriteOnly | QIODevice::Text), qPrintable(path));
        f.write(content.toUtf8());
        f.close();
    }
    // Creates a worktree on a fresh branch off main; returns its path.
    QString addTestWorktree(const QString &name);
    void commitInWorktree(const QString &wtPath, const QString &file,
                          const QString &content, const QString &message);
    int worktreeCount();
    bool hasWorktree(const QString &path);

    QTemporaryDir *m_tmp = nullptr;
    QString m_work; // main repo working dir
    GitService *m_git = nullptr;
    WorktreeController *m_ctrl = nullptr;
    AuthStore *m_auth = nullptr;
    SshStore *m_ssh = nullptr;
    ApiClient *m_api = nullptr;
};

void TestWorktree::init() {
    m_tmp = new QTemporaryDir();
    QVERIFY2(m_tmp->isValid(), "QTemporaryDir");
    const QString base = m_tmp->path();
    m_work = base + "/repo";
    QDir().mkpath(m_work);
    GitRunner git;
    auto run = [&](const QStringList &args) {
        const GitResult r = git.run(args, m_work);
        QVERIFY2(r.ok(), qPrintable(args.join(' ') + ": " + r.stderrText));
    };
    run({"init", "-b", "main", "."});
    run({"config", "user.name", "T"});
    run({"config", "user.email", "t@t.t"});
    writeFile(m_work + "/a.txt", "x\n");
    run({"add", "."});
    run({"commit", "-m", "init"});

    m_auth = new AuthStore(base + "/tokens.json");
    m_ssh = new SshStore(base + "/ssh.json");
    m_api = new ApiClient();
    m_git = new GitService(m_auth, m_ssh, m_api);
    m_git->setRepoPath(m_work);
    m_ctrl = new WorktreeController(m_git);
}

void TestWorktree::cleanup() {
    delete m_ctrl;
    m_ctrl = nullptr;
    delete m_git;
    m_git = nullptr;
    delete m_api;
    m_api = nullptr;
    delete m_ssh;
    m_ssh = nullptr;
    delete m_auth;
    m_auth = nullptr;
    delete m_tmp;
    m_tmp = nullptr;
}

QString TestWorktree::addTestWorktree(const QString &name) {
    const QString dest = m_tmp->path() + "/wt-" + name;
    m_ctrl->createWorktree(dest, "wt-" + name + "-branch", true, "main");
    return dest;
}

void TestWorktree::commitInWorktree(const QString &wtPath, const QString &file,
                                    const QString &content, const QString &message) {
    GitRunner git;
    writeFile(wtPath + "/" + file, content);
    QVERIFY2(git.run({"add", "."}, wtPath).ok(), "worktree add");
    QVERIFY2(git.run({"commit", "-m", message}, wtPath).ok(), "worktree commit");
}

int TestWorktree::worktreeCount() {
    return m_git->listWorktrees().size();
}

bool TestWorktree::hasWorktree(const QString &path) {
    const QString target = QDir::cleanPath(QFileInfo(path).absoluteFilePath());
    for (const WorktreeInfo &wt : m_git->listWorktrees()) {
        if (QDir::cleanPath(QFileInfo(wt.path).absoluteFilePath()) == target)
            return true;
    }
    return false;
}

// --- GitService primitives -------------------------------------------------

void TestWorktree::listsMainCheckout() {
    const QList<WorktreeInfo> wts = m_git->listWorktrees();
    QCOMPARE(wts.size(), 1);
    QCOMPARE(wts.first().branch, QString("main"));
    QVERIFY(!wts.first().commit.isEmpty());
    QVERIFY(!wts.first().locked);
    QVERIFY(!wts.first().prunable);
    QVERIFY(!wts.first().bare);
    QVERIFY(wts.first().isDetached() == false);
}

void TestWorktree::listsCreatedWorktrees() {
    const QString wt = addTestWorktree("list");
    const QList<WorktreeInfo> wts = m_git->listWorktrees();
    QCOMPARE(wts.size(), 2);
    bool found = false;
    for (const WorktreeInfo &info : wts) {
        if (QDir::cleanPath(QFileInfo(info.path).absoluteFilePath()) ==
            QDir::cleanPath(QFileInfo(wt).absoluteFilePath())) {
            found = true;
            QCOMPARE(info.branch, QString("wt-list-branch"));
            QVERIFY(!info.commit.isEmpty());
        }
    }
    QVERIFY2(found, "created worktree missing from list");
}

void TestWorktree::removeCleanWorktree() {
    const QString wt = addTestWorktree("rmclean");
    QVERIFY(m_git->removeWorktree(wt, false));
    QVERIFY(!hasWorktree(wt));
    QVERIFY(!QFile::exists(wt + "/a.txt"));
    QCOMPARE(worktreeCount(), 1);
}

void TestWorktree::removeDirtyRefusedWithoutForce() {
    const QString wt = addTestWorktree("rmdirty");
    writeFile(wt + "/dirty.txt", "uncommitted\n");
    QVERIFY(!m_git->removeWorktree(wt, false)); // git refuses a dirty worktree
    QVERIFY(hasWorktree(wt));
    QCOMPARE(worktreeCount(), 2);
}

void TestWorktree::removeDirtyWithForce() {
    const QString wt = addTestWorktree("rmforce");
    writeFile(wt + "/dirty.txt", "uncommitted\n");
    QVERIFY(m_git->removeWorktree(wt, true));
    QVERIFY(!hasWorktree(wt));
    QCOMPARE(worktreeCount(), 1);
}

void TestWorktree::lockAndUnlock() {
    const QString wt = addTestWorktree("lock");
    QVERIFY(!m_git->isWorktreeLocked(wt));
    GitRunner git;
    QVERIFY2(git.run({"worktree", "lock", wt}, m_work).ok(), "git worktree lock");
    QVERIFY(m_git->isWorktreeLocked(wt));
    m_git->unlockWorktree(wt);
    QVERIFY(!m_git->isWorktreeLocked(wt));
}

// --- createWorktree --------------------------------------------------------

void TestWorktree::createFromExistingBranch() {
    GitRunner git;
    QVERIFY2(git.run({"branch", "feature"}, m_work).ok(), "branch feature");
    const QString dest = m_tmp->path() + "/wt-existing";
    const QString created = m_ctrl->createWorktree(dest, "feature", false, {});
    QVERIFY(QFile::exists(created + "/a.txt"));
    QVERIFY(hasWorktree(created));
    // The worktree has 'feature' checked out.
    bool found = false;
    for (const WorktreeInfo &info : m_git->listWorktrees()) {
        if (info.branch == "feature") {
            found = true;
            QCOMPARE(QDir::cleanPath(QFileInfo(info.path).absoluteFilePath()),
                     QDir::cleanPath(QFileInfo(created).absoluteFilePath()));
        }
    }
    QVERIFY(found);
}

void TestWorktree::createNewBranch() {
    const QString dest = m_tmp->path() + "/wt-new";
    m_ctrl->createWorktree(dest, "brand-new", true, "main");
    QVERIFY(QFile::exists(dest + "/a.txt"));
    // New branch exists and is checked out in the worktree.
    GitRunner git;
    const GitResult branches = git.run({"branch", "--list", "brand-new"}, m_work);
    QVERIFY(branches.stdoutText.contains("brand-new"));
    bool found = false;
    for (const WorktreeInfo &info : m_git->listWorktrees()) {
        if (info.branch == "brand-new")
            found = true;
    }
    QVERIFY(found);
}

void TestWorktree::createRejectsEmptyDest() {
    bool threw = false;
    try {
        m_ctrl->createWorktree({}, "main", false, {});
    } catch (const GitException &) {
        threw = true;
    }
    QVERIFY(threw);
}

void TestWorktree::createRejectsExistingDest() {
    const QString existing = m_tmp->path() + "/already-here";
    QDir().mkpath(existing);
    bool threw = false;
    QString message;
    try {
        m_ctrl->createWorktree(existing, "main", false, {});
    } catch (const GitException &e) {
        threw = true;
        message = e.qmessage();
    }
    QVERIFY(threw);
    QVERIFY(message.contains("already exists"));
}

void TestWorktree::createPropagatesGitError() {
    const QString dest = m_tmp->path() + "/wt-badref";
    bool threw = false;
    try {
        m_ctrl->createWorktree(dest, "no-such-ref", false, {});
    } catch (const GitException &) {
        threw = true;
    }
    QVERIFY(threw);
    QVERIFY(!hasWorktree(dest));
}

// --- guardState ------------------------------------------------------------

void TestWorktree::guardStates() {
    const QString wt = addTestWorktree("guard");
    QCOMPARE(m_ctrl->guardState(wt), WorktreeGuardState::Clean);

    writeFile(wt + "/untracked.txt", "new\n");
    QCOMPARE(m_ctrl->guardState(wt), WorktreeGuardState::Dirty);
    QVERIFY(QFile::remove(wt + "/untracked.txt"));
    QCOMPARE(m_ctrl->guardState(wt), WorktreeGuardState::Clean);

    GitRunner git;
    QVERIFY(git.run({"worktree", "lock", wt}, m_work).ok());
    QCOMPARE(m_ctrl->guardState(wt), WorktreeGuardState::Locked);

    QCOMPARE(m_ctrl->guardState(m_tmp->path() + "/does-not-exist"),
             WorktreeGuardState::NotFound);
}

// --- teardownWorktree ------------------------------------------------------

void TestWorktree::teardownCancelIsNoop() {
    const QString wt = addTestWorktree("tcancel");
    m_ctrl->teardownWorktree(wt, TeardownMode::Cancel);
    QVERIFY(hasWorktree(wt)); // still there
    QCOMPARE(worktreeCount(), 2);
}

void TestWorktree::teardownDirtyRemoveRefused() {
    const QString wt = addTestWorktree("tdirty");
    writeFile(wt + "/dirty.txt", "x\n");
    bool threw = false;
    try {
        m_ctrl->teardownWorktree(wt, TeardownMode::Remove);
    } catch (const GitException &e) {
        threw = true;
        // Assert the dirty guard's own message, not just any failure, so the
        // test fails if the guard is removed (git's refusal alone would still
        // throw a generic "could not remove" error).
        QVERIFY(e.qmessage().contains("uncommitted changes"));
    }
    QVERIFY(threw);          // dirty guard blocks a plain remove
    QVERIFY(hasWorktree(wt)); // nothing was removed
}

void TestWorktree::teardownDirtyForce() {
    const QString wt = addTestWorktree("tforce");
    writeFile(wt + "/dirty.txt", "x\n");
    m_ctrl->teardownWorktree(wt, TeardownMode::Force);
    QVERIFY(!hasWorktree(wt));
    QCOMPARE(worktreeCount(), 1);
}

void TestWorktree::teardownDirtyStashAndRemove() {
    const QString wt = addTestWorktree("tstash");
    writeFile(wt + "/dirty.txt", "keep me\n"); // untracked -> stashed with -u
    const int stashesBefore = m_git->listStashes().size();
    m_ctrl->teardownWorktree(wt, TeardownMode::StashAndRemove);
    QVERIFY(!hasWorktree(wt));          // worktree gone
    QCOMPARE(worktreeCount(), 1);
    // The uncommitted change was preserved in a stash (shared refs/stash).
    QVERIFY(m_git->listStashes().size() > stashesBefore);
}

void TestWorktree::teardownLockedRefused() {
    const QString wt = addTestWorktree("tlocked");
    GitRunner git;
    QVERIFY(git.run({"worktree", "lock", wt}, m_work).ok());
    bool threw = false;
    try {
        m_ctrl->teardownWorktree(wt, TeardownMode::Force); // even force is refused
    } catch (const GitException &e) {
        threw = true;
        QVERIFY(e.qmessage().contains("locked"));
    }
    QVERIFY(threw);
    QVERIFY(hasWorktree(wt));
}

// --- mergeBack -------------------------------------------------------------

void TestWorktree::mergeBackFastForwards() {
    const QString wt = addTestWorktree("mb");
    commitInWorktree(wt, "feature-file.txt", "feature work\n", "feature commit");

    m_ctrl->mergeBack("wt-mb-branch", "main");

    // Main repo fast-forwarded to include the feature commit.
    QVERIFY(QFile::exists(m_work + "/feature-file.txt"));
    const QList<CommitInfo> log = m_git->commitLog(0, 5, "main", {}, false);
    bool found = false;
    for (const CommitInfo &c : log) {
        if (c.message == "feature commit")
            found = true;
    }
    QVERIFY(found);
}

void TestWorktree::mergeBackGuardDirtyMain() {
    const QString wt = addTestWorktree("mbguard");
    commitInWorktree(wt, "feature-file.txt", "feature work\n", "feature commit");

    // Dirty the MAIN repo: the guard must block the merge-back.
    writeFile(m_work + "/local-change.txt", "uncommitted\n");
    bool threw = false;
    try {
        m_ctrl->mergeBack("wt-mbguard-branch", "main");
    } catch (const GitException &e) {
        threw = true;
        QVERIFY(e.qmessage().contains("main repository"));
    }
    QVERIFY(threw);
    QVERIFY(!QFile::exists(m_work + "/feature-file.txt")); // merge did not happen

    QVERIFY(QFile::remove(m_work + "/local-change.txt"));
}

void TestWorktree::mergeBackDeleteAfter() {
    const QString wt = addTestWorktree("mbdel");
    commitInWorktree(wt, "feature-file.txt", "feature work\n", "feature commit");

    m_ctrl->mergeBack("wt-mbdel-branch", "main", /*deleteWorktreeAfter=*/true);

    QVERIFY(QFile::exists(m_work + "/feature-file.txt")); // merged into main
    QVERIFY(!hasWorktree(wt));                            // worktree torn down
    QCOMPARE(worktreeCount(), 1);
}

QTEST_APPLESS_MAIN(TestWorktree)
#include "test_worktree.moc"
