#include "core/AuthStore.h"
#include "core/GitRunner.h"
#include "core/IdentityStore.h"
#include "core/SshStore.h"
#include "git/GitService.h"
#include "git/OperationState.h"
#include "net/ApiClient.h"
#include "ui/WorktreeUtils.h"

#include <QFile>
#include <QTemporaryDir>
#include <QtTest/QtTest>

// E2E test for worktree lifecycle: create -> edit -> merge-back -> remove
// Including dirty-worktree guard behavior
class TestWorktreeLifecycle : public QObject {
    Q_OBJECT
private slots:
    void initTestCase() {
        m_tmp = new QTemporaryDir();
        QVERIFY(m_tmp->isValid());
        const QString base = m_tmp->path();

        // Create a bare remote repo
        GitRunner git;
        auto run = [&](const QString &cwd, const QStringList &args) {
            const GitResult r = git.run(args, cwd);
            QVERIFY2(r.ok(), qPrintable(cwd + ": " + r.stderrText));
        };

        run(base, {"init", "--bare", "-b", "main", "remote.git"});

        // Create working directory
        m_work = base + "/work";
        QDir().mkpath(m_work);
        run(m_work, {"init", "-b", "main", "."});
        run(m_work, {"config", "user.name", "Test User"});
        run(m_work, {"config", "user.email", "test@test.com"});
        run(m_work, {"remote", "add", "origin", base + "/remote.git"});

        // Initial commit
        QFile f(m_work + "/README.md");
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Text));
        f.write("# Test Repo\n");
        f.close();
        run(m_work, {"add", "."});
        run(m_work, {"commit", "-m", "Initial commit"});
        run(m_work, {"push", "origin", "main:main"});

        // Create feature branch with a commit
        run(m_work, {"checkout", "-b", "feature", "main"});
        QFile f2(m_work + "/feature.txt");
        QVERIFY(f2.open(QIODevice::WriteOnly | QIODevice::Text));
        f2.write("feature content\n");
        f2.close();
        run(m_work, {"add", "."});
        run(m_work, {"commit", "-m", "Add feature"});
        run(m_work, {"push", "origin", "feature:feature"});

        // Go back to main
        run(m_work, {"checkout", "main"});

        m_auth = new AuthStore(base + "/tokens.json");
        m_ssh = new SshStore(base + "/ssh.json");
        m_api = new ApiClient(this);
        m_git = new GitService(m_auth, m_ssh, m_api, this);
        m_git->setRepoPath(m_work);
    }

    void cleanupTestCase() {
        delete m_tmp;
    }

    void test_createWorktree_newBranch() {
        const QString wtPath = m_tmp->path() + "/worktree-feature";
        m_git->addWorktree(wtPath, "feature-branch", true, "main");

        QVERIFY(QDir(wtPath).exists());
        QVERIFY(QFile::exists(wtPath + "/README.md"));

        // Verify worktree is listed
        QList<WorktreeInfo> worktrees = m_git->listWorktrees();
        QVERIFY(worktrees.size() >= 2); // main + worktree

        bool found = false;
        for (const WorktreeInfo &wt : worktrees) {
            if (wt.path == wtPath) {
                found = true;
                QCOMPARE(wt.branch, QString("feature-branch"));
                break;
            }
        }
        QVERIFY(found);
    }

    void test_createWorktree_existingBranch() {
        const QString wtPath = m_tmp->path() + "/worktree-existing";
        m_git->addWorktree(wtPath, "feature", false, "");

        QVERIFY(QDir(wtPath).exists());
        QVERIFY(QFile::exists(wtPath + "/feature.txt"));

        // Verify branch is checked out
        GitRunner git;
        QString gitDir = git.resolveGitDir(wtPath);
        GitResult r = git.run({"branch", "--show-current"}, gitDir);
        QVERIFY(r.ok());
        QCOMPARE(r.stdoutText.trimmed(), QString("feature"));
    }

    void test_editInWorktree() {
        const QString wtPath = m_tmp->path() + "/worktree-edit";
        m_git->addWorktree(wtPath, "edit-branch", true, "main");

        // Make changes in worktree. Worktree-internal operations must run
        // from the worktree's WORKING directory, not from its gitdir.
        GitRunner git;

        QFile f(wtPath + "/edit.txt");
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Text));
        f.write("edited content\n");
        f.close();

        GitResult r = git.run({"add", "."}, wtPath);
        QVERIFY(r.ok());
        r = git.run({"commit", "-m", "Edit in worktree"}, wtPath);
        QVERIFY(r.ok());

        // Verify commit exists
        r = git.run({"log", "--oneline", "-1"}, wtPath);
        QVERIFY(r.ok());
        QVERIFY(r.stdoutText.contains("Edit in worktree"));
    }

    void test_mergeBack_worktreeToMain() {
        // Create worktree with changes
        const QString wtPath = m_tmp->path() + "/worktree-merge";
        m_git->addWorktree(wtPath, "merge-branch", true, "main");

        GitRunner git;

        QFile f(wtPath + "/merge-feature.txt");
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Text));
        f.write("merge feature\n");
        f.close();
        QVERIFY(git.run({"add", "."}, wtPath).ok());
        QVERIFY(git.run({"commit", "-m", "Merge feature"}, wtPath).ok());
        QVERIFY(git.run({"push", "origin", "merge-branch:merge-branch"}, wtPath).ok());

        // Switch back to main repo and merge
        m_git->setRepoPath(m_work);
        // Fetch the branch
        git.run({"fetch", "origin", "merge-branch"}, m_work);

        // Merge with --no-ff
        GitResult r = git.run({"merge", "--no-ff", "origin/merge-branch"}, m_work);
        QVERIFY2(r.ok(), qPrintable(r.stderrText));

        // Verify merge commit
        r = git.run({"log", "--oneline", "-1"}, m_work);
        QVERIFY(r.ok());
        QVERIFY(r.stdoutText.contains("Merge"));
    }

    void test_removeWorktree_clean() {
        const QString wtPath = m_tmp->path() + "/worktree-remove-clean";
        m_git->addWorktree(wtPath, "remove-clean", true, "main");

        QVERIFY(QDir(wtPath).exists());

        // Remove worktree
        bool ok = m_git->removeWorktree(wtPath, false);
        QVERIFY(ok);

        QVERIFY(!QDir(wtPath).exists());

        // Verify worktree is no longer listed
        QList<WorktreeInfo> worktrees = m_git->listWorktrees();
        for (const WorktreeInfo &wt : worktrees) {
            QVERIFY(wt.path != wtPath);
        }
    }

    void test_removeWorktree_dirty_guard() {
        const QString wtPath = m_tmp->path() + "/worktree-dirty";
        m_git->addWorktree(wtPath, "dirty-branch", true, "main");

        // Make uncommitted changes
        QFile f(wtPath + "/dirty.txt");
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Text));
        f.write("uncommitted\n");
        f.close();

        // Try to remove without force - should fail
        bool ok = m_git->removeWorktree(wtPath, false);
        QVERIFY(!ok);

        // Worktree should still exist
        QVERIFY(QDir(wtPath).exists());

        // Force remove should succeed
        ok = m_git->removeWorktree(wtPath, true);
        QVERIFY(ok);

        QVERIFY(!QDir(wtPath).exists());
    }

    void test_isWorktreeDirty() {
        const QString wtPath = m_tmp->path() + "/worktree-dirty-check";
        m_git->addWorktree(wtPath, "dirty-check", true, "main");

        // Initially clean
        QVERIFY(!WorktreeUtils::isWorktreeDirty(wtPath));

        // Make uncommitted changes
        QFile f(wtPath + "/dirty-check.txt");
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Text));
        f.write("uncommitted\n");
        f.close();

        // Should be dirty
        QVERIFY(WorktreeUtils::isWorktreeDirty(wtPath));

        // Commit changes
        GitRunner git;
        QVERIFY(git.run({"add", "."}, wtPath).ok());
        QVERIFY(git.run({"commit", "-m", "Commit dirty"}, wtPath).ok());

        // Should be clean again
        QVERIFY(!WorktreeUtils::isWorktreeDirty(wtPath));
    }

    void test_getAheadBehind() {
        const QString wtPath = m_tmp->path() + "/worktree-aheadbehind";
        m_git->addWorktree(wtPath, "ahead-behind", true, "main");

        // Make commits in worktree (working dir, not gitdir)
        GitRunner git;

        QFile f1(wtPath + "/ahead1.txt");
        QVERIFY(f1.open(QIODevice::WriteOnly | QIODevice::Text));
        f1.write("ahead1\n");
        f1.close();
        QVERIFY(git.run({"add", "."}, wtPath).ok());
        QVERIFY(git.run({"commit", "-m", "Ahead 1"}, wtPath).ok());

        QFile f2(wtPath + "/ahead2.txt");
        QVERIFY(f2.open(QIODevice::WriteOnly | QIODevice::Text));
        f2.write("ahead2\n");
        f2.close();
        QVERIFY(git.run({"add", "."}, wtPath).ok());
        QVERIFY(git.run({"commit", "-m", "Ahead 2"}, wtPath).ok());

        // Push with -u to create the upstream AND set tracking
        // (local == upstream -> 0/0 so far)
        QVERIFY(git.run({"push", "-u", "origin", "ahead-behind"}, wtPath).ok());

        // Two more local commits -> 2 ahead of the upstream
        QFile f3(wtPath + "/ahead3.txt");
        QVERIFY(f3.open(QIODevice::WriteOnly | QIODevice::Text));
        f3.write("ahead3\n");
        f3.close();
        QVERIFY(git.run({"add", "."}, wtPath).ok());
        QVERIFY(git.run({"commit", "-m", "Ahead 3"}, wtPath).ok());
        QFile f4(wtPath + "/ahead4.txt");
        QVERIFY(f4.open(QIODevice::WriteOnly | QIODevice::Text));
        f4.write("ahead4\n");
        f4.close();
        QVERIFY(git.run({"add", "."}, wtPath).ok());
        QVERIFY(git.run({"commit", "-m", "Ahead 4"}, wtPath).ok());

        // Advance the upstream from a second clone -> 1 behind
        const QString clonePath = m_tmp->path() + "/ahead-clone";
        QVERIFY(git.run({"clone", "--branch", "ahead-behind", m_tmp->path() + "/remote.git",
                         clonePath}, m_tmp->path()).ok());
        QVERIFY(git.run({"config", "user.name", "Other User"}, clonePath).ok());
        QVERIFY(git.run({"config", "user.email", "other@test.com"}, clonePath).ok());
        QFile f5(clonePath + "/upstream-commit.txt");
        QVERIFY(f5.open(QIODevice::WriteOnly | QIODevice::Text));
        f5.write("upstream commit\n");
        f5.close();
        QVERIFY(git.run({"add", "."}, clonePath).ok());
        QVERIFY(git.run({"commit", "-m", "Upstream commit"}, clonePath).ok());
        QVERIFY(git.run({"push", "origin", "ahead-behind"}, clonePath).ok());

        // Refresh the remote-tracking ref so the local repo sees the new upstream commit
        QVERIFY(git.run({"fetch", "origin"}, wtPath).ok());

        // Check ahead/behind
        int ahead = 0, behind = 0;
        QString upstream;
        WorktreeUtils::getAheadBehind(wtPath, "ahead-behind", ahead, behind, upstream);

        QCOMPARE(ahead, 2);
        QCOMPARE(behind, 1);
        QCOMPARE(upstream, QString("origin/ahead-behind"));
    }

    void test_getMainRepoPath() {
        const QString wtPath = m_tmp->path() + "/worktree-mainpath";
        m_git->addWorktree(wtPath, "mainpath-branch", true, "main");

        QString mainPath = WorktreeUtils::getMainRepoPath(wtPath);
        QVERIFY(!mainPath.isEmpty());
        // Should point to the main work directory or its .git
        QVERIFY(mainPath.contains("work") || mainPath.contains(".git"));
    }

    void test_fullLifecycle_createEditMergeRemove() {
        // CREATE
        const QString wtPath = m_tmp->path() + "/worktree-full";
        m_git->addWorktree(wtPath, "full-lifecycle", true, "main");
        QVERIFY(QDir(wtPath).exists());

        // EDIT - make changes in worktree (working dir, not gitdir)
        GitRunner git;

        QFile f(wtPath + "/lifecycle.txt");
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Text));
        f.write("lifecycle content\n");
        f.close();
        QVERIFY(git.run({"add", "."}, wtPath).ok());
        QVERIFY(git.run({"commit", "-m", "Lifecycle commit"}, wtPath).ok());
        QVERIFY(git.run({"push", "origin", "full-lifecycle:full-lifecycle"}, wtPath).ok());

        // VERIFY worktree has changes
        QVERIFY(!WorktreeUtils::isWorktreeDirty(wtPath));

        // MERGE BACK
        m_git->setRepoPath(m_work);
        git.run({"fetch", "origin", "full-lifecycle"}, m_work);
        GitResult r = git.run({"merge", "--no-ff", "origin/full-lifecycle"}, m_work);
        QVERIFY2(r.ok(), qPrintable(r.stderrText));

        // REMOVE WORKTREE
        bool ok = m_git->removeWorktree(wtPath, false);
        QVERIFY(ok);
        QVERIFY(!QDir(wtPath).exists());

        // VERIFY merge is in main history
        r = git.run({"log", "--oneline", "-5"}, m_work);
        QVERIFY(r.ok());
        QVERIFY(r.stdoutText.contains("Lifecycle commit") || r.stdoutText.contains("Merge"));
    }

    void test_lockUnlockWorktree() {
        const QString wtPath = m_tmp->path() + "/worktree-lock";
        m_git->addWorktree(wtPath, "lock-branch", true, "main");

        // A freshly created worktree is unlocked
        QVERIFY(!m_git->isWorktreeLocked(wtPath));

        GitRunner git;
        QVERIFY(git.run({"worktree", "lock", wtPath}, wtPath).ok());

        QVERIFY(m_git->isWorktreeLocked(wtPath));

        // Unlock via GitService
        m_git->unlockWorktree(wtPath);
        QVERIFY(!m_git->isWorktreeLocked(wtPath));
    }

private:
    QTemporaryDir *m_tmp = nullptr;
    QString m_work;
    AuthStore *m_auth = nullptr;
    SshStore *m_ssh = nullptr;
    ApiClient *m_api = nullptr;
    GitService *m_git = nullptr;
};

QTEST_MAIN(TestWorktreeLifecycle)
#include "test_worktreelifecycle.moc"
