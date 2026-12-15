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
    const QVariantMap st = index.row() < m_status.size() ? m_status.at(index.row()) : QVariantMap();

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
        return st.value("dirty", false).toBool();
    case AheadRole:
        return st.value("ahead", 0).toInt();
    case BehindRole:
        return st.value("behind", 0).toInt();
    case UpstreamRole:
        return st.value("upstream").toString();
    case MergingRole:
        return st.value("merging", false).toBool();
    case RebasingRole:
        return st.value("rebasing", false).toBool();
    case LockedRole:
        return w.locked;
    case PrunableRole:
        return w.prunable;
    case DetachedOidRole:
        if (st.contains("detachedOid"))
            return st.value("detachedOid").toString();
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
    m_status = QVector<QVariantMap>(worktrees.size());
    endResetModel();
    emit worktreesChanged();
}

void WorktreeModel::clear() {
    beginResetModel();
    m_worktrees.clear();
    m_status.clear();
    endResetModel();
    emit worktreesChanged();
}

void WorktreeModel::updateStatus(int row, const QVariantMap &status) {
    if (row < 0 || row >= m_worktrees.size())
        return;

    QModelIndex idx = index(row, 0);
    QVariantMap &stored = m_status[row];
    QVector<int> roles;
    if (status.contains("dirty")) {
        stored["dirty"] = status.value("dirty");
        roles << DirtyRole;
    }
    if (status.contains("ahead")) {
        stored["ahead"] = status.value("ahead");
        roles << AheadRole;
    }
    if (status.contains("behind")) {
        stored["behind"] = status.value("behind");
        roles << BehindRole;
    }
    if (status.contains("upstream")) {
        stored["upstream"] = status.value("upstream");
        roles << UpstreamRole;
    }
    if (status.contains("merging")) {
        stored["merging"] = status.value("merging");
        roles << MergingRole;
    }
    if (status.contains("rebasing")) {
        stored["rebasing"] = status.value("rebasing");
        roles << RebasingRole;
    }
    if (status.contains("detachedOid")) {
        stored["detachedOid"] = status.value("detachedOid");
        roles << DetachedOidRole;
    }
    if (!roles.isEmpty())
        emit dataChanged(idx, idx, roles);
}