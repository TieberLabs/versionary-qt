#pragma once

#include "git/GitService.h"
#include "models/GitTypes.h"

#include <QList>
#include <QObject>
#include <QString>

// Guard state of a linked worktree; drives which teardown flow the UI offers.
enum class WorktreeGuardState {
    NotFound,      ///< Not a registered worktree of the repository.
    Locked,        ///< Locked: must be unlocked before it can be removed.
    Dirty,         ///< Has uncommitted or untracked changes.
    CleanUnpushed, ///< Clean, but the branch has commits missing upstream.
    Clean          ///< Clean and in sync.
};

// How a teardown should proceed once the guard state is known.
enum class TeardownMode {
    Cancel,        ///< Do nothing.
    Remove,        ///< Remove only when safe; refuse a dirty worktree.
    Force,         ///< Remove with --force, discarding local changes.
    StashAndRemove ///< Stash uncommitted changes in the worktree, then remove.
};

// Maps worktree-panel actions (create, teardown, merge-back) onto GitService
// calls and enforces the dirty-worktree guards. This class never runs git
// itself: every operation is delegated to the GitService it is constructed
// with, so worktree logic lives in exactly one place (GitService).
//
// All methods are blocking, like GitService; wrap them with
// AsyncHelper::runBackground on the GUI thread. Failures throw GitException
// with a user-facing message, which AsyncHelper routes to its onError.
//
// CONTRACT: `git` must be bound to the MAIN repository (the checkout that owns
// the worktrees). listWorktrees/addWorktree/removeWorktree work from any
// worktree of that repo, but mergeBack merges into - and guards the
// cleanliness of - git->repoPath(), i.e. the main checkout.
class WorktreeController : public QObject {
    Q_OBJECT
public:
    explicit WorktreeController(GitService *git, QObject *parent = nullptr);

    /// Every worktree of the repository (main checkout + linked worktrees).
    QList<WorktreeInfo> listWorktrees();

    /// CREATE: validate destination/ref, then GitService::addWorktree.
    /// Returns the absolute path of the created worktree. Throws GitException
    /// with a clear message on invalid input or git failure.
    QString createWorktree(const QString &destPath, const QString &ref,
                           bool newBranch, const QString &startPoint);

    /// GUARD: compute the guard state for a worktree path. No side effects.
    WorktreeGuardState guardState(const QString &path);

    /// TEARDOWN: enforce the dirty/locked guards, then GitService::removeWorktree.
    /// Cancel is a no-op. A dirty worktree is refused under Remove;
    /// StashAndRemove stashes its changes first; Force discards them. Locked
    /// worktrees are always refused until unlocked. Throws GitException with a
    /// clear message when blocked.
    void teardownWorktree(const QString &path, TeardownMode mode);

    /// MERGE-BACK: merge a worktree's branch into the main repo. Guards that
    /// the main repo is clean first (a merge would otherwise clobber local
    /// changes), then GitService::mergeBranch. On conflict git fails and the
    /// repo is left in a recoverable merge state for ConflictDialog. If
    /// deleteWorktreeAfter, the worktree that had the source branch is torn
    /// down afterwards (stash-then-remove when it is dirty).
    void mergeBack(const QString &sourceBranch, const QString &targetBranch,
                   bool deleteWorktreeAfter = false);

private:
    GitService *m_git;
};
