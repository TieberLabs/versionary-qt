#pragma once

#include "git/RebaseSequence.h"
#include "models/GitTypes.h"

#include <QDialog>
#include <QHash>
#include <QList>
#include <QString>

class QComboBox;
class QLabel;
class QListWidget;
class QPushButton;
class TodoListWidget;

// Interactive rebase todo editor built on RebaseSequence.
//
// commits must be in chronological order (oldest first), matching git rebase
// -i; the History widget reverses its newest-first selection before calling.
// The dialog owns the canonical todo order and lets the user change actions,
// reorder (drag or move buttons) and edit reword messages. The rebase base is
// the parent of the oldest selected commit and stays fixed when rows are
// reordered or the oldest commit is dropped.
class InteractiveRebaseDialog : public QDialog {
    Q_OBJECT
public:
    // fullMessages: optional oid -> full commit message (subject + body), used
    // to prefill reword edits so untouched rewords keep their original body.
    explicit InteractiveRebaseDialog(const QList<CommitInfo> &commits,
                                     const QHash<QString, QString> &fullMessages = {},
                                     QWidget *parent = nullptr);

    // Final todo list, oldest first. Empty when the dialog was rejected.
    Rebase::TodoList todoList() const { return m_entries; }

    // Base commit (parent of the oldest selected commit) for `git rebase -i`.
    QString baseCommit() const { return m_base; }

    bool isValid() const;

    // Set the new full message for a reword row (also used by the edit button).
    void setRewordMessage(int row, const QString &newMessage);

    void accept() override;

private slots:
    void editCurrentMessage();

private:
    void rebuildRows();
    void syncEntriesFromRows();
    void updateStatus();
    void moveCurrent(int direction);
    void dropCurrent();
    void resetEntries();

    QList<CommitInfo> m_commits;               // oldest first
    QHash<QString, CommitInfo> m_commitsByOid;
    QHash<QString, QString> m_fullMessages;
    Rebase::TodoList m_entries;                // canonical todo, oldest first
    QString m_base;

    TodoListWidget *m_list = nullptr;
    QLabel *m_summary = nullptr;
    QLabel *m_warning = nullptr;
    QLabel *m_error = nullptr;
    QPushButton *m_upBtn = nullptr;
    QPushButton *m_downBtn = nullptr;
    QPushButton *m_dropBtn = nullptr;
    QPushButton *m_messageBtn = nullptr;
    QPushButton *m_resetBtn = nullptr;
    QPushButton *m_rebaseBtn = nullptr;
};