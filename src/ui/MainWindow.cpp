#include "MainWindow.h"
#include "ActionToolBar.h"
#include "AsyncHelper.h"
#include "BranchDialog.h"
#include "CloneDialog.h"
#include "ErrorDialog.h"
#include "core/GitRunner.h"
#include "HistoryWidget.h"
#include "MergeBackDialog.h"
#include "OnboardingDialog.h"
#include "OperationProgressDialog.h"
#include "QuickOpenDialog.h"
#include "RepoHeaderWidget.h"
#include "RepoManager.h"
#include "RepoTabBar.h"
#include "SettingsDialog.h"
#include "SourceTreeWidget.h"
#include "StagingWidget.h"
#include "StashDialog.h"
#include "ThemeManager.h"
#include "WorktreeCreateDialog.h"
#include "WorktreeModel.h"
#include "WorktreeTreeView.h"
#include "core/AuthStore.h"
#include "core/IdentityStore.h"
#include "core/SshStore.h"
#include "git/GitService.h"
#include "net/ApiClient.h"
#include "net/OAuthClient.h"

#include <QApplication>
#include <QCloseEvent>
#include <QCoreApplication>
#include <QDateTime>
#include <QDesktopServices>
#include <QFileDialog>
#include <QMenuBar>
#include <QMessageBox>
#include <QPointer>
#include <QThreadPool>
#include <QInputDialog>
#include <QLabel>
#include <QPushButton>
#include <QSettings>
#include <QSplitter>
#include <QStatusBar>
#include <QTabWidget>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

