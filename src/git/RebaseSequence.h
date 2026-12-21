#pragma once

#include "models/GitTypes.h"

#include <QObject>
#include <QString>
#include <QStringList>
#include <QVector>

namespace Rebase {

// Action types matching git rebase -i commands
enum class Action {
    Pick,
    Reword,
    Edit,
    Squash,
    Fixup,
    Exec,
    Drop,
    Break,
    Label,
    Reset,
    Merge,
    Invalid
};

struct TodoEntry {
    Action action = Action::Invalid;
    QString oid;           // Full commit hash
    QString shortOid;      // Abbreviated hash (7 chars)
    QString message;       // Commit subject (single line, used in the todo format)
    QString rewordMessage; // Full new message for Reword (may contain newlines)
    QString execCommand;   // For 'exec' action
    QString label;         // For 'label'/'reset'/'merge' actions
    int originalIndex = -1; // Original position in the todo list (for tracking moves)

    bool isValid() const {
        if (action == Action::Invalid) return false;
        if (action == Action::Exec) return !execCommand.isEmpty();
        if (action == Action::Label || action == Action::Reset || action == Action::Merge) return !label.isEmpty();
        if (action == Action::Break) return true; // break has no arguments, always valid if action is Break
        return !shortOid.isEmpty(); // Standard commit actions need shortOid (abbreviated hash)
    }
    QString toString() const; // Serialize to git todo format
};

using TodoList = QVector<TodoEntry>;

// Parse a git rebase todo list from text (as written by GIT_SEQUENCE_EDITOR)
TodoList parseTodoList(const QString &text);

// Generate a todo list from a list of commits (all 'pick' by default)
TodoList generateTodoList(const QList<CommitInfo> &commits);

// Convert todo list back to text format for GIT_SEQUENCE_EDITOR
QString todoListToText(const TodoList &list);

// Apply user modifications to a todo list (reorder, change actions, drop)
TodoList applyModifications(const TodoList &original, const TodoList &modified);

// Validate a todo list for semantic correctness
struct ValidationResult {
    bool valid = true;
    QString errorMessage;
    int errorLine = -1;
};
ValidationResult validateTodoList(const TodoList &list);

// Find the base commit for rebase (the commit before the first picked commit)
QString findRebaseBase(const TodoList &list, const QList<CommitInfo> &allCommits);

// Action <-> command string conversion (also used by the GUI todo editor).
Action actionFromString(const QString &str);
QString actionToString(Action action);

} // namespace Rebase

// Qt meta-type registration
Q_DECLARE_METATYPE(Rebase::Action)
Q_DECLARE_METATYPE(Rebase::TodoEntry)
Q_DECLARE_METATYPE(Rebase::TodoList)
