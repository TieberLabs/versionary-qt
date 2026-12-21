#pragma once

#include "core/GitRunner.h"
#include "git/OperationState.h"
#include "git/ProgressParse.h"
#include "git/RebaseSequence.h"
#include "models/GitTypes.h"

#include <QObject>
#include <QSet>
#include <QTemporaryDir>
#include <atomic>
#include <functional>
#include <memory>
#include <stdexcept>

class AuthStore;
class SshStore;
class ApiClient;

// Thrown by GitService on git/network failures. what() carries the message.
class GitException : public std::runtime_error {
public:
    explicit GitException(const QString &message);
    QString qmessage() const { return QString::fromStdString(what()); }
};

// One place for every git operation the UI needs.
// Ports all handlers in main/ipc.ts. All calls are blocking and must run
// off the GUI thread; the UI wraps them with QtConcurrent.
class GitService : public QObject {
    Q_OBJECT
public:
    explicit GitService(AuthStore *auth, SshStore *ssh, ApiClient *api,
                        QObject *parent = nullptr);

    void setRepoPath(const QString &path);
    QString repoPath() const { return m_repo; }

    static QString toplevelOf(const QString &path);
    static QString formatGitError(const GitResult &result);
    static QString normalizeRelPath(const QString &path);
    // Cheap local dirty check for any path (no auth needed).
    static bool hasUncommittedChanges(const QString &path);

    // Branch
    QString currentBranch();
    HeadState headState();
    BranchLists listBranches();
    QMap<QString, int> branchCommitCounts();
    QString aheadBehind(const QString &branch, const QString &remote = "origin");
    void checkoutRef(const QString &ref);
    // Stash all changes (tracked + untracked), check out ref, re-apply.
    // Used when switching branches with a dirty worktree: plain checkout
    // would refuse ("overwritten by checkout"). If re-applying conflicts,
    // the branch is still switched and the stash is kept — the error says so.
    void checkoutWithAutoStash(const QString &ref, const QString &stashMessage = {});
    // True when the current branch tracks an upstream branch.
    // Used to offer "--set-upstream" before pushing instead of parsing
    // (possibly localized) git error text.
    bool currentBranchHasUpstream();
    // `baseRef` is the start point for the new branch (branch, tag, remote
    // ref or commit OID); empty means HEAD. Passing it explicitly is the fix
    // for "New Branch" on a non-checked-out branch forking from HEAD.
    void addBranch(const QString &name, bool checkout, const QString &baseRef = QString());
    void renameBranch(const QString &oldName, const QString &newName, bool renameRemote);
    void deleteBranch(const QString &branch, bool remote, bool deleteRemoteToo = false);
    void mergeBranch(const QString &source, const QString &target);
    void mergeIntoCurrent(const QString &branch);
    void fastForwardBranch(const QString &branch);
    QString pullRequestUrl(const QString &branch);

    // Staging / commit
    QStringList listChanges();
    QStringList listStaged();
    QStringList listUntracked();
    void stageFile(const QString &file);
    void unstageFile(const QString &file);
    void discardFile(const QString &file);
    QString commit(const QString &message);
    void createTag(const QString &name, const QString &oid = {});
    void stageLines(const QString &file, const QSet<int> &selected, const QString &diffText);
    void discardLines(const QString &file, const QSet<int> &selected, const QString &diffText);
    void unstageLines(const QString &file, const QSet<int> &selected, const QString &diffText);

    // History (implemented in GitServiceHistory.cpp)
    QList<CommitInfo> commitLog(int skip, int limit, const QString &ref,
                                const QString &query, bool all);
    // Full commit message (subject + body), used to prefill reword edits.
    QString commitFullMessage(const QString &oid);
    CommitDetails commitDetails(const QString &oid);
    QString commitFileDiff(const QString &oid, const QString &filepath, int context,
                           int perParent = -1, bool ignoreWhitespace = false);
    // Full unified patch comparing two branches tip-to-tip
    // (`git diff base head`: committed changes on either side show up).
    // With includeWorkdir, the checked-out branch's uncommitted tracked
    // changes (`git diff HEAD`) are appended so "my branch" compares as
    // the user sees it — ref diffs alone silently drop them.
    QString compareBranches(const QString &base, const QString &head,
                            bool includeWorkdir = false);
    FileDiff fileDiff(const QString &filepath, const QString &base = "HEAD",
                      const QString &target = "WORKDIR", int context = 3,
                      bool ignoreWhitespace = false);