MainWindow::MainWindow(QWidget *parent) : QMainWindow(parent) {
    setWindowTitle("Versionary");
    resize(1280, 800);
    QCoreApplication::setOrganizationName("Versionary");
    QCoreApplication::setApplicationName("Versionary");

    m_themes = new ThemeManager(this);
    m_repos = new RepoManager(this);
    m_auth = new AuthStore();
    m_ssh = new SshStore();
    m_api = new ApiClient(this);
    m_identity = new IdentityStore();
    m_oauth = new OAuthClient(this);
    m_git = new GitService(m_auth, m_ssh, m_api, this);

    m_themes->applyTo(qobject_cast<QApplication *>(QCoreApplication::instance()));
    m_themes->startWatching(qobject_cast<QApplication *>(QCoreApplication::instance()));
    setupMenuBar();

    m_header = new RepoHeaderWidget(m_repos, this);
    auto *toolbar = new ActionToolBar(m_repos, m_header, this);
    addToolBar(toolbar);

    m_tabs = new RepoTabBar(m_repos, this);
    m_sourceTree = new SourceTreeWidget(m_git, m_repos, this);
    m_staging = new StagingWidget(m_git, m_repos, this);
    m_history = new HistoryWidget(m_git, m_repos, this);

    // Worktree panel (left sidebar tab)
    m_worktreeModel = new WorktreeModel(this);
    m_worktreeView = new WorktreeTreeView(this);
    m_worktreeView->setModel(m_worktreeModel);
    connect(m_worktreeView, &WorktreeTreeView::createWorktreeRequested, this, &MainWindow::onCreateWorktree);
    connect(m_worktreeView, &WorktreeTreeView::removeWorktreeRequested, this, &MainWindow::onRemoveWorktree);
    connect(m_worktreeView, &WorktreeTreeView::mergeBackRequested, this, &MainWindow::onMergeBackWorktree);
    connect(m_worktreeView, &WorktreeTreeView::openWorktreeRequested, this, &MainWindow::onOpenWorktree);
    connect(m_worktreeView, &WorktreeTreeView::lockWorktreeRequested, this, &MainWindow::onLockWorktree);
    connect(m_worktreeView, &WorktreeTreeView::unlockWorktreeRequested, this, &MainWindow::onUnlockWorktree);

    auto *leftTabs = new QTabWidget(this);
    leftTabs->setObjectName("LeftTabs");
    leftTabs->addTab(m_sourceTree, "Files");
    leftTabs->addTab(m_worktreeView, "Worktrees");

    auto *center = new QWidget(this);
    center->setObjectName("Central");
    auto *centerLayout = new QVBoxLayout(center);
    centerLayout->setContentsMargins(6, 6, 6, 6);
    centerLayout->addWidget(m_tabs);
    auto *splitter = new QSplitter(Qt::Horizontal, center);
    splitter->setObjectName("CenterSplitter");
    m_centerSplitter = splitter;
    splitter->addWidget(leftTabs);
    m_rightTabs = new QTabWidget(center);
    m_rightTabs->setObjectName("MainTabs");
    m_rightTabs->addTab(m_staging, "Changes");
    m_rightTabs->addTab(m_history, "History");
    splitter->addWidget(m_rightTabs);
    splitter->setStretchFactor(0, 1);
    splitter->setStretchFactor(1, 3);
    splitter->setSizes({260, 1000});
    centerLayout->addWidget(splitter, 1);

    m_emptyState = new QWidget(center);
    auto *emptyLayout = new QVBoxLayout(m_emptyState);
    emptyLayout->setAlignment(Qt::AlignCenter);
    auto *emptyTitle = new QLabel("No repositories yet", m_emptyState);
    emptyTitle->setAlignment(Qt::AlignCenter);
    QFont titleFont = emptyTitle->font();
    titleFont.setPointSize(titleFont.pointSize() + 4);
    titleFont.setBold(true);
    emptyTitle->setFont(titleFont);
    auto *emptyHint = new QLabel("Open an existing repository or clone a new one.", m_emptyState);
    emptyHint->setProperty("class", "muted");
    emptyHint->setAlignment(Qt::AlignCenter);
    auto *emptyBtns = new QHBoxLayout();
    emptyBtns->setAlignment(Qt::AlignCenter);
    auto *emptyOpen = new QPushButton("Open…", m_emptyState);
    auto *emptyClone = new QPushButton("Clone…", m_emptyState);
    emptyClone->setProperty("class", "primary");
    emptyBtns->addWidget(emptyOpen);
    emptyBtns->addWidget(emptyClone);
    emptyLayout->addWidget(emptyTitle);
    emptyLayout->addWidget(emptyHint);
    emptyLayout->addLayout(emptyBtns);
    centerLayout->addWidget(m_emptyState, 1);
    m_emptyState->setVisible(false);
    connect(emptyOpen, &QPushButton::clicked, this, &MainWindow::openRepository);
    connect(emptyClone, &QPushButton::clicked, this, &MainWindow::openCloneDialog);
    setCentralWidget(center);
    statusBar()->showMessage("Ready");
    m_aheadBehindLabel = new QLabel("✓ in sync", this);
    m_fetchLabel = new QLabel(formatFetchTime({}), this);
    statusBar()->addPermanentWidget(m_aheadBehindLabel);
    statusBar()->addPermanentWidget(m_fetchLabel);

    connect(toolbar, &ActionToolBar::cloneRequested, this, &MainWindow::openCloneDialog);
    connect(toolbar, &ActionToolBar::openRequested, this, &MainWindow::openRepository);
    connect(toolbar, &ActionToolBar::fetchRequested, this, &MainWindow::doFetch);
    connect(toolbar, &ActionToolBar::pullRequested, this, &MainWindow::doPull);
    connect(toolbar, &ActionToolBar::pushRequested, this, &MainWindow::doPush);
    connect(toolbar, &ActionToolBar::stashRequested, this, &MainWindow::openStashDialog);
    connect(toolbar, &ActionToolBar::addBranchRequested, this, &MainWindow::openBranchDialog);
    connect(toolbar, &ActionToolBar::settingsRequested, this, &MainWindow::openSettings);
    connect(toolbar, &ActionToolBar::coffeeRequested, this, &MainWindow::openSupportLink);
    connect(toolbar, &ActionToolBar::worktreeRequested, this, &MainWindow::openWorktreePanel);

    connect(m_repos, &RepoManager::selectionChanged, this, &MainWindow::onRepoSelected);
    connect(m_repos, &RepoManager::repositoriesChanged, this, &MainWindow::updateEmptyState);
    connect(m_tabs, &RepoTabBar::renameRequested, this, [&](int idx) {
        const QString name = QInputDialog::getText(this, "Rename Repository", "Name:",
                                                   QLineEdit::Normal,
                                                   m_repos->repositories().value(idx).name);
        if (!name.trimmed().isEmpty())
            m_repos->renameRepository(idx, name.trimmed());
    });
    connect(m_tabs, &RepoTabBar::closeRequested, m_repos, &RepoManager::removeRepository);
    connect(m_tabs, &RepoTabBar::mergeBackRequested, this, &MainWindow::onTabMergeBackRequested);
    connect(m_tabs, &RepoTabBar::removeWorktreeRequested, this, &MainWindow::onTabRemoveWorktreeRequested);

    for (auto *panel : {static_cast<QWidget *>(m_sourceTree), static_cast<QWidget *>(m_staging),
                        static_cast<QWidget *>(m_history)}) {
        connect(panel, SIGNAL(statusMessage(QString, bool)), this,
                SLOT(showStatus(QString, bool)));
        connect(panel, SIGNAL(busyChanged(bool)), this, SLOT(setBusy(bool)));
    }
    connect(m_sourceTree, &SourceTreeWidget::branchesChanged, this,
            &MainWindow::refreshAfterBranchChange);
    connect(m_sourceTree, &SourceTreeWidget::stashChanged, this,
            &MainWindow::refreshAfterBranchChange);
    connect(m_sourceTree, &SourceTreeWidget::pullRequested, this, &MainWindow::doPull);
    connect(m_sourceTree, &SourceTreeWidget::pushRequested, this, &MainWindow::doPush);
    connect(m_sourceTree, &SourceTreeWidget::addBranchRequested, this,
            &MainWindow::openBranchDialog);
    connect(m_history, &HistoryWidget::branchesChanged, this,
            &MainWindow::refreshAfterBranchChange);
    connect(m_staging, &StagingWidget::committed, this, &MainWindow::refreshAfterBranchChange);
    connect(m_staging, &StagingWidget::operationFinished, this,
            &MainWindow::refreshAfterBranchChange);
    connect(m_staging, &StagingWidget::unstagedCountChanged, this, [&](int n) {
        m_rightTabs->setTabText(0, n > 0 ? QString("Changes (%1)").arg(n) : "Changes");
    });
    connect(qApp, &QApplication::applicationStateChanged, this,
            &MainWindow::onApplicationStateChanged);

    m_repos->load();
    if (m_repos->repositories().isEmpty()) {
        if (OnboardingDialog::shouldShow(false)) {
            OnboardingDialog wizard(this);
            if (wizard.exec() == QDialog::Accepted)
                openSettings();
        }
    } else {
        onRepoSelected(m_repos->selectedIndex());
    }
    updateEmptyState();
    restoreLayout();

    // No interval fetching: local panels refresh on every window
    // activation, network fetches happen throttled (see
    // onApplicationStateChanged) or when explicitly triggered by the user.
    auto *busyWatchdog = new QTimer(this);
    busyWatchdog->setInterval(60000);
    connect(busyWatchdog, &QTimer::timeout, this, &MainWindow::watchBusyTimeout);
    busyWatchdog->start();
}

MainWindow::~MainWindow() {
    // Workers only touch objects owned by this window; drain the pool so
    // no in-flight git task can access them after destruction.
    QThreadPool::globalInstance()->waitForDone();
}

void MainWindow::onRepoSelected(int index) {
    Q_UNUSED(index);
    updateEmptyState();
    selectRepoAndRefresh(m_repos->selectedIndex());
}

void MainWindow::updateEmptyState() {
    const bool empty = shouldShowEmptyState(m_repos->repositories().size());
    if (m_emptyState)
        m_emptyState->setVisible(empty);
    if (m_tabs)
        m_tabs->setVisible(!empty);
    if (m_centerSplitter)
        m_centerSplitter->setVisible(!empty);
}

