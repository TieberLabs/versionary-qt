#include "HistoryWidget.h"
#include "AsyncHelper.h"
#include "CheckoutPrompt.h"
#include "ConflictDialog.h"
#include "DiffViewer.h"
#include "HistoryDelegate.h"
#include "InteractiveRebaseDialog.h"
#include "RepoManager.h"
#include "SideBySideViewer.h"
#include "git/DiffPatch.h"
#include "git/GitService.h"
#include "models/CommitGraph.h"
#include "models/CommitLogModel.h"

#include <QAbstractItemView>
#include <QAction>
#include <QHBoxLayout>
#include <QApplication>
#include <QButtonGroup>
#include <QCheckBox>
#include <QClipboard>
#include <QHash>
#include <QInputDialog>
#include <QItemSelectionModel>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollBar>
#include <QSet>
#include <QSettings>
#include <QSplitter>
#include <QStackedWidget>
#include <QTextEdit>
#include <QTimer>
#include <QVBoxLayout>
#include <QDateTime>
#include <algorithm>

namespace {
// Cherry-pick/rebase failures only need the resolve-conflicts hint when the
// error itself doesn't already carry it (conflict errors do).
QString withConflictHint(const QString &e) {
    if (e.contains("conflict", Qt::CaseInsensitive))
        return e;
    return e + "\nResolve conflicts in Changes, then Continue.";
}

// Git state probed after a failed history operation: whether an operation is
// in progress and which files it left conflicted.
struct ConflictProbe {
    OperationState state;
    QStringList files;
};

// Git state after resuming a paused operation with its continue step.
struct ContinueProbe {
    OperationState state;
};
} // namespace