    // Stash
    void stashPush(const QString &message, const QStringList &files);
    QStringList listStashes();
    void applyStash(const QString &ref);
    void popStash(const QString &ref);
    void dropStash(const QString &ref);
    // Restore a single file from a stash into the working tree.
    void applyStashFile(const QString &ref, const QString &file);
    void renameStash(const QString &ref, const QString &newMessage);
    void clearStashes();

    // Transport
    using ProgressCallback = std::function<void(const GitProgress &)>;
    void fetch(ProgressCallback progress = {},
               std::shared_ptr<std::atomic_bool> cancel = {});
    void push(bool setUpstream, ProgressCallback progress = {},
              std::shared_ptr<std::atomic_bool> cancel = {});
    void pull(ProgressCallback progress = {},
              std::shared_ptr<std::atomic_bool> cancel = {});
    QString cloneRepo(const QString &url, const QString &destBase, const QString &accountKey,
                      ProgressCallback progress = {},
                      std::shared_ptr<std::atomic_bool> cancel = {});

    // Submodules
    QStringList listSubmodules();
    bool hasSubmodules() const;
    // Returns false when the submodule worktree is dirty (reset refused).
    bool resetSubmodule(const QString &relPath);

    // --- History editing / conflict flows (GitServiceAdvanced.cpp) -------
    OperationState operationState();
    QStringList conflictedFiles();
    void checkoutOurs(const QString &file);
    void checkoutTheirs(const QString &file);
    void markResolved(const QString &file);
    void mergeAbort();
    void mergeContinue();
    void amend(const QString &message);
    void undoLastCommit();
    void cherryPick(const QString &oid);
    void cherryPickAbort();
    void cherryPickContinue();
    void revertCommit(const QString &oid);
    void rebaseOnto(const QString &upstream);
    void rebaseAbort();
    void rebaseContinue();
    void rebaseSkip();
    // Interactive rebase: drive `git rebase -i` via GIT_SEQUENCE_EDITOR.
    // A conflicted rebase stops mid-todo; rebaseContinue()/rebaseSkip() then
    // keep applying the remaining entries, so the prepared reword messages
    // survive until the rebase finishes or is aborted.
    // `progress` (optional) reports terminal phases. `git rebase` emits no
    // per-commit progress, so there are no intermediate percentages:
    // "stopped" fires when the rebase halts mid-todo (a conflict — resolve via
    // conflictedFiles()/ConflictDialog, then rebaseContinue()), and
    // "completed" (100%) fires when the whole todo replays in one pass.
    void rebaseInteractive(const QString &upstream, const Rebase::TodoList &todoList,
                           ProgressCallback progress = {});
    QString stashDiff(const QString &ref);
    QList<CommitInfo> fileLog(const QString &path, int limit = 100);
    QList<BlameLine> blame(const QString &path, const QString &rev = "HEAD");

    // Auth test helper (auth:test)
    void testRemoteAccess(const QString &host, const QString &account);

private:
    struct TransportPlan;
    TransportPlan resolvePlan(bool preferOAuth = false);
    QStringList prefixed(const TransportPlan &plan) const;
    GitResult runNetworkAction(const QString &action, const QStringList &opArgs,
                               TransportPlan &plan, const ProgressCallback &progress,
                               const std::shared_ptr<std::atomic_bool> &cancel);
    GitResult runOrThrow(const QStringList &args, const QProcessEnvironment &env,
                         const QByteArray &input = {}, bool allowEditors = false);
    GitResult runOrThrow(const QStringList &args);
    GitResult runWithInput(const QStringList &args, const QByteArray &input);
    void requireRepo() const;
    std::pair<QString, QString> credentialsFor(const QString &host);

    QString m_repo;
    GitRunner m_git;
    AuthStore *m_auth = nullptr;
    SshStore *m_ssh = nullptr;
    ApiClient *m_api = nullptr;

    // Reword-editor assets for an in-progress interactive rebase: the helper
    // script, the prepared msg_N files, and a `plan` file that maps each
    // expected GIT_EDITOR invocation to an action (copy a prepared message or
    // keep git's). git re-invokes GIT_EDITOR for the resolved commit after a
    // conflict stop and for every pending reword/squash entry when the rebase
    // is resumed with --continue/--skip, so these must outlive the
    // rebaseInteractive() call. Cleared when the rebase finishes, is aborted,
    // or the selected repo changes.
    std::unique_ptr<QTemporaryDir> m_rebaseEditorDir;
    QString m_rebaseEditorRepo;
    Rebase::TodoList m_rebaseTodo; // todo of the live rebase (plan building)
    QString rebaseEditorScriptPath() const; // empty when no assets are live
    void clearRebaseEditor();
    void writeRebaseEditorPlan(const QStringList &instructions);
    void prepareRebaseEditorResume(bool skipStopped);
};