void MainWindow::selectRepoAndRefresh(int index) {
    const QString path = m_repos->repositories().value(index).path;
    m_git->setRepoPath(path);
    if (path.isEmpty()) {
        m_repos->setHeadState(HeadState{});
        m_sourceTree->refresh();
        m_staging->refresh();
        m_history->refresh();
        return;
    }
    refreshHead();
    m_sourceTree->refresh();
    m_staging->refresh();
    m_history->refresh();
}

void MainWindow::refreshHead() {
    const QString path = m_repos->selectedPath();
    if (path.isEmpty())
        return;
    runBackground<std::pair<HeadState, QString>>(
        this,
        [this] {
            HeadState h = m_git->headState();
            QString ab;
            if (!h.branch.isEmpty()) {
                try {
                    ab = m_git->aheadBehind(h.branch);
                } catch (...) {
                    ab = {};
                }
            }
            return std::make_pair(h, ab);
        },
        [this, path](const std::pair<HeadState, QString> &res) {
            if (path != m_repos->selectedPath())
                return;
            m_repos->setHeadState(res.first);
            if (m_aheadBehindLabel)
                m_aheadBehindLabel->setText(res.first.branch.isEmpty()
                                                ? "—"
                                                : parseAheadBehindResult(res.second));
        },
        [this](const QString &e) { showStatus(e, true); });
}

QString MainWindow::formatAheadBehind(int ahead, int behind) {
    if (ahead <= 0 && behind <= 0)
        return "✓ in sync";
    if (ahead > 0 && behind > 0)
        return QString("↑%1 ↓%2").arg(ahead).arg(behind);
    if (ahead > 0)
        return QString("↑%1").arg(ahead);
    return QString("↓%1").arg(behind);
}

QString MainWindow::parseAheadBehindResult(const QString &result) {
    const QStringList parts = result.split('\t');
    return formatAheadBehind(parts.value(1).toInt(), parts.value(0).toInt());
}

QString MainWindow::formatFetchTime(const QDateTime &time) {
    if (!time.isValid())
        return "Not fetched yet";
    return "Fetched " + time.toString("HH:mm");
}

bool MainWindow::shouldShowEmptyState(int repoCount) { return repoCount <= 0; }

QStringList MainWindow::layoutSettingKeys() {
    return {"main/geometry", "main/centerSplitter", "main/stagingSplitter",
            "main/historySplitter"};
}

void MainWindow::saveSplitterState(QSettings &settings, const QString &key, QSplitter *splitter) {
    if (splitter)
        settings.setValue(key, splitter->saveState());
}

void MainWindow::restoreSplitterState(QSettings &settings, const QString &key,
                                      QSplitter *splitter) {
    if (!splitter)
        return;
    const QByteArray state = settings.value(key).toByteArray();
    if (!state.isEmpty())
        splitter->restoreState(state);
}

void MainWindow::saveLayout() {
    QSettings s;
    s.setValue("main/geometry", saveGeometry());
    saveSplitterState(s, "main/centerSplitter", m_centerSplitter);
    if (m_staging)
        saveSplitterState(s, "main/stagingSplitter",
                          m_staging->findChild<QSplitter *>("StagingSplitter"));
    if (m_history)
        saveSplitterState(s, "main/historySplitter",
                          m_history->findChild<QSplitter *>("HistorySplitter"));
}

void MainWindow::restoreLayout() {
    QSettings s;
    const QByteArray geom = s.value("main/geometry").toByteArray();
    if (!geom.isEmpty())
        restoreGeometry(geom);
    restoreSplitterState(s, "main/centerSplitter", m_centerSplitter);
    if (m_staging)
        restoreSplitterState(s, "main/stagingSplitter",
                             m_staging->findChild<QSplitter *>("StagingSplitter"));
    if (m_history)
        restoreSplitterState(s, "main/historySplitter",
                             m_history->findChild<QSplitter *>("HistorySplitter"));
}

void MainWindow::closeEvent(QCloseEvent *event) {
    saveLayout();
    QMainWindow::closeEvent(event);
}

bool MainWindow::ensureRepoSelected() {
    if (m_repos->selectedPath().isEmpty()) {
        showStatus("Open or clone a repository first", true);
        return false;
    }
    return true;
}

void MainWindow::openRepository() {
    const QString dir = QFileDialog::getExistingDirectory(this, "Open Repository");
    if (dir.isEmpty())
        return;
    runBackground<QString>(
        this, [this, dir] { return GitService::toplevelOf(dir); },
        [this](const QString &top) { m_repos->addRepository(top); },
        [this](const QString &) { showStatus("Not a Git repository.", true); });
}

void MainWindow::openQuickOpen() {
    if (m_repos->repositories().isEmpty()) {
        showStatus("Open or clone a repository first", true);
        return;
    }
    QuickOpenDialog dlg(m_repos->repositories(), this);
    if (dlg.exec() != QDialog::Accepted)
        return;
    const int idx = dlg.selectedRepoIndex();
    if (idx >= 0)
        m_repos->revealRepository(idx);
}

void MainWindow::doFetch() {
    if (!ensureRepoSelected() || m_header->isBusy())
        return;
    setBusy(true);
    // No progress popup: the header spinner carries the fetch state.
    // (A dialog here would pop up on every throttled focus fetch.)
    runBackgroundVoid(
        this, [this] { m_git->fetch(); },
        [this] {
            setBusy(false);
            m_lastFetch = QDateTime::currentDateTime();
            m_autoFetchFailures = 0;
            if (m_fetchLabel)
                m_fetchLabel->setText(formatFetchTime(m_lastFetch));
            refreshHead();
            m_sourceTree->refresh();
            m_staging->refresh();
        },
        [this](const QString &e) {
            setBusy(false);
            m_lastFetchFailure = QDateTime::currentMSecsSinceEpoch();
            ++m_autoFetchFailures;
            // Status bar only: background fetches must never raise a modal.
            statusBar()->showMessage(ErrorDialog::statusText(e), 8000);
        });
}