HistoryWidget::HistoryWidget(GitService *git, RepoManager *repos, QWidget *parent)
    : QWidget(parent), m_git(git), m_repos(repos) {
    // Plain QWidgets only paint stylesheet backgrounds/borders with this.
    setAttribute(Qt::WA_StyledBackground, true);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(8, 8, 8, 8);
    auto *topRow = new QHBoxLayout();
    m_scopeBranch = new QPushButton("Branch", this);
    m_scopeBranch->setCheckable(true);
    m_scopeAll = new QPushButton("All", this);
    m_scopeAll->setCheckable(true);
    auto *scopeGroup = new QButtonGroup(this);
    scopeGroup->addButton(m_scopeBranch);
    scopeGroup->addButton(m_scopeAll);
    m_scopeBranch->setChecked(true);
    topRow->addWidget(m_scopeBranch);
    topRow->addWidget(m_scopeAll);
    m_search = new QLineEdit(this);
    m_search->setPlaceholderText("Search message, author, sha…");
    m_search->setClearButtonEnabled(true);
    topRow->addWidget(m_search, 1);
    auto *tagBtn = new QPushButton("Create tag", this);
    auto *checkoutBtn = new QPushButton("Checkout commit", this);
    auto *rebaseBtn = new QPushButton("Interactive Rebase…", this);
    rebaseBtn->setObjectName("interactiveRebaseButton");
    topRow->addWidget(tagBtn);
    topRow->addWidget(checkoutBtn);
    topRow->addWidget(rebaseBtn);
    layout->addLayout(topRow);
    m_emptyLabel = new QLabel("No commits yet.", this);
    m_emptyLabel->setProperty("class", "muted");
    m_emptyLabel->setAlignment(Qt::AlignCenter);
    m_emptyLabel->setVisible(false);
    layout->addWidget(m_emptyLabel);

    auto *splitter = new QSplitter(Qt::Horizontal, this);
    splitter->setObjectName("HistorySplitter");
    m_log = new QListView(splitter);
    m_log->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_log->setUniformItemSizes(true);
    m_log->setMouseTracking(true);
    m_log->setContextMenuPolicy(Qt::CustomContextMenu);
    m_model = new CommitLogModel(this);
    m_model->setLoader([this](int skip, int limit, const QString &q) {
        return loadPage(skip, limit, q);
    });
    m_log->setModel(m_model);
    m_delegate = new HistoryDelegate(this);
    m_log->setItemDelegate(m_delegate);

    auto *right = new QWidget(splitter);
    auto *rightLayout = new QVBoxLayout(right);
    rightLayout->setContentsMargins(0, 0, 0, 0);
    m_details = new QTextEdit(right);
    m_details->setReadOnly(true);
    m_details->setMaximumHeight(160);
    m_files = new QListWidget(right);
    m_files->setMaximumHeight(140);
    auto *diffHeader = new QHBoxLayout();
    m_diffFileLabel = new QLabel("No file selected", right);
    m_diffFileLabel->setProperty("class", "muted");
    m_diffFileLabel->setTextFormat(Qt::RichText); // totals render green/red
    m_diffFileLabel->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    diffHeader->addWidget(m_diffFileLabel);
    diffHeader->addStretch();
    m_viewUnifiedBtn = new QPushButton("Unified", right);
    m_viewUnifiedBtn->setCheckable(true);
    m_viewUnifiedBtn->setToolTip("Unified diff view");
    m_viewSideBtn = new QPushButton("Side-by-side", right);
    m_viewSideBtn->setCheckable(true);
    m_viewSideBtn->setToolTip("Side-by-side diff view");
    auto *viewGroup = new QButtonGroup(this);
    viewGroup->addButton(m_viewUnifiedBtn);
    viewGroup->addButton(m_viewSideBtn);
    diffHeader->addWidget(m_viewUnifiedBtn);
    diffHeader->addWidget(m_viewSideBtn);
    m_wrapBox = new QCheckBox("Wrap", right);
    m_wrapBox->setToolTip("Wrap long diff lines");
    diffHeader->addWidget(m_wrapBox);
    m_ignoreWsBox = new QCheckBox("Ignore ws", right);
    m_ignoreWsBox->setToolTip("Hide whitespace-only changes (-w)");
    diffHeader->addWidget(m_ignoreWsBox);
    m_diffStack = new QStackedWidget(right);
    m_diff = new DiffViewer(right);
    m_diff->setLineSelectionEnabled(false);
    m_sideDiff = new SideBySideViewer(right);
    m_diffStack->addWidget(m_diff);
    m_diffStack->addWidget(m_sideDiff);
    rightLayout->addWidget(m_details);
    rightLayout->addWidget(m_files);
    rightLayout->addLayout(diffHeader);
    rightLayout->addWidget(m_diffStack, 1);
    splitter->addWidget(m_log);
    splitter->addWidget(right);
    splitter->setStretchFactor(0, 1);
    splitter->setStretchFactor(1, 2);
    layout->addWidget(splitter, 1);

    auto *debounce = new QTimer(this);
    debounce->setSingleShot(true);
    debounce->setInterval(400);
    connect(m_search, &QLineEdit::textEdited, debounce, qOverload<>(&QTimer::start));
    connect(debounce, &QTimer::timeout, this, [&] {
        m_model->reload(m_search->text());
        updateEmptyLabel();
    });
    connect(m_log->selectionModel(), &QItemSelectionModel::currentChanged, this,
            &HistoryWidget::onCommitSelected);
    connect(m_log, &QListView::doubleClicked, this, &HistoryWidget::checkoutSelected);
    connect(m_log, &QListView::customContextMenuRequested, this,
            &HistoryWidget::showContextMenu);
    connect(m_scopeBranch, &QPushButton::clicked, this, [&] {
        m_showAll = false;
        updateScopeButtons();
        refresh();
    });
    connect(m_scopeAll, &QPushButton::clicked, this, [&] {
        m_showAll = true;
        updateScopeButtons();
        refresh();
    });
    auto rebuildGraph = [&] {
        rebuildRows();
        updateEmptyLabel();
    };
    connect(m_model, &QAbstractItemModel::rowsInserted, this, rebuildGraph);
    connect(m_model, &QAbstractItemModel::rowsRemoved, this, rebuildGraph);
    connect(m_model, &QAbstractItemModel::modelReset, this, rebuildGraph);
    connect(m_model, &QAbstractItemModel::layoutChanged, this, rebuildGraph);
    connect(m_files, &QListWidget::itemClicked, this, &HistoryWidget::onHistoryFileSelected);
    connect(m_viewUnifiedBtn, &QPushButton::clicked, this, &HistoryWidget::setUnifiedView);
    connect(m_viewSideBtn, &QPushButton::clicked, this, &HistoryWidget::setSideBySideView);
    connect(m_wrapBox, &QCheckBox::toggled, this, [this](bool on) {
        m_diff->setLineWrapMode(on ? QPlainTextEdit::WidgetWidth : QPlainTextEdit::NoWrap);
        m_sideDiff->setWordWrap(on);
        QSettings().setValue("staging/wordWrap", on);
    });
    connect(m_ignoreWsBox, &QCheckBox::toggled, this, [this](bool on) {
        m_ignoreWs = on;
        QSettings().setValue("staging/ignoreWs", on);
        reloadCurrentDiff();
    });
    {
        // Same preference keys as the Changes tab, so the diff looks
        // identical in both places.
        const QSignalBlocker blockWrap(m_wrapBox);
        const QSignalBlocker blockWs(m_ignoreWsBox);
        m_wrapBox->setChecked(QSettings().value("staging/wordWrap", false).toBool());
        m_ignoreWs = QSettings().value("staging/ignoreWs", false).toBool();
        m_ignoreWsBox->setChecked(m_ignoreWs);
        if (QSettings().value("staging/diffView", "unified").toString() == "sidebyside")
            m_viewSideBtn->setChecked(true);
        else
            m_viewUnifiedBtn->setChecked(true);
        m_diffStack->setCurrentIndex(m_viewSideBtn->isChecked() ? 1 : 0);
        const bool wrapOn = m_wrapBox->isChecked();
        m_diff->setLineWrapMode(wrapOn ? QPlainTextEdit::WidgetWidth : QPlainTextEdit::NoWrap);
        m_sideDiff->setWordWrap(wrapOn);
    }
    connect(tagBtn, &QPushButton::clicked, this, &HistoryWidget::createTagForSelected);
    connect(checkoutBtn, &QPushButton::clicked, this, &HistoryWidget::checkoutSelected);
    connect(rebaseBtn, &QPushButton::clicked, this, &HistoryWidget::interactiveRebaseSelected);
    // NOTE: no selectionChanged connection — MainWindow refreshes us after
    // pointing GitService at the new repo (avoids stale overwrites).
}

