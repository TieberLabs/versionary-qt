#include "WorktreeTreeView.h"
#include "WorktreeModel.h"
#include <QAction>
#include <QContextMenuEvent>
#include <QHeaderView>
#include <QMenu>
#include <QMouseEvent>

WorktreeTreeView::WorktreeTreeView(QWidget *parent)
    : QTreeView(parent) {
    setHeaderHidden(true);
    setUniformRowHeights(true);
    setContextMenuPolicy(Qt::CustomContextMenu);
    setSelectionMode(SingleSelection);
    setSelectionBehavior(SelectRows);
    connect(this, &QTreeView::customContextMenuRequested, this, [this](const QPoint &pos) {
        QModelIndex idx = indexAt(pos);
        if (!idx.isValid())
            return;

        QMenu menu(this);
        const QString path = idx.data(WorktreeModel::PathRole).toString();
        const bool isMain = idx.data(WorktreeModel::IsMainRole).toBool();
        const bool locked = idx.data(WorktreeModel::LockedRole).toBool();
        const bool prunable = idx.data(WorktreeModel::PrunableRole).toBool();

        if (isMain) {
            QAction *create = menu.addAction("Create Worktree…");
            connect(create, &QAction::triggered, this, &WorktreeTreeView::createWorktreeRequested);
        } else {
            QAction *open = menu.addAction("Open in New Window");
            connect(open, &QAction::triggered, this, [this, path] {
                emit openWorktreeRequested(path);
            });
            menu.addSeparator();
            QAction *mergeBack = menu.addAction("Merge Back…");
            connect(mergeBack, &QAction::triggered, this, [this, path] {
                emit mergeBackRequested(path);
            });
            QAction *remove = menu.addAction("Remove Worktree…");
            connect(remove, &QAction::triggered, this, [this, path] {
                emit removeWorktreeRequested(path);
            });
            menu.addSeparator();
            if (locked) {
                QAction *unlock = menu.addAction("Unlock");
                connect(unlock, &QAction::triggered, this, [this, path] {
                    emit unlockWorktreeRequested(path);
                });
            } else {
                QAction *lock = menu.addAction("Lock");
                connect(lock, &QAction::triggered, this, [this, path] {
                    emit lockWorktreeRequested(path);
                });
            }
            if (prunable) {
                menu.addSeparator();
                QAction *prune = menu.addAction("Prune");
                connect(prune, &QAction::triggered, this, [this, path] {
                    emit removeWorktreeRequested(path); // Prune = force remove
                });
            }
        }
        menu.exec(viewport()->mapToGlobal(pos));
    });
}

void WorktreeTreeView::setModel(WorktreeModel *model) {
    m_worktreeModel = model;
    QTreeView::setModel(model);
    // Stretch the single column
    header()->setSectionResizeMode(QHeaderView::Stretch);
}

void WorktreeTreeView::mouseDoubleClickEvent(QMouseEvent *event) {
    QModelIndex idx = indexAt(event->pos());
    if (idx.isValid() && !idx.data(WorktreeModel::IsMainRole).toBool()) {
        const QString path = idx.data(WorktreeModel::PathRole).toString();
        emit openWorktreeRequested(path);
    }
    QTreeView::mouseDoubleClickEvent(event);
}