QString MainWindow::formatFetchAllSummary(const QStringList &errors, int total) {
    if (errors.isEmpty()) {
        return total == 1 ? "Fetched 1 repository"
                          : QString("Fetched %1 repositories").arg(total);
    }
    const int ok = qMax(0, total - errors.size());
    QStringList lines = {QString("Fetched %1 of %2 repositories, %3 failed:")
                             .arg(ok)
                             .arg(total)
                             .arg(errors.size())};
    for (const QString &e : errors)
        lines << "- " + e;
    return lines.join('\n');
}

void MainWindow::doFetchAll() {
    const QVector<RepositoryEntry> repos = m_repos->repositories();
    if (repos.isEmpty()) {
        showStatus("Open or clone a repository first", true);
        return;
    }
    if (m_header->isBusy())
        return;
    setBusy(true);
    QPointer<OperationProgressDialog> progress =
        new OperationProgressDialog("Fetching all repositories", this);
    auto cancel = progress->cancelFlag();
    const int total = repos.size();
    runBackground<FetchAllResult>(
        this,
        [this, repos, progress, cancel] {
            // Local instance: the shared m_git stays pointed at the selected
            // repo, so a mid-fetch tab switch cannot redirect this worker.
            FetchAllResult out;
            GitService local(m_auth, m_ssh, m_api);
            int i = 0;
            for (const RepositoryEntry &r : repos) {
                if (cancel->load()) {
                    out.cancelled = true;
                    break;
                }
                ++i;
                const QString prefix =
                    QString("Fetching %1 (%2/%3)").arg(r.name).arg(i).arg(repos.size());
                if (progress)
                    progress->reportProgress({prefix, -1});
                try {
                    local.setRepoPath(r.path);
                    auto progCb = GitService::ProgressCallback(
                        [progress, prefix](const GitProgress &p) {
                            if (progress) {
                                GitProgress q = p;
                                q.phase = prefix + (p.phase.isEmpty() ? QString() : " — " + p.phase);
                                progress->reportProgress(q);
                            }
                        });
                    local.fetch(progCb, cancel);
                    ++out.done;
                } catch (const std::exception &e) {
                    out.errors << r.name + ": " + QString::fromStdString(e.what());
                }
            }
            if (cancel->load())
                out.cancelled = true;
            return out;
        },
        [this, progress, total](const FetchAllResult &res) {
            if (progress) {
                progress->close();
                progress->deleteLater();
            }
            setBusy(false);
            if (res.cancelled && res.done == 0 && res.errors.isEmpty()) {
                statusBar()->showMessage("Cancelled", 4000);
                return;
            }
            m_lastFetch = QDateTime::currentDateTime();
            if (m_fetchLabel)
                m_fetchLabel->setText(formatFetchTime(m_lastFetch));
            refreshHead();
            m_sourceTree->refresh();
            m_staging->refresh();
            if (res.errors.isEmpty())
                showStatus(formatFetchAllSummary(res.errors, total), false);
            else
                showStatus(formatFetchAllSummary(res.errors, total), true);
        },
        [this, progress](const QString &e) {
            if (progress) {
                progress->close();
                progress->deleteLater();
            }
            setBusy(false);
            showOpError("Fetch All", e);
        });
}

void MainWindow::doPull() {
    if (!ensureRepoSelected())
        return;
    setBusy(true);
    QPointer<OperationProgressDialog> progress = new OperationProgressDialog("Pulling", this);
    auto progCb = GitService::ProgressCallback(
        [progress](const GitProgress &p) { if (progress) progress->reportProgress(p); });
    auto cancel = progress->cancelFlag();
    runBackgroundVoid(
        this, [this, progCb, cancel] { m_git->pull(progCb, cancel); },
        [this, progress] {
            if (progress) {
                progress->close();
                progress->deleteLater();
            }
            setBusy(false);
            refreshAfterBranchChange();
        },
        [this, progress](const QString &e) {
            if (progress) {
                progress->close();
                progress->deleteLater();
            }
            setBusy(false);
            showOpError("Pull", e);
        });
}

void MainWindow::doPush() {
    if (!ensureRepoSelected())
        return;
    // No setBusy here: the upstream check is a millisecond local rev-parse.
    // pushPlain/pushWithUpstream own the busy state; claiming it here too
    // leaked +1 on every push and wedged the header spinner forever.
    // Check for an upstream first: prompting on the programmatic state is
    // locale-proof, unlike matching git's (translated) error text.
    runBackground<bool>(
        this, [this] { return m_git->currentBranchHasUpstream(); },
        [this](bool hasUpstream) {
            if (!hasUpstream) {
                if (QMessageBox::question(this, "Set Upstream?",
                                          "This branch has no upstream. "
                                          "Create a new remote branch?")
                    == QMessageBox::Yes) {
                    pushWithUpstream();
                }
                return;
            }
            pushPlain();
        },
        [this](const QString &e) { showOpError("Push", e); });
}

void MainWindow::pushPlain() {
    setBusy(true);
    QPointer<OperationProgressDialog> progress = new OperationProgressDialog("Pushing", this);
    auto progCb = GitService::ProgressCallback(
        [progress](const GitProgress &p) { if (progress) progress->reportProgress(p); });
    auto cancel = progress->cancelFlag();
    runBackgroundVoid(
        this, [this, progCb, cancel] { m_git->push(false, progCb, cancel); },
        [this, progress] {
            if (progress) {
                progress->close();
                progress->deleteLater();
            }
            setBusy(false);
            refreshHead();
        },
        [this, progress](const QString &e) {
            if (progress) {
                progress->close();
                progress->deleteLater();
            }
            setBusy(false);
            showOpError("Push", e);
        });
}