void HistoryWidget::refresh() {
    if (m_repos->selectedPath().isEmpty()) {
        m_selectedOid.clear();
        m_currentFile.clear();
        m_details->clear();
        m_files->clear();
        m_diffFileLabel->setText("No file selected");
        m_diff->setDiff({});
        m_sideDiff->setDiff({});
        updateEmptyLabel();
        return;
    }
    // Refreshes now also run on fetch/activation. Keep the selected commit
    // and the scroll position when it still exists, so a background
    // refresh does not yank the user back to the top.
    const QString keepOid = m_selectedOid;
    const int scroll = m_log->verticalScrollBar()->value();
    updateScopeButtons();
    m_model->reload(m_search->text());
    int keepRow = -1;
    if (!keepOid.isEmpty()) {
        for (int row = 0; row < m_model->rowCount(); ++row) {
            if (m_model->data(m_model->index(row, 0), CommitLogModel::OidRole).toString()
                == keepOid) {
                keepRow = row;
                break;
            }
        }
    }
    if (keepRow >= 0) {
        m_selectedOid = keepOid;
        m_log->setCurrentIndex(m_model->index(keepRow, 0));
        m_log->verticalScrollBar()->setValue(scroll);
        updateEmptyLabel();
        return;
    }
    m_selectedOid.clear();
    m_currentFile.clear();
    m_details->clear();
    m_files->clear();
    m_diffFileLabel->setText("No file selected");
    m_diff->setDiff({});
    m_sideDiff->setDiff({});
    if (m_model->rowCount() > 0)
        m_log->setCurrentIndex(m_model->index(0, 0));
    updateEmptyLabel();
}

void HistoryWidget::setUnifiedView() {
    m_diffStack->setCurrentIndex(0);
    QSettings().setValue("staging/diffView", "unified");
}

void HistoryWidget::setSideBySideView() {
    m_diffStack->setCurrentIndex(1);
    QSettings().setValue("staging/diffView", "sidebyside");
}

void HistoryWidget::reloadCurrentDiff() {
    if (!m_currentFile.isEmpty() && !m_selectedOid.isEmpty())
        onHistoryFileSelected();
}

