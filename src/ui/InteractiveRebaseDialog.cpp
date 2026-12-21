#include "InteractiveRebaseDialog.h"

#include <QComboBox>
#include <QDateTime>
#include <QDropEvent>
#include <QInputDialog>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QWidget>
#include <QFileDevice>

#include <functional>

// List widget that reports reorderings so the canonical todo list can be
// resynced after an internal drag-and-drop move.
class TodoListWidget : public QListWidget {
public:
    std::function<void()> onMoved;

    explicit TodoListWidget(QWidget *parent = nullptr) : QListWidget(parent) {
        setObjectName("rebaseTodoList");
        setDragDropMode(QAbstractItemView::InternalMove);
        setDragEnabled(true);
        setDefaultDropAction(Qt::MoveAction);
        setSelectionMode(QAbstractItemView::SingleSelection);
        setVerticalScrollMode(ScrollPerPixel);
        setAlternatingRowColors(false);
    }

protected:
    void dropEvent(QDropEvent *event) override {
        QListWidget::dropEvent(event);
        if (onMoved)
            onMoved();
    }
};

// One todo row: action combo, abbreviated sha, date/author and subject.
class TodoRow : public QWidget {
public:
    TodoRow(const Rebase::TodoEntry &entry, const CommitInfo *commit, QWidget *parent = nullptr)
        : QWidget(parent), m_combo(new QComboBox(this)) {
        auto *layout = new QHBoxLayout(this);
        layout->setContentsMargins(8, 2, 8, 2);
        layout->setSpacing(8);

        m_combo->addItem("pick", static_cast<int>(Rebase::Action::Pick));
        m_combo->addItem("reword", static_cast<int>(Rebase::Action::Reword));
        m_combo->addItem("squash", static_cast<int>(Rebase::Action::Squash));
        m_combo->addItem("fixup", static_cast<int>(Rebase::Action::Fixup));
        m_combo->addItem("drop", static_cast<int>(Rebase::Action::Drop));
        m_combo->setFixedWidth(88);
        m_combo->setCurrentIndex(indexForAction(entry.action));
        layout->addWidget(m_combo);

        m_sha = new QLabel(entry.shortOid, this);
        m_sha->setFixedWidth(64);
        m_sha->setToolTip(entry.oid);
        layout->addWidget(m_sha);

        QString meta;
        if (commit) {
            meta = commit->dateString();
            if (!commit->author.name.isEmpty())
                meta += "  ·  " + commit->author.name;
        }
        m_meta = new QLabel(meta, this);
        m_meta->setFixedWidth(240);
        if (commit) {
            m_meta->setToolTip(QString("%1 <%2>\n%3\n%4")
                                   .arg(commit->author.name,
                                        commit->author.email,
                                        QDateTime::fromSecsSinceEpoch(commit->author.timestamp)
                                            .toString("yyyy-MM-dd HH:mm"),
                                        entry.oid));
        }
        layout->addWidget(m_meta);

        m_message = new QLabel(entry.message, this);
        m_message->setWordWrap(false);
        m_message->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
        QString tooltip = entry.message;
        if (commit) {
            tooltip += QString("\n\n%1 <%2>\n%3\n%4")
                           .arg(commit->author.name,
                                commit->author.email,
                                QDateTime::fromSecsSinceEpoch(commit->author.timestamp)
                                    .toString("yyyy-MM-dd HH:mm"),
                                entry.oid);
        }
        if (entry.action == Rebase::Action::Reword && !entry.rewordMessage.isEmpty()
            && entry.rewordMessage != entry.message) {
            tooltip += "\n\nNew message:\n" + entry.rewordMessage;
        }
        m_message->setToolTip(tooltip);
        layout->addWidget(m_message, 1);

        setFixedHeight(40);
    }

    QComboBox *combo() const { return m_combo; }

    static int indexForAction(Rebase::Action action) {
        switch (action) {
        case Rebase::Action::Reword: return 1;
        case Rebase::Action::Squash: return 2;
        case Rebase::Action::Fixup: return 3;
        case Rebase::Action::Drop: return 4;
        case Rebase::Action::Pick:
        default: return 0;
        }
    }

private:
    QComboBox *m_combo;
    QLabel *m_sha = nullptr;
    QLabel *m_meta = nullptr;
    QLabel *m_message = nullptr;
};

