#include "WorktreeCreateDialog.h"
#include <QFileDialog>
#include <QFormLayout>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

WorktreeCreateDialog::WorktreeCreateDialog(const QStringList &branches, const QStringList &tags, QWidget *parent)
    : QDialog(parent) {
    setupUi(branches, tags);
    setWindowTitle("Create Worktree");
    resize(500, 300);
}

void WorktreeCreateDialog::setupUi(const QStringList &branches, const QStringList &tags) {
    auto *layout = new QVBoxLayout(this);

    // Source (branch/tag/commit)
    m_sourceCombo = new QComboBox(this);
    m_sourceCombo->setObjectName("sourceCombo");
    m_sourceCombo->setEditable(true);
    m_sourceCombo->addItems(branches);
    m_sourceCombo->addItems(tags);
    m_sourceCombo->setPlaceholderText("Branch, tag, or commit");

    // New branch checkbox
    m_newBranchCheck = new QCheckBox("Create new branch", this);
    m_newBranchCheck->setObjectName("newBranchCheck");
    m_newBranchCheck->setChecked(false);

    // Branch name (for new branch)
    m_branchEdit = new QLineEdit(this);
    m_branchEdit->setObjectName("branchEdit");
    m_branchEdit->setPlaceholderText("New branch name");
    m_branchEdit->setEnabled(false);

    connect(m_newBranchCheck, &QCheckBox::toggled, this, [this](bool checked) {
        m_branchEdit->setEnabled(checked);
        if (checked) {
            m_sourceCombo->setPlaceholderText("Start point (branch/tag/commit, default: HEAD)");
        } else {
            m_sourceCombo->setPlaceholderText("Branch, tag, or commit");
        }
    });

    // Destination path
    auto *destLayout = new QHBoxLayout();
    m_destEdit = new QLineEdit(this);
    m_destEdit->setObjectName("destEdit");
    m_destEdit->setPlaceholderText("Destination directory");
    auto *browseBtn = new QPushButton("Browse…", this);
    connect(browseBtn, &QPushButton::clicked, this, [this] {
        QString dir = QFileDialog::getExistingDirectory(this, "Select Parent Directory", QDir::homePath());
        if (!dir.isEmpty()) {
            QString branch = m_branchEdit->text().trimmed();
            if (branch.isEmpty() && !m_sourceCombo->currentText().trimmed().isEmpty()) {
                // Sanitize branch name for directory
                QString ref = m_sourceCombo->currentText().trimmed();
                ref.replace('/', '-');
                branch = ref;
            }
            if (branch.isEmpty())
                branch = "worktree";
            m_destEdit->setText(QDir(dir).filePath(branch));
        }
    });
    destLayout->addWidget(m_destEdit);
    destLayout->addWidget(browseBtn);

    // Checkout checkbox
    m_checkoutCheck = new QCheckBox("Checkout after creation", this);
    m_checkoutCheck->setObjectName("checkoutCheck");
    m_checkoutCheck->setChecked(true);

    // Buttons
    m_buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    m_buttons->button(QDialogButtonBox::Ok)->setEnabled(false);
    connect(m_buttons, &QDialogButtonBox::accepted, this, [this] {
        emit accepted(destinationPath(), sourceRef(), newBranch(), startPoint(), checkout());
        accept();
    });
    connect(m_buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    // Validation
    auto validate = [this] {
        bool ok = !m_destEdit->text().trimmed().isEmpty();
        if (m_newBranchCheck->isChecked()) {
            ok = ok && !m_branchEdit->text().trimmed().isEmpty();
        } else {
            ok = ok && !m_sourceCombo->currentText().trimmed().isEmpty();
        }
        m_buttons->button(QDialogButtonBox::Ok)->setEnabled(ok);
    };
    connect(m_destEdit, &QLineEdit::textChanged, this, validate);
    connect(m_branchEdit, &QLineEdit::textChanged, this, validate);
    connect(m_sourceCombo, &QComboBox::editTextChanged, this, validate);
    connect(m_newBranchCheck, &QCheckBox::toggled, this, validate);

    // Form layout
    auto *form = new QFormLayout();
    form->addRow("Source:", m_sourceCombo);
    form->addRow("", m_newBranchCheck);
    form->addRow("Branch name:", m_branchEdit);
    form->addRow("Destination:", destLayout);
    form->addRow("", m_checkoutCheck);
    layout->addLayout(form);
    layout->addWidget(m_buttons);
}

QString WorktreeCreateDialog::destinationPath() const {
    return m_destEdit->text().trimmed();
}

QString WorktreeCreateDialog::sourceRef() const {
    if (m_newBranchCheck->isChecked())
        return m_branchEdit->text().trimmed();
    return m_sourceCombo->currentText().trimmed();
}

bool WorktreeCreateDialog::newBranch() const {
    return m_newBranchCheck->isChecked();
}

QString WorktreeCreateDialog::startPoint() const {
    if (m_newBranchCheck->isChecked()) {
        QString ref = m_sourceCombo->currentText().trimmed();
        return ref.isEmpty() ? QString() : ref;
    }
    return QString();
}

bool WorktreeCreateDialog::checkout() const {
    return m_checkoutCheck->isChecked();
}