void MainWindow::pushWithUpstream() {
    setBusy(true);
    QPointer<OperationProgressDialog> progress = new OperationProgressDialog("Pushing", this);
    auto progCb = GitService::ProgressCallback(
        [progress](const GitProgress &p) { if (progress) progress->reportProgress(p); });
    auto cancel = progress->cancelFlag();
    runBackgroundVoid(
        this, [this, progCb, cancel] { m_git->push(true, progCb, cancel); },
        [this, progress] {
            if (progress) {
                progress->close();
                progress->deleteLater();
            }
            setBusy(false);
            refreshHead();
        },
        [this, progress](const QString &e) {
            if (progress) {
                progress->close();
                progress->deleteLater();
            }
            setBusy(false);
            showOpError("Push", e);
        });
}

void MainWindow::openStashDialog() {
    if (!ensureRepoSelected())
        return;
    runBackground<QStringList>(
        this, [this] { return m_git->listChanges(); },
        [this](const QStringList &files) {
            StashDialog dlg(files, this);
            if (dlg.exec() != QDialog::Accepted)
                return;
            QStringList checked = dlg.checkedFiles();
            if (checked.isEmpty())
                checked << "*";
            const QString msg = dlg.message();
            setBusy(true);
            runBackgroundVoid(
                this, [this, msg, checked] { m_git->stashPush(msg, checked); },
                [this] {
                    setBusy(false);
                    m_staging->refresh();
                    m_sourceTree->refresh();
                },
                [this](const QString &e) {
                    setBusy(false);
                    showOpError("Stash", e);
                });
        },
        [this](const QString &e) { showOpError("Stash", e); });
}

void MainWindow::openBranchDialog() {
    if (!ensureRepoSelected())
        return;
    BranchDialog dlg(m_repos->headState().branch, this);
    if (dlg.exec() != QDialog::Accepted)
        return;
    if (dlg.branchName().isEmpty()) {
        showStatus("Please enter a branch name", true);
        return;
    }
    const QString name = dlg.branchName();
    const bool checkout = dlg.checkoutAfter();
    setBusy(true);
    runBackgroundVoid(
        this, [this, name, checkout] { m_git->addBranch(name, checkout); },
        [this] {
            setBusy(false);
            refreshAfterBranchChange();
        },
        [this](const QString &e) {
            setBusy(false);
            showOpError("Create Branch", e);
        });
}

void MainWindow::openCloneDialog() {
    CloneDialog dlg(m_auth, m_api, m_ssh, m_repos->workspaces(), this);
    if (dlg.exec() != QDialog::Accepted)
        return;
    const QString url = dlg.url();
    const QString dest = dlg.destination();
    const QString account = dlg.accountKey();
    const int workspace = dlg.workspace();
    setBusy(true);
    QPointer<OperationProgressDialog> progress = new OperationProgressDialog("Cloning", this);
    auto progCb = GitService::ProgressCallback(
        [progress](const GitProgress &p) { if (progress) progress->reportProgress(p); });
    auto cancel = progress->cancelFlag();
    runBackground<QString>(
        this, [this, url, dest, account, progCb, cancel] {
            return m_git->cloneRepo(url, dest, account, progCb, cancel);
        },
        [this, progress, workspace](const QString &path) {
            if (progress) {
                progress->close();
                progress->deleteLater();
            }
            setBusy(false);
            m_repos->addRepository(path, workspace);
        },
        [this, progress](const QString &e) {
            if (progress) {
                progress->close();
                progress->deleteLater();
            }
            setBusy(false);
            showOpError("Clone", e);
        });
}

void MainWindow::openSettings() {
    SettingsDialog dlg(m_auth, m_api, m_identity, m_oauth, m_ssh, m_themes,
                       m_repos->selectedPath(), this);
    dlg.exec();
}

QString MainWindow::supportUrl() { return QString("https://ko-fi.com/L3L71NX36P"); }

void MainWindow::openSupportLink() {
    QDesktopServices::openUrl(QUrl(supportUrl()));
}

void MainWindow::setupMenuBar() {
    auto *general = menuBar()->addMenu("&General");
    QAction *cloneAct = general->addAction("&Clone…");
    cloneAct->setShortcut(QKeySequence("Ctrl+Shift+C"));
    connect(cloneAct, &QAction::triggered, this, &MainWindow::openCloneDialog);
    QAction *openAct = general->addAction("&Open…");
    openAct->setShortcut(QKeySequence("Ctrl+O"));
    connect(openAct, &QAction::triggered, this, &MainWindow::openRepository);
    QAction *fetchAllAct = general->addAction("Fetch &All");
    fetchAllAct->setShortcut(QKeySequence("Ctrl+Shift+F"));
    connect(fetchAllAct, &QAction::triggered, this, &MainWindow::doFetchAll);
    QAction *quickAct = general->addAction("&Quick Open…");
    quickAct->setShortcut(QKeySequence("Ctrl+P"));
    connect(quickAct, &QAction::triggered, this, &MainWindow::openQuickOpen);
    QAction *coffeeAct = general->addAction("Buy Me a Coffee…");
    coffeeAct->setToolTip("Support Versionary on Ko-fi (opens in browser)");
    connect(coffeeAct, &QAction::triggered, this, &MainWindow::openSupportLink);
    QAction *closeAct = general->addAction("&Close Repository");
    closeAct->setShortcut(QKeySequence("Ctrl+W"));
    connect(closeAct, &QAction::triggered, this, [&] {
        m_repos->removeRepository(m_repos->selectedIndex());
    });
    general->addSeparator();
    QAction *quitAct = general->addAction("&Quit");
    quitAct->setShortcut(QKeySequence("Ctrl+Q"));
    connect(quitAct, &QAction::triggered, this, &QWidget::close);

    auto *view = menuBar()->addMenu("&View");
    QAction *fullAct = view->addAction("Toggle &Full Screen");
    fullAct->setShortcut(QKeySequence("F11"));
    connect(fullAct, &QAction::triggered, this, [&] {
        setWindowState(windowState() ^ Qt::WindowFullScreen);
    });
    QAction *changesAct = view->addAction("Show &Changes");
    changesAct->setShortcut(QKeySequence("Ctrl+1"));
    connect(changesAct, &QAction::triggered, this, [&] { m_rightTabs->setCurrentIndex(0); });
    QAction *historyAct = view->addAction("Show &History");
    historyAct->setShortcut(QKeySequence("Ctrl+2"));
    connect(historyAct, &QAction::triggered, this, [&] { m_rightTabs->setCurrentIndex(1); });

    auto *help = menuBar()->addMenu("&Help");
    QAction *aboutAct = help->addAction("&About Versionary");
    connect(aboutAct, &QAction::triggered, this, &MainWindow::showAbout);
}

