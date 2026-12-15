#include "WorktreeUtils.h"
#include "core/GitRunner.h"
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>

namespace WorktreeUtils {

QList<WorktreeInfo> parseWorktreeList(const QString &output) {
    QList<WorktreeInfo> out;
    WorktreeInfo current;
    bool inEntry = false;

    for (const QString &line : output.split('\n')) {
        if (line.isEmpty()) {
            if (inEntry && !current.path.isEmpty()) {
                out << current;
                current = WorktreeInfo{};
                inEntry = false;
            }
            continue;
        }
        inEntry = true;

        if (line.startsWith("worktree ")) {
            current.path = line.mid(9).trimmed();
        } else if (line.startsWith("HEAD ")) {
            current.commit = line.mid(5).trimmed().left(7);
        } else if (line.startsWith("branch ")) {
            current.branch = line.mid(7).trimmed();
            if (current.branch.startsWith("refs/heads/"))
                current.branch = current.branch.mid(11);
        } else if (line == "bare") {
            current.bare = true;
        } else if (line == "locked") {
            current.locked = true;
        } else if (line == "prunable") {
            current.prunable = true;
        }
    }
    // Don't forget the last entry
    if (inEntry && !current.path.isEmpty())
        out << current;

    return out;
}

QStringList buildAddArgs(const QString &path, const QString &ref, bool newBranch, const QString &startPoint) {
    QStringList args = {"worktree", "add"};
    if (newBranch)
        // No path argument: git then creates a directory named after the
        // branch in the current working directory (valid git syntax).
        args << "-b" << ref << (startPoint.isEmpty() ? "HEAD" : startPoint);
    else
        args << path << ref;
    return args;
}

QStringList buildRemoveArgs(const QString &path, bool force) {
    QStringList args = {"worktree", "remove"};
    if (force)
        args << "--force";
    args << path;
    return args;
}

bool isWorktreeDirty(const QString &worktreePath, const QString &repoPath) {
    GitRunner git;
    // `git status` must run inside the worktree's WORKING directory: run from
    // the gitdir (what resolveGitDir returns for a linked worktree) it fails
    // with "must be run in a work tree", which would make everything look
    // clean. Untracked files count too — `git worktree remove` refuses them,
    // so the guard must see them.
    const QString cwd = repoPath.isEmpty() ? worktreePath : repoPath;
    const GitResult r = git.run({"status", "--porcelain"}, cwd);
    if (!r.ok())
        return false; // Conservative: assume clean if git fails
    return !r.stdoutText.trimmed().isEmpty();
}

void getAheadBehind(const QString &worktreePath, const QString &branch, int &ahead, int &behind, QString &upstream) {
    GitRunner git;
    // Run from the worktree's working directory (valid for repo-level ops).
    const QString cwd = worktreePath;
    ahead = 0;
    behind = 0;
    upstream.clear();

    if (branch.isEmpty())
        return; // Detached HEAD

    // Get upstream branch
    const GitResult up = git.run({"rev-parse", "--abbrev-ref", "--symbolic-full-name", branch + "@{u}"}, cwd);
    if (up.ok() && !up.stdoutText.trimmed().isEmpty()) {
        upstream = up.stdoutText.trimmed();
    }

    if (upstream.isEmpty())
        return;

    // Get ahead/behind counts
    const GitResult ab = git.run({"rev-list", "--left-right", "--count", branch + "..." + upstream}, cwd);
    if (!ab.ok())
        return;

    const QStringList parts = ab.stdoutText.trimmed().split('\t');
    if (parts.size() == 2) {
        ahead = parts[0].toInt();
        behind = parts[1].toInt();
    }
}

QString getMainRepoPath(const QString &worktreePath) {
    GitRunner git;
    const QString gitDir = git.resolveGitDir(worktreePath);
    QFile commondir(gitDir + "/commondir");
    if (commondir.open(QIODevice::ReadOnly | QIODevice::Text)) {
        QString rel = commondir.readAll().trimmed();
        commondir.close();
        if (!rel.isEmpty()) {
            QFileInfo fi(gitDir);
            // commondir is relative to .git/worktrees/<name>/commondir
            // The main repo .git is at the resolved path
            return fi.absolutePath() + "/" + rel;
        }
    }
    return QString();
}

} // namespace WorktreeUtils