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
        args << "-b" << ref << (startPoint.isEmpty() ? "HEAD" : startPoint);
    else
        args << path << ref;
    if (!newBranch)
        args.insert(2, path); // insert path after "add"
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
    QString gitDir = repoPath.isEmpty() ? git.resolveGitDir(worktreePath) : repoPath;
    const GitResult r = git.run({"status", "--porcelain", "--untracked-files=no"}, gitDir);
    if (!r.ok())
        return false; // Conservative: assume clean if git fails
    return !r.stdoutText.trimmed().isEmpty();
}

void getAheadBehind(const QString &worktreePath, const QString &branch, int &ahead, int &behind, QString &upstream) {
    GitRunner git;
    const QString gitDir = git.resolveGitDir(worktreePath);
    ahead = 0;
    behind = 0;
    upstream.clear();

    if (branch.isEmpty())
        return; // Detached HEAD

    // Get upstream branch
    const GitResult up = git.run({"rev-parse", "--abbrev-ref", "--symbolic-full-name", branch + "@{u}"}, gitDir);
    if (up.ok() && !up.stdoutText.trimmed().isEmpty()) {
        upstream = up.stdoutText.trimmed();
    }

    if (upstream.isEmpty())
        return;

    // Get ahead/behind counts
    const GitResult ab = git.run({"rev-list", "--left-right", "--count", branch + "..." + upstream}, gitDir);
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