void HistoryWidget::updateEmptyLabel() {    const bool empty = m_model->rowCount() == 0;
    m_emptyLabel->setText(m_search->text().trimmed().isEmpty() ? "No commits yet."
                                                              : "No matching commits.");
    m_emptyLabel->setVisible(empty);
}

void HistoryWidget::jumpToHead() {
    const QList<CommitInfo> commits = m_model->allCommits();
    for (int row = 0; row < commits.size(); ++row) {
        const QStringList decos = commits.at(row).decorations;
        for (const QString &d : decos) {
            if (d.startsWith("HEAD")) {
                const QModelIndex idx = m_model->index(row, 0);
                m_log->setCurrentIndex(idx);
                m_log->scrollTo(idx);
                return;
            }
        }
    }
    emit statusMessage("HEAD commit is not in the current list.", true);
}

QString HistoryWidget::scopeRef() const {
    if (m_showAll)
        return {};
    return m_repos->headState().branch;
}

void HistoryWidget::updateScopeButtons() {
    m_scopeBranch->setChecked(!m_showAll);
    m_scopeAll->setChecked(m_showAll);
    const QString branch = m_repos->headState().branch;
    m_scopeBranch->setText(branch.isEmpty() ? "Branch" : "Branch: " + branch);
    m_scopeBranch->setProperty("class", m_showAll ? "" : "primary");
    m_scopeAll->setProperty("class", m_showAll ? "primary" : "");
    style()->unpolish(m_scopeBranch);
    style()->polish(m_scopeBranch);
    style()->unpolish(m_scopeAll);
    style()->polish(m_scopeAll);
}

QList<CommitInfo> HistoryWidget::loadPage(int skip, int limit, const QString &query) {
    static constexpr int kSearchLimit = 500;
    const QString q = query.trimmed();
    if (!q.isEmpty()) {
        // Search filters client-side (the backend --grep only matches
        // messages), so fetch the bounded result set once and page through
        // it. Without this the model would request page 2, get an empty
        // page and stop at 100 hits.
        const QString key = q + '\x1f' + m_repos->selectedPath() + '\x1f' + scopeRef();
        if (m_searchKey != key) {
            QList<CommitInfo> all =
                m_git->commitLog(0, kSearchLimit, scopeRef(), {}, m_showAll);
            all.erase(std::remove_if(all.begin(), all.end(),
                                     [&](const CommitInfo &c) {
                                         return !CommitLogModel::matchesQuery(c, q);
                                     }),
                      all.end());
            m_searchResults = all;
            m_searchKey = key;
        }
        return m_searchResults.mid(skip, limit);
    }
    return m_git->commitLog(skip, limit, scopeRef(), {}, m_showAll);
}

void HistoryWidget::rebuildRows() {
    const QList<CommitInfo> commits = m_model->allCommits();
    m_delegate->setRows(commits, CommitGraph::layout(commits));
    m_log->viewport()->update();
}

void HistoryWidget::showContextMenu(const QPoint &pos) {
    const QModelIndex idx = m_log->indexAt(pos);
    if (!idx.isValid())
        return;
    m_log->setCurrentIndex(idx);
    QMenu menu(this);
    menu.addAction("Checkout", [&] { checkoutSelected(); });
    menu.addAction("Create tag…", [&] { createTagForSelected(); });
    menu.addAction("Copy SHA", [&] {
        if (!m_selectedOid.isEmpty())
            QApplication::clipboard()->setText(m_selectedOid);
    });
    menu.addAction("Jump to HEAD", [&] { jumpToHead(); });
    menu.addSeparator();
    menu.addAction("Cherry-pick here", [&] { cherryPickSelected(); });
    menu.addAction("Revert this commit", [&] { revertSelected(); });
    menu.addAction("Rebase current branch onto this", [&] { rebaseOntoSelected(); });
    const QList<CommitInfo> selected = selectedCommitsOldestFirst();
    QAction *interactiveAction =
        menu.addAction("Interactive Rebase…", [&] { interactiveRebaseSelected(); });
    interactiveAction->setEnabled(!selected.isEmpty());
    menu.exec(m_log->viewport()->mapToGlobal(pos));
}

