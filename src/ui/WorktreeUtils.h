#pragma once

#include "models/GitTypes.h"
#include <QList>
#include <QString>

namespace WorktreeUtils {

// Parse `git worktree list --porcelain` output into WorktreeInfo list
QList<WorktreeInfo> parseWorktreeList(const QString &output);

// Build the `git worktree add` command arguments
QStringList buildAddArgs(const QString &path, const QString &ref, bool newBranch, const QString &startPoint);

// Build the `git worktree remove` command arguments
QStringList buildRemoveArgs(const QString &path, bool force);

// Check if a worktree has uncommitted changes (dirty)
bool isWorktreeDirty(const QString &worktreePath, const QString &repoPath = QString());

// Get ahead/behind counts for a worktree's branch vs its upstream
void getAheadBehind(const QString &worktreePath, const QString &branch, int &ahead, int &behind, QString &upstream);

// Get the main repository path from a worktree path
QString getMainRepoPath(const QString &worktreePath);

} // namespace WorktreeUtils