InteractiveRebaseDialog::InteractiveRebaseDialog(const QList<CommitInfo> &commits,
                                                 const QHash<QString, QString> &fullMessages,
                                                 QWidget *parent)
    : QDialog(parent), m_commits(commits), m_fullMessages(fullMessages) {
    setWindowTitle(tr("Interactive Rebase"));
    setMinimumSize(780, 540);

    m_commitsByOid.reserve(m_commits.size());
    for (const CommitInfo &commit : m_commits)
        m_commitsByOid.insert(commit.oid, commit);

    // The base is the parent of the oldest selected commit. It must not be
    // recomputed from the edited todo: reordering or dropping the oldest commit
    // still has to replay onto that same base.
    if (!m_commits.isEmpty() && !m_commits.first().parents.isEmpty())
        m_base = m_commits.first().parents.first();

    // generateTodoList expects chronological (oldest-first) input.
    m_entries = Rebase::generateTodoList(m_commits);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(12, 12, 12, 12);

    auto *title = new QLabel(tr("Interactive Rebase"), this);
    QFont titleFont = title->font();
    titleFont.setBold(true);
    titleFont.setPointSize(titleFont.pointSize() + 2);
    title->setFont(titleFont);
    layout->addWidget(title);

    auto *hint = new QLabel(
        tr("Drag rows to reorder or use Move Up/Down. squash/fixup fold this commit "
           "into the previous one; drop removes it. Use Edit Message… to change a "
           "reworded commit's message."),
        this);
    hint->setWordWrap(true);
    hint->setProperty("class", "muted");
    layout->addWidget(hint);

    m_list = new TodoListWidget(this);
    m_list->onMoved = [this] { syncEntriesFromRows(); };
    // Keep Move Up/Down/Drop/Edit Message in sync with the current row.
    connect(m_list, &QListWidget::currentRowChanged, this, [this] { updateStatus(); });
    layout->addWidget(m_list, 1);

    m_summary = new QLabel(this);
    m_summary->setWordWrap(true);
    layout->addWidget(m_summary);

    m_warning = new QLabel(this);
    m_warning->setWordWrap(true);
    m_warning->setStyleSheet("color: #b26a00;");
    m_warning->setVisible(false);
    layout->addWidget(m_warning);

    m_error = new QLabel(this);
    m_error->setWordWrap(true);
    m_error->setStyleSheet("color: #c0392b;");
    m_error->setVisible(false);
    layout->addWidget(m_error);

    auto *buttons = new QHBoxLayout;
    buttons->setContentsMargins(0, 0, 0, 0);
    m_upBtn = new QPushButton(tr("Move Up"), this);
    m_upBtn->setObjectName("moveUpButton");
    m_downBtn = new QPushButton(tr("Move Down"), this);
    m_downBtn->setObjectName("moveDownButton");
    m_dropBtn = new QPushButton(tr("Drop Selected"), this);
    m_dropBtn->setObjectName("dropButton");
    m_messageBtn = new QPushButton(tr("Edit Message…"), this);
    m_messageBtn->setObjectName("editMessageButton");
    m_resetBtn = new QPushButton(tr("Reset to Original"), this);
    m_resetBtn->setObjectName("resetButton");
    for (QPushButton *button : {m_upBtn, m_downBtn, m_dropBtn, m_messageBtn, m_resetBtn})
        buttons->addWidget(button);
    buttons->addStretch();
    m_rebaseBtn = new QPushButton(tr("Rebase…"), this);
    m_rebaseBtn->setObjectName("rebaseButton");
    m_rebaseBtn->setDefault(true);
    m_rebaseBtn->setProperty("class", "primary");
    buttons->addWidget(m_rebaseBtn);
    auto *cancel = new QPushButton(tr("Cancel"), this);
    buttons->addWidget(cancel);
    layout->addLayout(buttons);

    connect(m_upBtn, &QPushButton::clicked, this, [this] { moveCurrent(-1); });
    connect(m_downBtn, &QPushButton::clicked, this, [this] { moveCurrent(1); });
    connect(m_dropBtn, &QPushButton::clicked, this, [this] { dropCurrent(); });
    connect(m_messageBtn, &QPushButton::clicked, this, &InteractiveRebaseDialog::editCurrentMessage);
    connect(m_resetBtn, &QPushButton::clicked, this, [this] { resetEntries(); });
    connect(m_rebaseBtn, &QPushButton::clicked, this, &QDialog::accept);
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);

    rebuildRows();
    updateStatus();
}

void InteractiveRebaseDialog::rebuildRows() {
    m_list->clear();
    for (int row = 0; row < m_entries.size(); ++row) {
        auto *item = new QListWidgetItem(m_list);
        item->setSizeHint(QSize(0, 40));
        item->setData(Qt::UserRole, QVariant::fromValue(m_entries[row]));

        const auto it = m_commitsByOid.constFind(m_entries[row].oid);
        const CommitInfo *commit = it != m_commitsByOid.constEnd() ? &(*it) : nullptr;
        auto *rowWidget = new TodoRow(m_entries[row], commit, m_list);
        m_list->setItemWidget(item, rowWidget);

        auto *combo = rowWidget->combo();
        connect(combo, &QComboBox::currentIndexChanged, this, [this] { syncEntriesFromRows(); });
    }
}

void InteractiveRebaseDialog::syncEntriesFromRows() {
    Rebase::TodoList entries;
    entries.reserve(m_list->count());
    for (int row = 0; row < m_list->count(); ++row) {
        QListWidgetItem *item = m_list->item(row);
        Rebase::TodoEntry entry = item->data(Qt::UserRole).value<Rebase::TodoEntry>();
        if (QWidget *widget = m_list->itemWidget(item)) {
            if (auto *combo = widget->findChild<QComboBox *>())
                entry.action = static_cast<Rebase::Action>(combo->currentData().toInt());
        }
        // A newly selected Reword starts from the original full message so the
        // body is preserved; Edit Message… replaces it.
        if (entry.action == Rebase::Action::Reword && entry.rewordMessage.isEmpty()) {
            const auto it = m_fullMessages.constFind(entry.oid);
            entry.rewordMessage = it != m_fullMessages.constEnd() ? *it : entry.message;
        }
        entries.append(entry);
    }
    m_entries = entries;
    updateStatus();
}

