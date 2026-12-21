#include "RebaseSequence.h"

#include <QRegularExpression>
#include <QStringList>

namespace Rebase {

Action actionFromString(const QString &str) {
    const QString s = str.toLower();
    if (s == "p" || s == "pick") return Action::Pick;
    if (s == "r" || s == "reword") return Action::Reword;
    if (s == "e" || s == "edit") return Action::Edit;
    if (s == "s" || s == "squash") return Action::Squash;
    if (s == "f" || s == "fixup") return Action::Fixup;
    if (s == "x" || s == "exec") return Action::Exec;
    if (s == "d" || s == "drop") return Action::Drop;
    if (s == "b" || s == "break") return Action::Break;
    if (s == "l" || s == "label") return Action::Label;
    if (s == "t" || s == "reset") return Action::Reset;
    if (s == "m" || s == "merge") return Action::Merge;
    return Action::Invalid;
}

QString actionToString(Action action) {
    switch (action) {
    case Action::Pick:    return "pick";
    case Action::Reword:  return "reword";
    case Action::Edit:    return "edit";
    case Action::Squash:  return "squash";
    case Action::Fixup:   return "fixup";
    case Action::Exec:    return "exec";
    case Action::Drop:    return "drop";
    case Action::Break:   return "break";
    case Action::Label:   return "label";
    case Action::Reset:   return "reset";
    case Action::Merge:   return "merge";
    default:              return "";
    }
}

QString TodoEntry::toString() const {
    if (!isValid()) return QString();

    const QString act = actionToString(action);
    if (act.isEmpty()) return QString();

    if (action == Action::Exec) {
        return QString("%1 %2").arg(act, execCommand);
    }
    if (action == Action::Label || action == Action::Reset || action == Action::Merge) {
        return QString("%1 %2").arg(act, label);
    }
    if (action == Action::Break) {
        return act; // Just "break" with no arguments
    }

    // Standard commit actions: pick/reword/edit/squash/fixup/drop <oid> <message>
    return QString("%1 %2 %3").arg(act, shortOid, message);
}

TodoList parseTodoList(const QString &text) {
    TodoList result;
    const QStringList lines = text.split('\n', Qt::SkipEmptyParts);

    for (int i = 0; i < lines.size(); ++i) {
        const QString line = lines[i].trimmed();

        // Skip comments
        if (line.startsWith('#')) continue;

        TodoEntry entry;
        entry.originalIndex = i;

        // Parse: <action> <oid> [<message>] or <action> <arg> for exec/label/reset/merge
        // or just <action> for break
        const QStringList parts = line.split(' ', Qt::SkipEmptyParts);
        if (parts.isEmpty()) continue;

        entry.action = actionFromString(parts[0]);
        if (entry.action == Action::Invalid) continue;

        // Break action has no arguments
        if (entry.action == Action::Break) {
            // nothing to parse
        } else if (parts.size() < 2) {
            // All other actions need at least one argument
            continue;
        } else if (entry.action == Action::Exec) {
            // exec <command> - everything after "exec " is the command
            const int pos = line.indexOf(' ', 4); // after "exec"
            if (pos >= 0) {
                entry.execCommand = line.mid(pos + 1).trimmed();
            }
        } else if (entry.action == Action::Break) {
            // break has no arguments
        } else if (entry.action == Action::Label || entry.action == Action::Reset || entry.action == Action::Merge) {
            // merge [-C|-c <commit>] <label> — skip the optional commit
            // argument so the label is the last token.
            if (entry.action == Action::Merge && parts.size() >= 4
                && (parts[1] == "-C" || parts[1] == "-c"))
                entry.label = parts[3];
            else
                entry.label = parts[1];
        } else {
            // Standard commit actions
            entry.oid = parts[1];
            entry.shortOid = entry.oid.left(7);

            if (parts.size() >= 3) {
                // Reconstruct message (may contain spaces)
                entry.message = line.mid(line.indexOf(entry.oid) + entry.oid.length()).trimmed();
            }
        }

        result.append(entry);
    }

    return result;
}

TodoList generateTodoList(const QList<CommitInfo> &commits) {
    TodoList result;
    result.reserve(commits.size());

    // git rebase -i lists commits oldest-first, which is also the order
    // callers should pass them in (the dialog reverses the newest-first
    // History selection before calling). Reversing here would double-reverse
    // that order.
    for (int i = 0; i < commits.size(); ++i) {
        const CommitInfo &c = commits[i];
        TodoEntry entry;
        entry.action = Action::Pick;
        entry.oid = c.oid;
        entry.shortOid = c.shortOid();
        entry.message = c.message;
        entry.originalIndex = i;
        result.append(entry);
    }

    return result;
}

QString todoListToText(const TodoList &list) {
    QStringList lines;
    lines.reserve(list.size());

    for (const TodoEntry &entry : list) {
        if (entry.isValid()) {
            lines << entry.toString();
        }
    }

    // Add the standard git comment header
    QStringList header;
    header << "# This is a combination of commits.";
    header << "# Commands:";
    header << "# p, pick <commit> = use commit";
    header << "# r, reword <commit> = use commit, but edit the commit message";
    header << "# e, edit <commit> = use commit, but stop for amending";
    header << "# s, squash <commit> = use commit, but meld into previous commit";
    header << "# f, fixup <commit> = like \"squash\", but discard this commit's log message";
    header << "# x, exec <command> = run command (the rest of the line) using shell";
    header << "# b, break = stop here (continue rebase later with 'git rebase --continue')";
    header << "# d, drop <commit> = remove commit";
    header << "# l, label <label> = label current HEAD with a name";
    header << "# t, reset <label> = reset HEAD to a label";
    header << "# m, merge [-C <commit> | -c <commit>] <label> [# <oneline>]";
    header << "#       . create a merge commit using the original merge commit's";
    header << "#       . message (or the oneline, if no original merge commit was";
    header << "#       . specified). Use -c <commit> to reword the commit message.";
    header << "#";
    header << "# These lines can be re-ordered; they are executed from top to bottom.";
    header << "#";
    header << "# If you remove a line here THAT COMMIT WILL BE LOST.";
    header << "# However, if you remove everything, the rebase will be aborted.";

    // Prepend header comments
    lines.prepend(""); // blank line before header
    for (int i = header.size() - 1; i >= 0; --i) {
        lines.prepend(header[i]);
    }

    return lines.join('\n') + '\n';
}

TodoList applyModifications(const TodoList &original, const TodoList &modified) {
    // The modified list represents the user's final state after editing
    // We just need to validate and return it, preserving originalIndex for tracking
    TodoList result = modified;

    // Ensure originalIndex is preserved for entries that weren't dropped
    // (entries in modified that match original by oid keep their originalIndex)
    for (TodoEntry &modEntry : result) {
        if (modEntry.originalIndex >= 0) continue; // Already set (e.g., from parsing)

        // Try to find matching entry in original
        for (const TodoEntry &origEntry : original) {
            if (origEntry.oid == modEntry.oid && origEntry.action != Action::Drop) {
                modEntry.originalIndex = origEntry.originalIndex;
                break;
            }
        }
    }

    return result;
}

ValidationResult validateTodoList(const TodoList &list) {
    ValidationResult result;
    result.valid = true;

    if (list.isEmpty()) {
        result.valid = false;
        result.errorMessage = "Todo list is empty (no commits selected)";
        return result;
    }

    bool hasPick = false;
    Action combinableBefore = Action::Invalid; // last non-drop commit action
    for (int i = 0; i < list.size(); ++i) {
        const TodoEntry &entry = list[i];

        if (!entry.isValid()) {
            result.valid = false;
            result.errorMessage = QString("Invalid entry at line %1").arg(i + 1);
            result.errorLine = i;
            return result;
        }

        if (entry.action == Action::Drop)
            continue;

        // Squash/fixup combine into the preceding commit; drops in between
        // are fine (git replays the commit onto the last non-dropped one),
        // but a squash with nothing before it is rejected by git too.
        if (entry.action == Action::Squash || entry.action == Action::Fixup) {
            if (combinableBefore == Action::Invalid) {
                result.valid = false;
                result.errorMessage = (i == 0)
                    ? QString("First commit cannot be '%1' (line %2)")
                          .arg(actionToString(entry.action))
                          .arg(i + 1)
                    : QString("'%1' at line %2 must follow a pick/reword/edit/squash/fixup")
                          .arg(actionToString(entry.action))
                          .arg(i + 1);
                result.errorLine = i;
                return result;
            }
            continue; // the commit being folded away is not itself a pick
        }

        if (entry.action == Action::Exec || entry.action == Action::Break ||
            entry.action == Action::Label || entry.action == Action::Reset ||
            entry.action == Action::Merge)
            continue;

        hasPick = true;
        combinableBefore = entry.action;
    }

    if (!hasPick) {
        result.valid = false;
        result.errorMessage = "No commits to apply (all dropped)";
        return result;
    }

    return result;
}

QString findRebaseBase(const TodoList &list, const QList<CommitInfo> &allCommits) {
    // Find the first non-dropped commit in the todo list
    for (const TodoEntry &entry : list) {
        if (entry.action != Action::Drop && entry.action != Action::Exec &&
            entry.action != Action::Break && entry.action != Action::Label &&
            entry.action != Action::Reset && entry.action != Action::Merge) {

            // Find this commit in allCommits and return its parent
            for (const CommitInfo &commit : allCommits) {
                if (commit.oid == entry.oid) {
                    // Return the first parent (for merge commits, this is the first parent)
                    return commit.parents.isEmpty() ? QString() : commit.parents.first();
                }
            }
        }
    }
    return QString();
}

} // namespace Rebase