void HistoryWidget::cherryPickSelected() {
    if (m_selectedOid.isEmpty()) {
        emit statusMessage("Select a commit first", true);
        return;
    }
    const QString oid = m_selectedOid;
    emit busyChanged(true);
    runBackgroundVoid(
        this, [this, oid] { m_git->cherryPick(oid); },
        [this, oid] {
            emit busyChanged(false);
            refresh();
            emit branchesChanged();
            emit statusMessage("Cherry-picked " + oid.left(7), false);
        },
        [this, oid](const QString &e) {
            offerConflictRecovery(e, [this, oid] {
                emit statusMessage("Cherry-picked " + oid.left(7), false);
            });
        });
}

void HistoryWidget::revertSelected() {
    if (m_selectedOid.isEmpty()) {
        emit statusMessage("Select a commit first", true);
        return;
    }
    const QString oid = m_selectedOid;
    emit busyChanged(true);
    runBackgroundVoid(
        this, [this, oid] { m_git->revertCommit(oid); },
        [this, oid] {
            emit busyChanged(false);
            refresh();
            emit branchesChanged();
            emit statusMessage("Reverted " + oid.left(7), false);
        },
        [this](const QString &e) {
            emit busyChanged(false);
            emit statusMessage(e, true);
            refresh();
            emit branchesChanged();
        });
}

void HistoryWidget::rebaseOntoSelected() {
    if (m_selectedOid.isEmpty()) {
        emit statusMessage("Select a commit first", true);
        return;
    }
    if (QMessageBox::question(this, "Rebase",
                              "Rebase the current branch onto " + m_selectedOid.left(7)
                                  + "? (rewrites history)")
        != QMessageBox::Yes)
        return;
    const QString oid = m_selectedOid;
    emit busyChanged(true);
    runBackgroundVoid(
        this, [this, oid] { m_git->rebaseOnto(oid); },
        [this] {
            emit busyChanged(false);
            refresh();
            emit branchesChanged();
            emit statusMessage("Rebase complete.", false);
        },
        [this](const QString &e) {
            offerConflictRecovery(e, [this] {
                emit statusMessage("Rebase complete.", false);
            });
        });
}

void HistoryWidget::onCommitSelected() {
    const QModelIndex idx = m_log->currentIndex();
    if (!idx.isValid())
        return;
    m_selectedOid = m_model->data(idx, CommitLogModel::OidRole).toString();
    loadDetails(m_selectedOid);
}

void HistoryWidget::loadDetails(const QString &oid) {
    const QString path = m_repos->selectedPath();
    emit busyChanged(true);
    runBackground<CommitDetails>(
        this, [this, oid] { return m_git->commitDetails(oid); },
        [this, path, oid](const CommitDetails &d) {
            emit busyChanged(false);
            if (path != m_repos->selectedPath() || oid != m_selectedOid)
                return; // stale details for another repo/commit
            QString header = QString("%1\n%2 <%3>  %4\n%5\n\n%6")
                                 .arg(d.oid, d.author.name, d.author.email,
                                      QDateTime::fromSecsSinceEpoch(d.author.timestamp)
                                          .toString("yyyy-MM-dd hh:mm"),
                                      d.decorations.join(", "), d.body);
            m_details->setPlainText(header.trimmed());
            m_files->clear();
            for (const CommitFileChange &f : d.files) {
                QString label = f.status + "  " + f.path;
                if (!f.newPath.isEmpty())
                    label += " → " + f.newPath;
                auto *item = new QListWidgetItem(label, m_files);
                item->setData(Qt::UserRole, f.path);
            }
            m_diff->setDiff({});
            m_sideDiff->setDiff({});
            m_diffFileLabel->setText("No file selected");
        },
        [this](const QString &err) {
            emit busyChanged(false);
            emit statusMessage(err, true);
        });
}

