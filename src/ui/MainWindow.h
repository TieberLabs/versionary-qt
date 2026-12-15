#pragma once

#include <QDateTime>
#include <QMainWindow>
#include <QString>
#include <QStringList>

#include "MergeBackDialog.h"

class ActionToolBar;
class ApiClient;
class AuthStore;
class GitService;
class HistoryWidget;
class IdentityStore;
class OAuthClient;
class QCloseEvent;
class QLabel;
class QSettings;
class QSplitter;
class QTabWidget;
class RepoHeaderWidget;
class RepoManager;
class RepoTabBar;
class SourceTreeWidget;
class SshStore;
class StagingWidget;
class ThemeManager;
class WorktreeCreateDialog;
class WorktreeModel;
class WorktreeTreeView;

// Main window: toolbar, repo tabs, source tree + changes/history splitter.
// Wires every panel to GitService through background tasks and owns the
// application services (auth, ssh, api, theme, repos).
struct FetchAllResult {
    QStringList errors;
    bool cancelled = false;
    int done = 0;
};

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow() override;

    bool isBusy() const { return m_busyCount > 0; }

    // Ko-fi support link, mirroring the badge in the old client.
    static QString supportUrl();

    // Pure helpers (unit-tested): "behind\tahead" → "↑n ↓m" / "✓ in sync".
    static QString formatAheadBehind(int ahead, int behind);
    static QString parseAheadBehindResult(const QString &result);
    static QString formatFetchTime(const QDateTime &time);
    static bool shouldShowEmptyState(int repoCount);
    static QString formatFetchAllSummary(const QStringList &errors, int total);
    static QStringList layoutSettingKeys();
    static void saveSplitterState(QSettings &settings, const QString &key, QSplitter *splitter);
    static void restoreSplitterState(QSettings &settings, const QString &key,
                                     QSplitter *splitter);

private slots:
    void onRepoSelected(int index);
    void openRepository();
    void openQuickOpen();
    void doFetch();
    void doFetchAll();
    void setupMenuBar();
    void showAbout();
    void doPull();
    void doPush();
    void pushPlain();
    void pushWithUpstream();
    void openStashDialog();
    void openBranchDialog();
    void openCloneDialog();
    void openSettings();
    void openSupportLink();
    void showStatus(const QString &message, bool error);
    void showOpError(const QString &title, const QString &message);
    void setBusy(bool busy);
    void watchBusyTimeout();
    void refreshAfterBranchChange();
    void onApplicationStateChanged(Qt::ApplicationState state);
    // Worktree slots
    void openWorktreePanel();
    void refreshWorktreePanel();
    void refreshWorktreeStatus(int row, const QString &worktreePath);
    void onCreateWorktree();
    void createWorktree(const QString &path, const QString &ref, bool newBranch, const QString &startPoint, bool checkout);
    void onMergeBackWorktree(const QString &path);
    void mergeBackWorktree(const QString &path, const QString &sourceBranch, const QString &targetBranch,
                           MergeBackDialog::Strategy strategy, bool deleteAfterMerge, bool abortOnConflict);
    void onRemoveWorktree(const QString &path);
    void onTabRemoveWorktreeRequested(int repoIndex);
    void confirmAndRemoveWorktree(const QString &path);
    void removeWorktree(const QString &path, bool force, bool stashFirst);
    void onLockWorktree(const QString &path);
    void onUnlockWorktree(const QString &path);
    void onOpenWorktree(const QString &path);
    void onTabMergeBackRequested(int repoIndex);

private:
    void selectRepoAndRefresh(int index);
    void refreshHead();
    void updateEmptyState();
    void saveLayout();
    void restoreLayout();
    bool ensureRepoSelected();

protected:
    void closeEvent(QCloseEvent *event) override;

    ThemeManager *m_themes;
    RepoManager *m_repos;
    AuthStore *m_auth;
    SshStore *m_ssh;
    ApiClient *m_api;
    IdentityStore *m_identity;
    OAuthClient *m_oauth;
    GitService *m_git;

    RepoHeaderWidget *m_header;
    RepoTabBar *m_tabs;
    QTabWidget *m_rightTabs = nullptr;
    QSplitter *m_centerSplitter = nullptr;
    QWidget *m_emptyState = nullptr;
    QLabel *m_aheadBehindLabel = nullptr;
    QLabel *m_fetchLabel = nullptr;
    QDateTime m_lastFetch;
    SourceTreeWidget *m_sourceTree;
    StagingWidget *m_staging;
    HistoryWidget *m_history;
    // Worktree panel
    WorktreeModel *m_worktreeModel = nullptr;
    WorktreeTreeView *m_worktreeView = nullptr;
    QWidget *m_worktreePanel = nullptr;
    QWidget *m_worktreeEmptyState = nullptr;

    int m_busyCount = 0;
    qint64 m_lastFocusFetch = 0;
    qint64 m_busySince = 0;
    qint64 m_lastFetchFailure = 0;
    int m_autoFetchFailures = 0;
};
