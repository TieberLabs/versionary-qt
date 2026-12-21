#pragma once

#include "models/GitTypes.h"

#include <QString>

// Base ref for the "Add Branch" dialog and GitService::addBranch().
//
// The context menu passes the selected branch; callers without a selection
// (the toolbar button) pass an empty string and fall back to HEAD. When HEAD
// is detached there is no branch name, so the literal "HEAD" is used — valid
// as a git start point and keeps the dialog from showing an empty base.
inline QString branchBaseForDialog(const QString &baseRef, const HeadState &head) {
    if (!baseRef.isEmpty())
        return baseRef;
    return head.branch.isEmpty() ? QStringLiteral("HEAD") : head.branch;
}