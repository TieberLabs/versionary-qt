#pragma once

#include "models/GitTypes.h"
#include <QAbstractListModel>
#include <QList>

class GitService;

class WorktreeModel : public QAbstractListModel {
    Q_OBJECT
public:
    enum Roles {
        PathRole = Qt::UserRole + 1,
        BranchRole,
        CommitRole,
        IsMainRole,
        DirtyRole,
        AheadRole,
        BehindRole,
        UpstreamRole,
        MergingRole,
        RebasingRole,
        LockedRole,
        PrunableRole,
        DetachedOidRole,
        DisplayNameRole
    };

    explicit WorktreeModel(QObject *parent = nullptr);
    ~WorktreeModel() override = default;

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
    QHash<int, QByteArray> roleNames() const override;

    void setWorktrees(const QList<WorktreeInfo> &worktrees);
    void clear();
    QList<WorktreeInfo> worktrees() const { return m_worktrees; }

    // Update status fields from RepositoryEntry data
    void updateStatus(int row, const QVariantMap &status);

signals:
    void worktreesChanged();

private:
    QList<WorktreeInfo> m_worktrees;
};