void HistoryWidget::onHistoryFileSelected() {
    const QListWidgetItem *item = m_files->currentItem();
    if (!item || m_selectedOid.isEmpty())
        return;
    const QString path = item->data(Qt::UserRole).toString();
    const QString repo = m_repos->selectedPath();
    const QString oid = m_selectedOid;
    const bool ignoreWs = m_ignoreWs;
    m_currentFile = path;
    m_diffFileLabel->setText(path);
    runBackground<QString>(
        this, [this, path, oid, ignoreWs] {
            return m_git->commitFileDiff(oid, path, 3, -1, ignoreWs);
        },
        [this, repo, oid, path](const QString &patch) {
            if (repo != m_repos->selectedPath() || oid != m_selectedOid)
                return;
            m_diff->setDiff(patch);
            m_diff->setLanguageFromFile(path);
            m_sideDiff->setDiff(patch);
            m_sideDiff->setLanguageFromFile(path);
            const auto counts = DiffPatch::countChanges(patch);
            m_diffFileLabel->setText(DiffPatch::fileTotalLabel(path, counts.first, counts.second));
        },
        [this](const QString &err) { emit statusMessage(err, true); });
}

void HistoryWidget::createTagForSelected() {
    if (m_selectedOid.isEmpty()) {
        emit statusMessage("Select a commit first", true);
        return;
    }
    const QString name = QInputDialog::getText(this, "Create Tag", "Tag name:");
    if (name.trimmed().isEmpty())
        return;
    const QString oid = m_selectedOid;
    runBackgroundVoid(
        this, [this, oid, name] { m_git->createTag(name.trimmed(), oid); },
        [this] {
            emit statusMessage("Tag created.", false);
            refresh();
        },
        [this](const QString &e) { emit statusMessage(e, true); });
}

void HistoryWidget::checkoutSelected() {
    if (m_selectedOid.isEmpty()) {
        emit statusMessage("Select a commit first", true);
        return;
    }
    const QString oid = m_selectedOid;
    // Dirty worktree: fold the detached-HEAD confirmation into the
    // stash prompt instead of asking twice.
    bool useStash = false;
    if (GitService::hasUncommittedChanges(m_repos->selectedPath())) {
        const auto choice = CheckoutPrompt::askStashSwitch(this, oid.left(7), true);
        if (choice == CheckoutPrompt::Choice::Cancel)
            return;
        useStash = (choice == CheckoutPrompt::Choice::StashAndSwitch);
    } else if (QMessageBox::question(this, "Checkout Commit",
                                     "Check out " + oid.left(7) + "? (detached HEAD)")
               != QMessageBox::Yes) {
        return;
    }
    emit busyChanged(true);
    // headState() is computed inside the worker so that the blocking
    // `git branch --show-current` / `rev-parse` never run on the GUI thread.
    runBackground<HeadState>(
        this,
        [this, oid, useStash] {
            if (useStash)
                m_git->checkoutWithAutoStash(
                    oid, QString("Versionary auto-stash before checkout %1").arg(oid.left(7)));
            else
                m_git->checkoutRef(oid);
            return m_git->headState();
        },
        [this, useStash](const HeadState &head) {
            emit busyChanged(false);
            m_repos->setHeadState(head);
            emit branchesChanged();
            if (useStash)
                emit statusMessage("Checked out commit (changes restored)", false);
        },
        [this](const QString &e) {
            emit busyChanged(false);
            emit statusMessage(e, true);
        });
}

QList<CommitInfo> HistoryWidget::selectedCommitsOldestFirst() const {
    QSet<QString> selectedOids;
    if (QItemSelectionModel *selection = m_log->selectionModel()) {
        for (const QModelIndex &index : selection->selectedRows())
            selectedOids.insert(m_model->data(index, CommitLogModel::OidRole).toString());
    }

    // The history log is newest-first; the todo list and its base need the
    // oldest commit first (git rebase -i order).
    QList<CommitInfo> selected;
    const QList<CommitInfo> commits = m_model->allCommits();
    for (int i = commits.size() - 1; i >= 0; --i) {
        if (selectedOids.contains(commits.at(i).oid))
            selected.append(commits.at(i));
    }
    return selected;
}