void MainWindow::showAbout() {
    QMessageBox::about(
        this, "About Versionary",
        "<h3>Versionary " + QApplication::applicationVersion() + "</h3>"
        "<p>A fast, native Git GUI client built with Qt.</p>"
        "<p><a href=\"https://github.com/spuk1/versionary\">"
        "github.com/spuk1/versionary</a></p>");
}

void MainWindow::showStatus(const QString &message, bool error) {
    // Status-bar only by design: background refreshes (head, tree, staging,
    // history) all funnel through here, so popping a modal here turns any
    // persistent failure (e.g. missing git on a packaged build) into a
    // self-perpetuating dialog storm — dismissing the dialog re-activates
    // the window, which triggers onApplicationStateChanged, which refreshes
    // and fails again. Explicit user actions use showOpError for modals.
    statusBar()->showMessage(ErrorDialog::statusText(message), error ? 8000 : 4000);
}

void MainWindow::showOpError(const QString &title, const QString &e) {
    if (e == "Cancelled") {
        statusBar()->showMessage("Cancelled", 4000);
        return;
    }
    statusBar()->showMessage(ErrorDialog::statusText(e), 8000);
    // Collapse storms: if a modal is already up (e.g. cascade of background
    // failures), don't stack another one on top.
    if (QApplication::activeModalWidget())
        return;
    ErrorDialog::showWarning(this, title, e);
}

void MainWindow::setBusy(bool busy) {
    m_busyCount += busy ? 1 : -1;
    if (m_busyCount < 0)
        m_busyCount = 0;
    if (m_busyCount == 0) {
        m_busySince = 0;
    } else if (m_busySince == 0) {
        m_busySince = QDateTime::currentMSecsSinceEpoch();
    }
    m_header->setBusy(m_busyCount > 0);
}

// Watchdog: if busy state sticks far beyond any legitimate operation,
// assume a completion signal was lost and release the UI instead of
// wedging it with an infinite animation.
void MainWindow::watchBusyTimeout() {
    if (m_busyCount > 0 && m_busySince > 0
        && QDateTime::currentMSecsSinceEpoch() - m_busySince > 10 * 60 * 1000) {
        m_busyCount = 0;
        m_busySince = 0;
        m_header->setBusy(false);
        statusBar()->showMessage("A stuck operation was cleared.", 8000);
    }
}

void MainWindow::refreshAfterBranchChange() {
    refreshHead();
    m_sourceTree->refresh();
    m_staging->refresh();
    m_history->refresh();
}

void MainWindow::onApplicationStateChanged(Qt::ApplicationState state) {
    // Window (re)activation only: focusChanged would also fire on every
    // intra-app widget switch and spam refreshes while interacting.
    if (state != Qt::ApplicationActive)
        return;
    // Dismissing a modal re-activates the window: refreshing here would
    // re-run failing git work and immediately raise the next dialog,
    // i.e. an "infinite exception" loop on packaged builds where git or
    // auth is deterministically broken. Stay out while modal/busy.
    if (QApplication::activeModalWidget())
        return;
    if (m_repos->selectedPath().isEmpty() || m_header->isBusy())
        return;
    // Local changes always refresh on refocus; the network fetch below
    // stays on its throttle.
    refreshHead();
    m_sourceTree->refresh();
    m_staging->refresh();
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (now - m_lastFocusFetch < 60000)
        return;
    // Back off network fetches while they keep failing (broken auth,
    // offline, missing git): local refresh above still runs, but we stop
    // hammering the remote once per focus event.
    if (m_autoFetchFailures >= 3 && now - m_lastFetchFailure < 5 * 60 * 1000)
        return;
    m_lastFocusFetch = now;
    doFetch();
}

// ==== Worktree slots =====================================================

void MainWindow::openWorktreePanel() {
    if (!ensureRepoSelected())
        return;
    refreshWorktreePanel();
}

void MainWindow::refreshWorktreePanel() {
    if (m_repos->selectedPath().isEmpty())
        return;

    // Set GitService to the selected repo
    m_git->setRepoPath(m_repos->selectedPath());

    runBackground<QList<WorktreeInfo>>(
        this,
        [this] { return m_git->listWorktrees(); },
        [this](const QList<WorktreeInfo> &worktrees) {
            m_worktreeModel->setWorktrees(worktrees);
            // Update status for each worktree
            for (int i = 0; i < worktrees.size(); ++i) {
                refreshWorktreeStatus(i, worktrees[i].path);
            }
        },
        [this](const QString &e) { showOpError("List Worktrees", e); });
}

