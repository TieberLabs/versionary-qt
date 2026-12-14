#include "WorktreeController.h"

#include <QDir>
#include <QFileInfo>

namespace {
QString normalizePath(const QString &path) {
    if (path.isEmpty())
        return {};
    return QDir::cleanPath(QFileInfo(path).absoluteFilePath());
}

// A branch with commits ahead of its upstream has unpushed work. aheadBehind
// returns "behind\tahead" against origin/<branch>; when there is no upstream
// it yields 0/0, which we conservatively treat as "nothing unpushed".
bool branchHasUnpushed(GitService *git, const QString &branch) {
    const QStringList parts = git->aheadBehind(branch).split(QLatin1Char('\t'));
    return parts.value(1).toInt() > 0;
}
} // namespace

WorktreeController::WorktreeController(GitService *git, QObject *parent)
    : QObject(parent), m_git(git) {}

QList<WorktreeInfo> WorktreeController::listWorktrees() {
    return m_git->listWorktrees();
}

QString WorktreeController::createWorktree(const QString &destPath, const QString &ref,
                                           bool newBranch, const QString &startPoint) {
    if (destPath.trimmed().isEmpty())
        throw GitException("Choose a destination folder for the worktree");
    const QFileInfo dest(destPath);
    if (dest.exists())
        throw GitException("That folder already exists. Choose another location for the worktree.");
    // All git mechanics live in GitService::addWorktree (single source of truth).
    m_git->addWorktree(destPath, ref, newBranch, startPoint);
    return dest.absoluteFilePath();
}

WorktreeGuardState WorktreeController::guardState(const QString &path) {
    const QString target = normalizePath(path);
    if (target.isEmpty())
        return WorktreeGuardState::NotFound;
    // Materialize the list into a named local: `found` points into it, and a
    // range-for over the temporary returned by listWorktrees() would dangle
    // (use-after-free) once the loop ends.
    const QList<WorktreeInfo> all = m_git->listWorktrees();
    const WorktreeInfo *found = nullptr;
    for (const WorktreeInfo &wt : all) {
        if (normalizePath(wt.path) == target) {
            found = &wt;
            break;
        }
    }
    if (!found)
        return WorktreeGuardState::NotFound;
    if (found->locked)
        return WorktreeGuardState::Locked;
    if (GitService::hasUncommittedChanges(found->path))
        return WorktreeGuardState::Dirty;
    if (!found->branch.isEmpty() && branchHasUnpushed(m_git, found->branch))
        return WorktreeGuardState::CleanUnpushed;
    return WorktreeGuardState::Clean;
}

void WorktreeController::teardownWorktree(const QString &path, TeardownMode mode) {
    if (mode == TeardownMode::Cancel)
        return;
    const WorktreeGuardState state = guardState(path);
    if (state == WorktreeGuardState::NotFound)
        throw GitException("That worktree is no longer registered. Refresh the list and try again.");
    if (state == WorktreeGuardState::Locked)
        throw GitException("This worktree is locked. Unlock it before removing it.");

    if (state == WorktreeGuardState::Dirty) {
        if (mode == TeardownMode::Remove)
            throw GitException("This worktree has uncommitted changes. Use Stash & Remove to keep "
                               "them, or Force remove to discard them.");
        if (mode == TeardownMode::StashAndRemove) {
            // Stash inside the worktree's own working directory. A dedicated
            // GitService bound to the worktree keeps the shared service (which
            // points at the main repo) untouched; a local stash needs no creds.
            GitService wtGit(nullptr, nullptr, nullptr);
            wtGit.setRepoPath(path);
            wtGit.stashPush("versionary: stash before worktree removal", {});
        }
    }

    const bool force = (mode == TeardownMode::Force);
    if (!m_git->removeWorktree(path, force))
        throw GitException("Could not remove the worktree. It may still be dirty or locked. "
                           "Refresh and try again, or force-remove it.");
}

void WorktreeController::mergeBack(const QString &sourceBranch, const QString &targetBranch,
                                   bool deleteWorktreeAfter) {
    if (sourceBranch.trimmed().isEmpty())
        throw GitException("Choose the branch to merge back");
    if (targetBranch.trimmed().isEmpty())
        throw GitException("Choose a target branch in the main repository");
    if (sourceBranch == targetBranch)
        throw GitException("The source and target branch are the same; there is nothing to merge");

    // Guard: the main repo must be clean. mergeBack checks out the target and
    // merges into it; uncommitted changes there could be clobbered or block
    // the checkout.
    if (GitService::hasUncommittedChanges(m_git->repoPath()))
        throw GitException("Commit or stash changes in the main repository before merging back.");

    // Delegate to GitService::mergeBranch (checkout target + merge source).
    // On conflict git merge fails and GitService throws, leaving the repo in a
    // conflicted-but-recoverable state for ConflictDialog / mergeContinue.
    m_git->mergeBranch(sourceBranch, targetBranch);

    if (deleteWorktreeAfter) {
        for (const WorktreeInfo &wt : m_git->listWorktrees()) {
            if (wt.branch == sourceBranch) {
                const bool dirty = GitService::hasUncommittedChanges(wt.path);
                teardownWorktree(wt.path,
                                 dirty ? TeardownMode::StashAndRemove : TeardownMode::Remove);
                break;
            }
        }
    }
}
