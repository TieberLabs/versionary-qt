#pragma once

#include <QString>
#include <QVector>

struct RepositoryEntry {
    QString name;
    QString path;
    QString branch;
    int group = 0;
    // Worktree status fields
    bool isMain = true;           // true for main repo, false for worktree
    bool dirty = false;           // uncommitted changes
    int ahead = 0;                // commits ahead of upstream
    int behind = 0;               // commits behind upstream
    QString upstream;             // upstream branch name (e.g., "origin/main")
    bool merging = false;         // merge in progress
    bool rebasing = false;        // rebase in progress
    QString detachedOid;          // short OID for detached HEAD
};

class RepositoryStore {
public:
    static QVector<RepositoryEntry> load();
    static void save(const QVector<RepositoryEntry> &repos);
    static QString displayName(const QString &path, const QString &storedName);
};