void MainWindow::refreshWorktreeStatus(int row, const QString &worktreePath) {
    const QString repoPath = m_repos->selectedPath();
    if (repoPath.isEmpty() || worktreePath.isEmpty())
        return;

    runBackground<QVariantMap>(
        this,
        [worktreePath] {
            QVariantMap status;
            GitRunner git;
            QString gitDir = git.resolveGitDir(worktreePath);
            QString branch;

            // Get current branch (run in the worktree's working directory:
            // the gitdir cwd breaks worktree-requiring commands)
            GitResult r = git.run({"branch", "--show-current"}, worktreePath);
            if (r.ok())
                branch = r.stdoutText.trimmed();

            // Check dirty
            r = git.run({"status", "--porcelain"}, worktreePath);
            status["dirty"] = !r.stdoutText.trimmed().isEmpty();

            // Get ahead/behind
            if (!branch.isEmpty()) {
                r = git.run({"rev-parse", "--abbrev-ref", "--symbolic-full-name", branch + "@{u}"}, worktreePath);
                if (r.ok() && !r.stdoutText.trimmed().isEmpty()) {
                    QString upstream = r.stdoutText.trimmed();
                    status["upstream"] = upstream;

                    r = git.run({"rev-list", "--left-right", "--count", branch + "..." + upstream}, worktreePath);
                    if (r.ok()) {
                        QStringList parts = r.stdoutText.trimmed().split('\t');
                        if (parts.size() == 2) {
                            status["ahead"] = parts[0].toInt();
                            status["behind"] = parts[1].toInt();
                        }
                    }
                }
            }

            // Check merge/rebase state
            status["merging"] = QFile::exists(gitDir + "/MERGE_HEAD");
            status["rebasing"] = QFile::exists(gitDir + "/rebase-merge") || QFile::exists(gitDir + "/rebase-apply");

            // Check detached HEAD
            if (branch.isEmpty()) {
                r = git.run({"rev-parse", "--short", "HEAD"}, worktreePath);
                if (r.ok()) {
                    status["detachedOid"] = r.stdoutText.trimmed().left(7);
                }
            }

            return status;
        },
        [this, row](const QVariantMap &status) {
            m_worktreeModel->updateStatus(row, status);
        },
        [this](const QString &e) { showStatus("Failed to refresh worktree status: " + e, true); });
}

void MainWindow::onCreateWorktree() {
    if (!ensureRepoSelected())
        return;

    // Get branches and tags for the dialog
    const QString repoPath = m_repos->selectedPath();
    runBackground<QStringList>(
        this,
        [repoPath] {
            QStringList refs;
            GitRunner git;
            GitResult r = git.run({"branch", "--format=%(refname:short)"}, repoPath);
            if (r.ok())
                refs << r.stdoutText.split('\n', Qt::SkipEmptyParts);
            r = git.run({"tag", "--format=%(refname:short)"}, repoPath);
            if (r.ok())
                refs << r.stdoutText.split('\n', Qt::SkipEmptyParts);
            return refs;
        },
        [this](const QStringList &refs) {
            QStringList branches, tags;
            for (const QString &ref : refs) {
                if (ref.startsWith("refs/tags/"))
                    tags << ref.mid(10);
                else
                    branches << ref;
            }
            auto *dlg = new WorktreeCreateDialog(branches, tags, this);
            dlg->setAttribute(Qt::WA_DeleteOnClose);
            connect(dlg, &WorktreeCreateDialog::accepted, this, [this](const QString &dest, const QString &src, bool newBranch, const QString &startPoint, bool checkout) {
                createWorktree(dest, src, newBranch, startPoint, checkout);
            });
            dlg->show();
        },
        [this](const QString &e) { showOpError("Get Refs", e); });
}

void MainWindow::createWorktree(const QString &path, const QString &ref, bool newBranch, const QString &startPoint, bool checkout) {
    if (!ensureRepoSelected())
        return;

    m_git->setRepoPath(m_repos->selectedPath());
    setBusy(true);
    showStatus("Creating worktree...", false);

    runBackgroundVoid(
        this,
        [this, path, ref, newBranch, startPoint] {
            m_git->addWorktree(path, ref, newBranch, startPoint);
        },
        [this, path, checkout] {
            setBusy(false);
            showStatus("Worktree created successfully", false);
            refreshWorktreePanel();
            if (checkout) {
                // Add the worktree as a repository entry
                m_repos->addRepository(path);
            }
        },
        [this](const QString &e) {
            setBusy(false);
            showOpError("Create Worktree", e);
        });
}

void MainWindow::onMergeBackWorktree(const QString &path) {
    if (!ensureRepoSelected())
        return;

    // Get target branches from main repo
    const QString repoPath = m_repos->selectedPath();
    runBackground<QStringList>(
        this,
        [repoPath] {
            QStringList refs;
            GitRunner git;
            GitResult r = git.run({"branch", "--format=%(refname:short)"}, repoPath);
            if (r.ok())
                refs << r.stdoutText.split('\n', Qt::SkipEmptyParts);
            return refs;
        },
        [this, path](const QStringList &branches) {
            // Get the worktree's current branch
            GitRunner git;
            GitResult r = git.run({"branch", "--show-current"}, path);
            QString currentBranch = r.ok() ? r.stdoutText.trimmed() : QString();

            auto *dlg = new MergeBackDialog(path, branches, this);
            if (!currentBranch.isEmpty())
                dlg->setSourceBranch(currentBranch);
            dlg->setAttribute(Qt::WA_DeleteOnClose);
            connect(dlg, &MergeBackDialog::accepted, this, [this, path](const QString &sourceBranch, const QString &targetBranch,
                                                                          MergeBackDialog::Strategy strategy, bool deleteAfterMerge, bool abortOnConflict) {
                mergeBackWorktree(path, sourceBranch, targetBranch, strategy, deleteAfterMerge, abortOnConflict);
            });
            dlg->show();
        },
        [this](const QString &e) { showOpError("Get Branches", e); });
}

