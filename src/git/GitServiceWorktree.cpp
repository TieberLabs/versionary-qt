#include "GitService.h"

#include <QDir>
#include <QFileInfo>

namespace {
// Absolute, normalized path for comparing worktree locations. `git worktree
// list` reports the registered path; callers may pass equivalent variants.
QString normalizePath(const QString &path) {
    if (path.isEmpty())
        return {};
    return QDir::cleanPath(QFileInfo(path).absoluteFilePath());
}

// Parse `git worktree list --porcelain`. Blocks are separated by blank lines;
// keys: worktree, HEAD, branch, detached, locked, prunable, bare. The value of
// `worktree`/`HEAD`/`branch` may itself contain spaces (paths, refs), so only
// the first space splits key from value.
QList<WorktreeInfo> parseWorktreePorcelain(const QString &output) {
    QList<WorktreeInfo> result;
    WorktreeInfo current;
    bool hasCurrent = false;
    auto flush = [&]() {
        if (hasCurrent) {
            result.append(current);
            current = WorktreeInfo{};
            hasCurrent = false;
        }
    };
    const QStringList lines = output.split(QLatin1Char('\n'));
    for (const QString &raw : lines) {
        const QString line = raw.trimmed();
        if (line.isEmpty()) {
            flush();
            continue;
        }
        const int sp = line.indexOf(QLatin1Char(' '));
        const QString key = sp < 0 ? line : line.left(sp);
        const QString value = sp < 0 ? QString() : line.mid(sp + 1).trimmed();
        if (key == QLatin1String("worktree")) {
            flush();
            current.path = value;
            hasCurrent = true;
            continue;
        }
        if (!hasCurrent)
            continue; // stray key before the first worktree line
        if (key == QLatin1String("HEAD")) {
            current.commit = value;
        } else if (key == QLatin1String("branch")) {
            QString ref = value;
            const QString prefix = QLatin1String("refs/heads/");
            if (ref.startsWith(prefix))
                ref = ref.mid(prefix.length());
            current.branch = ref;
        } else if (key == QLatin1String("detached")) {
            current.branch.clear();
        } else if (key == QLatin1String("locked")) {
            current.locked = true;
        } else if (key == QLatin1String("prunable")) {
            current.prunable = true;
        } else if (key == QLatin1String("bare")) {
            current.bare = true;
        }
    }
    flush();
    return result;
}
} // namespace

QList<WorktreeInfo> GitService::listWorktrees() {
    requireRepo();
    const GitResult r = runOrThrow({"worktree", "list", "--porcelain"});
    return parseWorktreePorcelain(r.stdoutText);
}

void GitService::addWorktree(const QString &path, const QString &ref, bool newBranch,
                             const QString &startPoint) {
    requireRepo();
    if (path.trimmed().isEmpty())
        throw GitException("Choose a destination folder for the worktree");
    QStringList args{"worktree", "add"};
    if (newBranch) {
        if (ref.trimmed().isEmpty())
            throw GitException("Enter a name for the new branch");
        args << "-b" << ref;
        args << path;
        if (!startPoint.trimmed().isEmpty())
            args << startPoint;
    } else {
        args << path;
        args << (ref.trimmed().isEmpty() ? QString("HEAD") : ref);
    }
    runOrThrow(args);
}

bool GitService::removeWorktree(const QString &path, bool force) {
    requireRepo();
    if (path.trimmed().isEmpty())
        return false;
    QStringList args{"worktree", "remove"};
    if (force)
        args << "--force";
    args << path;
    // Deliberately not runOrThrow: a dirty/locked refusal is an expected
    // outcome that WorktreeController turns into a friendly guard message,
    // not an exception.
    const GitResult r = m_git.run(args, m_repo);
    return r.ok();
}

bool GitService::isWorktreeLocked(const QString &path) {
    const QString target = normalizePath(path);
    if (target.isEmpty())
        return false;
    for (const WorktreeInfo &wt : listWorktrees()) {
        if (normalizePath(wt.path) == target)
            return wt.locked;
    }
    return false;
}

void GitService::unlockWorktree(const QString &path) {
    requireRepo();
    if (path.trimmed().isEmpty())
        throw GitException("No worktree selected");
    runOrThrow({"worktree", "unlock", path});
}
