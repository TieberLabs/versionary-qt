#include "WorktreeModel.h"
#include <QFileInfo>

WorktreeModel::WorktreeModel(QObject *parent)
    : QAbstractListModel(parent) {}

int WorktreeModel::rowCount(const QModelIndex &parent) const {
    return parent.isValid() ? 0 : m_worktrees.size();
}

QVariant WorktreeModel::data(const QModelIndex &index, int role) const {
    if (!index.isValid() || index.row() < 0 || index.row() >= m_worktrees.size())
        return QVariant();

    const WorktreeInfo &w = m_worktrees.at(index.row());

    switch (role) {
    case PathRole:
        return w.path;
    case BranchRole:
        return w.branch;
    case CommitRole:
        return w.commit;
    case IsMainRole:
        // The first worktree is typically the main repo
        return index.row() == 0;
    case DirtyRole:
        return w.bare; // placeholder - updated via updateStatus
    case AheadRole:
        return 0; // placeholder
    case BehindRole:
        return 0; // placeholder
    case UpstreamRole:
        return QString(); // placeholder
    case MergingRole:
        return false; // placeholder
    case RebasingRole:
        return false; // placeholder
    case LockedRole:
        return w.locked;
    case PrunableRole:
        return w.prunable;
    case DetachedOidRole:
        return w.branch.isEmpty() ? w.commit : QString();
    case DisplayNameRole: {
        QFileInfo fi(w.path);
        QString name = fi.fileName();
        if (!w.branch.isEmpty())
            name += " [" + w.branch + "]";
        else if (!w.commit.isEmpty())
            name += " @" + w.commit;
        return name;
    }
    case Qt::DisplayRole:
        return data(index, DisplayNameRole);
    default:
        return QVariant();
    }
}

QHash<int, QByteArray> WorktreeModel::roleNames() const {
    return {
        {PathRole, "path"},
        {BranchRole, "branch"},
        {CommitRole, "commit"},
        {IsMainRole, "isMain"},
        {DirtyRole, "dirty"},
        {AheadRole, "ahead"},
        {BehindRole, "behind"},
        {UpstreamRole, "upstream"},
        {MergingRole, "merging"},
        {RebasingRole, "rebasing"},
        {LockedRole, "locked"},
        {PrunableRole, "prunable"},
        {DetachedOidRole, "detachedOid"},
        {DisplayNameRole, "displayName"}
    };
}

void WorktreeModel::setWorktrees(const QList<WorktreeInfo> &worktrees) {
    beginResetModel();
    m_worktrees = worktrees;
    endResetModel();
    emit worktreesChanged();
}

void WorktreeModel::clear() {
    beginResetModel();
    m_worktrees.clear();
    endResetModel();
    emit worktreesChanged();
}

void WorktreeModel::updateStatus(int row, const QVariantMap &status) {
    if (row < 0 || row >= m_worktrees.size())
        return;

    QModelIndex idx = index(row, 0);
    QVector<int> roles;
    if (status.contains("dirty")) {
        roles << DirtyRole;
    }
    if (status.contains("ahead")) {
        roles << AheadRole;
    }
    if (status.contains("behind")) {
        roles << BehindRole;
    }
    if (status.contains("upstream")) {
        roles << UpstreamRole;
    }
    if (status.contains("merging")) {
        roles << MergingRole;
    }
    if (status.contains("rebasing")) {
        roles << RebasingRole;
    }
    if (!roles.isEmpty())
        emit dataChanged(idx, idx, roles);
}