void HistoryWidget::interactiveRebaseSelected() {
    const QList<CommitInfo> selected = selectedCommitsOldestFirst();
    if (selected.isEmpty()) {
        emit statusMessage("Select one or more commits first", true);
        return;
    }

    // A rebase replays everything up to HEAD, so the selection must include
    // the newest commit and form one contiguous run; otherwise commits would
    // be dropped silently.
    const QList<CommitInfo> commits = m_model->allCommits();
    QSet<QString> selectedOids;
    for (const CommitInfo &commit : selected)
        selectedOids.insert(commit.oid);

    bool validSelection = !commits.isEmpty() && selectedOids.contains(commits.first().oid);
    // The log is newest-first, so HEAD is row 0. The selection must be an
    // unbroken prefix from HEAD down to the oldest selected commit; a gap or
    // a missing HEAD would silently drop commits during the rebase.
    int lastSelected = -1;
    for (int i = 0; i < commits.size(); ++i) {
        if (selectedOids.contains(commits.at(i).oid))
            lastSelected = i;
    }
    if (lastSelected < 0) {
        validSelection = false;
    } else {
        for (int i = 0; i <= lastSelected; ++i) {
            if (!selectedOids.contains(commits.at(i).oid)) {
                validSelection = false;
                break;
            }
        }
    }
    if (!validSelection) {
        emit statusMessage(
            "Select a contiguous range that includes the newest commit (HEAD); "
            "commits outside the selection would be dropped.", true);
        return;
    }

    if (selected.first().parents.isEmpty()) {
        emit statusMessage("Cannot rebase the root commit; select commits after it.", true);
        return;
    }

    // Reword needs the full message (subject + body) to prefill the editor.
    emit busyChanged(true);
    emit statusMessage("Loading commit messages…", false);
    runBackground<QHash<QString, QString>>(
        this,
        [this, selected] {
            QHash<QString, QString> messages;
            for (const CommitInfo &commit : selected)
                messages.insert(commit.oid, m_git->commitFullMessage(commit.oid));
            return messages;
        },
        [this, selected](const QHash<QString, QString> &messages) {
            emit busyChanged(false);
            InteractiveRebaseDialog dialog(selected, messages, this);
            if (dialog.exec() != QDialog::Accepted)
                return;
            beginInteractiveRebase(dialog.todoList(), dialog.baseCommit());
        },
        [this](const QString &error) {
            emit busyChanged(false);
            emit statusMessage(error, true);
        });
}

void HistoryWidget::beginInteractiveRebase(const Rebase::TodoList &todo, const QString &baseOid) {
    const HeadState head = m_repos->headState();
    const QString branch = head.branch.isEmpty() ? tr("(detached HEAD)") : head.branch;

    QMessageBox confirm(this);
    confirm.setWindowTitle(tr("Confirm interactive rebase"));
    confirm.setIcon(QMessageBox::Question);
    confirm.setText(tr("Rebase %1 commit(s) onto %2?")
                        .arg(todo.size())
                        .arg(baseOid.left(7)));
    confirm.setInformativeText(tr("This rewrites the history of %1.\n"
                                 "Dropped commits will be removed; squash/fixup commits "
                                 "will be combined.").arg(branch));
    QStringList preview;
    for (const Rebase::TodoEntry &entry : todo)
        preview << tr("  %1 %2  %3")
                       .arg(QString(Rebase::actionToString(entry.action).toUpper()))
                       .arg(entry.shortOid)
                       .arg(entry.message);
    confirm.setDetailedText(preview.join("\n"));
    confirm.setStandardButtons(QMessageBox::Yes | QMessageBox::No);
    confirm.setDefaultButton(QMessageBox::No);
    if (confirm.exec() != QMessageBox::Yes)
        return;

    emit busyChanged(true);
    runBackgroundVoid(
        this,
        [this, baseOid, todo] { m_git->rebaseInteractive(baseOid, todo); },
        [this, baseOid, todo] {
            emit busyChanged(false);
            refresh();
            emit branchesChanged();
            showRebaseResult(baseOid, todo.size());
        },
        [this, baseOid, count = todo.size()](const QString &error) {
            offerConflictRecovery(error, [this, baseOid, count] {
                showRebaseResult(baseOid, count);
            });
        });
}

void HistoryWidget::showRebaseResult(const QString &baseOid, int count) {
    QMessageBox box(this);
    box.setWindowTitle(tr("Rebase complete"));
    box.setIcon(QMessageBox::Information);
    box.setText(tr("Rebased %1 commit(s) onto %2.").arg(count).arg(baseOid.left(7)));
    box.setInformativeText(tr("History has been rewritten. Review the result, then push "
                             "to publish it."));
    QPushButton *pushButton = box.addButton(tr("Push"), QMessageBox::AcceptRole);
    box.addButton(tr("Close"), QMessageBox::RejectRole);
    box.exec();
    if (box.clickedButton() != pushButton)
        return;
    pushAfterRebase();
}