void InteractiveRebaseDialog::updateStatus() {
    const auto validation = Rebase::validateTodoList(m_entries);
    m_error->setText(validation.valid ? QString() : validation.errorMessage);
    m_error->setVisible(!validation.valid);

    int folded = 0;
    int dropped = 0;
    for (const Rebase::TodoEntry &entry : m_entries) {
        if (entry.action == Rebase::Action::Squash || entry.action == Rebase::Action::Fixup)
            ++folded;
        if (entry.action == Rebase::Action::Drop)
            ++dropped;
    }
    QString summary = tr("%1 commit(s) · %2 folded · %3 dropped")
                          .arg(m_entries.size())
                          .arg(folded)
                          .arg(dropped);
    summary += tr(" · base %1").arg(m_base.isEmpty() ? tr("none") : m_base.left(7));
    m_summary->setText(summary);

    bool contiguous = m_commits.size() < 2;
    for (int i = 1; i < m_commits.size() && contiguous; ++i) {
        if (m_commits[i].parents.isEmpty()
            || m_commits[i].parents.first() != m_commits[i - 1].oid)
            contiguous = false;
    }
    m_warning->setVisible(!contiguous);
    if (!contiguous)
        m_warning->setText(tr("Selection is not contiguous: commits between the oldest and "
                             "newest selected commits are not included and will be skipped."));

    const int row = m_list->currentRow();
    m_upBtn->setEnabled(row > 0);
    m_downBtn->setEnabled(row >= 0 && row < m_entries.size() - 1);
    m_dropBtn->setEnabled(row >= 0);
    m_messageBtn->setEnabled(row >= 0 && row < m_entries.size()
                            && m_entries[row].action == Rebase::Action::Reword);
    m_rebaseBtn->setEnabled(validation.valid && !m_base.isEmpty());
}

void InteractiveRebaseDialog::moveCurrent(int direction) {
    const int row = m_list->currentRow();
    if (row < 0)
        return;
    const int target = row + direction;
    if (target < 0 || target >= m_entries.size())
        return;
    m_entries.move(row, target);
    rebuildRows();
    m_list->setCurrentRow(target);
    updateStatus();
}

void InteractiveRebaseDialog::dropCurrent() {
    const int row = m_list->currentRow();
    if (row < 0)
        return;
    if (QWidget *widget = m_list->itemWidget(m_list->item(row))) {
        if (auto *combo = widget->findChild<QComboBox *>())
            combo->setCurrentIndex(TodoRow::indexForAction(Rebase::Action::Drop));
    }
    syncEntriesFromRows();
}

void InteractiveRebaseDialog::resetEntries() {
    m_entries = Rebase::generateTodoList(m_commits);
    rebuildRows();
    m_list->setCurrentRow(0);
    updateStatus();
}

void InteractiveRebaseDialog::setRewordMessage(int row, const QString &newMessage) {
    if (row < 0 || row >= m_entries.size())
        return;
    if (m_entries[row].action != Rebase::Action::Reword)
        return;
    m_entries[row].rewordMessage = newMessage;
    const int newline = newMessage.indexOf('\n');
    m_entries[row].message = newline >= 0 ? newMessage.left(newline) : newMessage;
    rebuildRows();
    m_list->setCurrentRow(row);
    updateStatus();
}

void InteractiveRebaseDialog::editCurrentMessage() {
    const int row = m_list->currentRow();
    if (row < 0)
        return;
    if (m_entries[row].action != Rebase::Action::Reword) {
        QMessageBox::information(this, tr("Edit Message"),
                                 tr("Select Reword on a commit to edit its message."));
        return;
    }
    const QString current = m_entries[row].rewordMessage.isEmpty()
                                ? m_entries[row].message
                                : m_entries[row].rewordMessage;
    bool accepted = false;
    const QString text = QInputDialog::getMultiLineText(
        this, tr("Edit Commit Message"),
        tr("New message for %1:").arg(m_entries[row].shortOid), current, &accepted);
    if (!accepted)
        return;
    setRewordMessage(row, text);
}

bool InteractiveRebaseDialog::isValid() const {
    if (m_base.isEmpty())
        return false;
    return Rebase::validateTodoList(m_entries).valid;
}

void InteractiveRebaseDialog::accept() {
    if (!isValid()) {
        const auto validation = Rebase::validateTodoList(m_entries);
        const QString message = m_base.isEmpty()
                                    ? tr("The oldest selected commit has no parent, so there "
                                         "is no rebase base.")
                                    : validation.errorMessage;
        QMessageBox::warning(this, tr("Cannot rebase"), message);
        return;
    }
    QDialog::accept();
}