void MainWindow::mergeBackWorktree(const QString &path, const QString &sourceBranch, const QString &targetBranch,
                                   MergeBackDialog::Strategy strategy, bool deleteAfterMerge, bool abortOnConflict) {
    if (!ensureRepoSelected())
        return;

    const QString mainRepoPath = m_repos->selectedPath();
    setBusy(true);
    showStatus("Merging back...", false);

    runBackgroundVoid(
        this,
        [mainRepoPath, targetBranch, strategy, abortOnConflict] {
            GitRunner git;
            // Ensure we have the latest
            git.run({"fetch", "origin", targetBranch}, mainRepoPath);

            QStringList mergeArgs;
            switch (strategy) {
            case MergeBackDialog::Rebase:
                mergeArgs = {"rebase", "origin/" + targetBranch};
                break;
            case MergeBackDialog::Squash:
                mergeArgs = {"merge", "--squash", "origin/" + targetBranch};
                break;
            case MergeBackDialog::FastForwardOnly:
                mergeArgs = {"merge", "--ff-only", "origin/" + targetBranch};
                break;
            case MergeBackDialog::Merge:
            default:
                mergeArgs = {"merge", "--no-ff", "origin/" + targetBranch};
                break;
            }

            GitResult r = git.run(mergeArgs, mainRepoPath);
            if (!r.ok()) {
                if (abortOnConflict) {
                    git.run({"merge", "--abort"}, mainRepoPath);
                    git.run({"rebase", "--abort"}, mainRepoPath);
                }
                throw GitException(GitService::formatGitError(r));
            }
        },
        [this, path, deleteAfterMerge] {
            setBusy(false);
            showStatus("Merge back completed", false);
            refreshWorktreePanel();
            if (deleteAfterMerge) {
                removeWorktree(path, true, false);
            } else {
                // Refresh the main repo tab
                refreshWorktreePanel();
            }
        },
        [this](const QString &e) {
            setBusy(false);
            showOpError("Merge Back", e);
        });
}

void MainWindow::onRemoveWorktree(const QString &path) {
    confirmAndRemoveWorktree(path);
}

void MainWindow::onTabRemoveWorktreeRequested(int repoIndex) {
    const RepositoryEntry r = m_repos->repositories().at(repoIndex);
    confirmAndRemoveWorktree(r.path);
}

void MainWindow::confirmAndRemoveWorktree(const QString &path) {
    if (!ensureRepoSelected())
        return;

    // Check if dirty — `git status` must run in the worktree's working
    // directory (from the gitdir it fails and everything looks clean), and
    // untracked files count: `git worktree remove` refuses those too.
    GitRunner git;
    GitResult r = git.run({"status", "--porcelain"}, path);
    bool dirty = r.ok() && !r.stdoutText.trimmed().isEmpty();

    if (dirty) {
        QMessageBox msg(this);
        msg.setWindowTitle("Worktree has uncommitted changes");
        msg.setText("The worktree has uncommitted changes. How would you like to proceed?");
        QPushButton *stashBtn = msg.addButton("Stash & Remove", QMessageBox::AcceptRole);
        QPushButton *forceBtn = msg.addButton("Force Remove", QMessageBox::DestructiveRole);
        msg.addButton("Cancel", QMessageBox::RejectRole);
        msg.exec();

        if (msg.clickedButton() == stashBtn) {
            // Stash then remove
            removeWorktree(path, false, true);
        } else if (msg.clickedButton() == forceBtn) {
            // Force remove
            removeWorktree(path, true, false);
        }
        // Cancel does nothing
    } else {
        // Clean - just remove
        removeWorktree(path, false, false);
    }
}

void MainWindow::removeWorktree(const QString &path, bool force, bool stashFirst) {
    if (!ensureRepoSelected())
        return;

    setBusy(true);
    showStatus("Removing worktree...", false);

    runBackgroundVoid(
        this,
        [path, force, stashFirst] {
            if (stashFirst) {
                GitRunner git;
                // stash operates on the worktree's working directory
                git.run({"stash", "push", "-u"}, path);
            }
            // Use the main repo's GitService to remove the worktree
            // We need to find the main repo path first
            GitRunner git;
            QString gitDir = git.resolveGitDir(path);
            // Check if there's a commondir to find main repo
            QFile commondir(gitDir + "/commondir");
            QString mainRepoPath;
            if (commondir.open(QIODevice::ReadOnly | QIODevice::Text)) {
                QString rel = commondir.readAll().trimmed();
                commondir.close();
                if (!rel.isEmpty()) {
                    QFileInfo fi(gitDir);
                    mainRepoPath = fi.absolutePath() + "/" + rel;
                }
            }
            if (mainRepoPath.isEmpty()) {
                // Fallback: use the path's parent or current repo
                mainRepoPath = QFileInfo(path).absolutePath();
            }
            QStringList args = {"worktree", "remove"};
            if (force) args << "--force";
            args << path;
            git.run(args, mainRepoPath);
        },
        [this, path] {
            setBusy(false);
            showStatus("Worktree removed", false);
            refreshWorktreePanel();
            // If this worktree was open as a tab, close it
            for (int i = m_repos->repositories().size() - 1; i >= 0; --i) {
                if (m_repos->repositories().at(i).path == path) {
                    m_repos->removeRepository(i);
                    break;
                }
            }
        },
        [this](const QString &e) {
            setBusy(false);
            showOpError("Remove Worktree", e);
        });
}

void MainWindow::onLockWorktree(const QString &path) {
    if (!ensureRepoSelected())
        return;

    setBusy(true);
    runBackgroundVoid(
        this,
        [path] {
            GitRunner git;
            git.run({"worktree", "lock", path}, path);
        },
        [this, path] {
            setBusy(false);
            showStatus("Worktree locked", false);
            refreshWorktreePanel();
        },
        [this](const QString &e) { setBusy(false); showOpError("Lock Worktree", e); });
}

void MainWindow::onUnlockWorktree(const QString &path) {
    if (!ensureRepoSelected())
        return;

    setBusy(true);
    runBackgroundVoid(
        this,
        [path] {
            GitRunner git;
            git.run({"worktree", "unlock", path}, path);
        },
        [this, path] {
            setBusy(false);
            showStatus("Worktree unlocked", false);
            refreshWorktreePanel();
        },
        [this](const QString &e) { setBusy(false); showOpError("Unlock Worktree", e); });
}

void MainWindow::onOpenWorktree(const QString &path) {
    // Open worktree in a new window by adding it as a repository
    m_repos->addRepository(path);
}

void MainWindow::onTabMergeBackRequested(int repoIndex) {
    const RepositoryEntry r = m_repos->repositories().at(repoIndex);
    onMergeBackWorktree(r.path);
}