void HistoryWidget::pushAfterRebase() {
    const bool hasUpstream = m_git->currentBranchHasUpstream();
    if (!hasUpstream) {
        if (QMessageBox::question(this, tr("Set Upstream?"),
                                  tr("This branch has no upstream. Create a new remote branch?"))
            != QMessageBox::Yes)
            return;
    }
    emit busyChanged(true);
    runBackgroundVoid(
        this,
        [this, hasUpstream] { m_git->push(!hasUpstream); },
        [this] {
            emit busyChanged(false);
            refresh();
            emit branchesChanged();
            emit statusMessage(tr("Rebased and pushed."), false);
        },
        [this](const QString &error) {
            emit busyChanged(false);
            emit statusMessage(error, true);
        });
}

void HistoryWidget::offerConflictRecovery(const QString &error,
                                          std::function<void()> onCompleted) {
    // A history operation failed. If git is mid-operation (merge/cherry-pick/
    // rebase) the failure is a conflict stop: surface the conflicted files in
    // the existing ConflictDialog and chain the operation's continue step on
    // resolution, looping until the operation completes or the user stops.
    // Anything else is reported as a plain error.
    emit busyChanged(true);
    runBackground<ConflictProbe>(
        this,
        [this] {
            ConflictProbe probe;
            probe.state = m_git->operationState();
            if (probe.state.active())
                probe.files = m_git->conflictedFiles();
            return probe;
        },
        [this, error, onCompleted](const ConflictProbe &probe) {
            emit busyChanged(false);
            refresh();
            emit branchesChanged();
            if (!probe.state.active()) {
                // Not a conflict stop (invalid todo, bad ref, ...).
                emit statusMessage(withConflictHint(error), true);
                return;
            }
            if (probe.files.isEmpty()) {
                // Paused with nothing to resolve (e.g. an emptied commit):
                // the Changes banner offers Continue/Skip/Abort.
                emit statusMessage(
                    tr("%1 is paused with no conflicted files — use Continue, "
                       "Skip or Abort in Changes.")
                        .arg(probe.state.actionName()),
                    true);
                return;
            }
            emit statusMessage(withConflictHint(error), true);
            ConflictDialog dlg(m_git, probe.files, this);
            connect(&dlg, &ConflictDialog::resolved, this,
                    [this, onCompleted] { continueRecoveredOperation(onCompleted); });
            dlg.exec();
            if (dlg.result() == QDialog::Rejected)
                emit statusMessage(
                    tr("%1 is paused — resolve the remaining files in Changes, "
                       "or Continue, Skip or Abort.")
                        .arg(probe.state.actionName()),
                    false);
        },
        [this, error](const QString &err) {
            emit busyChanged(false);
            emit statusMessage(err.isEmpty() ? error : err, true);
        });
}

void HistoryWidget::continueRecoveredOperation(std::function<void()> onCompleted) {
    // The user resolved every conflicted file in the ConflictDialog: resume
    // the paused operation. A further conflict stop re-enters the recovery
    // flow; once git has no operation left, report completion.
    emit busyChanged(true);
    runBackground<ContinueProbe>(
        this,
        [this] {
            ContinueProbe probe;
            const OperationState op = m_git->operationState();
            if (op.merging)
                m_git->mergeContinue();
            else if (op.cherryPicking)
                m_git->cherryPickContinue();
            else if (op.rebasing)
                m_git->rebaseContinue();
            probe.state = m_git->operationState();
            return probe;
        },
        [this, onCompleted](const ContinueProbe &probe) {
            emit busyChanged(false);
            refresh();
            emit branchesChanged();
            if (!probe.state.active()) {
                onCompleted();
                return;
            }
            emit statusMessage(
                tr("%1 is paused with no conflicted files — use Continue, "
                   "Skip or Abort in Changes.")
                    .arg(probe.state.actionName()),
                true);
        },
        [this, onCompleted](const QString &err) {
            // The continue step stopped again (most likely the next conflicted
            // todo entry): re-probe and reopen the dialog if needed.
            offerConflictRecovery(err, onCompleted);
        });
}
