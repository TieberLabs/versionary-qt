#pragma once

#include <QTreeView>
#include <QMenu>

class WorktreeModel;

class WorktreeTreeView : public QTreeView {
    Q_OBJECT
public:
    explicit WorktreeTreeView(QWidget *parent = nullptr);
    ~WorktreeTreeView() override = default;

    void setModel(WorktreeModel *model);

signals:
    void createWorktreeRequested();
    void removeWorktreeRequested(const QString &path);
    void mergeBackRequested(const QString &path);
    void openWorktreeRequested(const QString &path);
    void lockWorktreeRequested(const QString &path);
    void unlockWorktreeRequested(const QString &path);

protected:
    void mouseDoubleClickEvent(QMouseEvent *event) override;

private:
    WorktreeModel *m_worktreeModel = nullptr;
};