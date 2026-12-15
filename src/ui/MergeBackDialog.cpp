#include "MergeBackDialog.h"
#include <QFileInfo>
#include <QFormLayout>
#include <QLabel>
#include <QVBoxLayout>

MergeBackDialog::MergeBackDialog(const QString &worktreePath, const QStringList &targetBranches, QWidget *parent)
    : QDialog(parent) {
    setupUi(worktreePath, targetBranches);
    setWindowTitle("Merge Worktree Back");
    resize(500, 300);
}

void MergeBackDialog::setupUi(const QString &worktreePath, const QStringList &targetBranches) {
    auto *layout = new QVBoxLayout(this);

    // Info label
    QFileInfo fi(worktreePath);
    auto *infoLabel = new QLabel(QString("Merging worktree <b>%1</b> into main repository").arg(fi.fileName()), this);
    infoLabel->setWordWrap(true);
    infoLabel->setTextFormat(Qt::RichText);
    layout->addWidget(infoLabel);

    // Source branch (from worktree)
    m_sourceCombo = new QComboBox(this);
    m_sourceCombo->setEditable(false);
    // Will be populated by caller with the worktree's current branch

    // Target branch (in main repo)
    m_targetCombo = new QComboBox(this);
    m_targetCombo->setEditable(true);
    m_targetCombo->addItems(targetBranches);

    // Strategy
    m_strategyCombo = new QComboBox(this);
    m_strategyCombo->addItem("Merge (--no-ff)", Merge);
    m_strategyCombo->addItem("Rebase", Rebase);
    m_strategyCombo->addItem("Squash", Squash);
    m_strategyCombo->addItem("Fast-forward only (--ff-only)", FastForwardOnly);

    // Options
    m_deleteAfterMerge = new QCheckBox("Delete worktree after successful merge", this);
    m_deleteAfterMerge->setChecked(false);
    m_abortOnConflict = new QCheckBox("Abort on conflict (don't leave merge in progress)", this);
    m_abortOnConflict->setChecked(true);

    // Buttons
    m_buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(m_buttons, &QDialogButtonBox::accepted, this, [this] {
        emit accepted(sourceBranch(), targetBranch(), strategy(), deleteAfterMerge(), abortOnConflict());
        accept();
    });
    connect(m_buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    // Form layout
    auto *form = new QFormLayout();
    form->addRow("Source branch:", m_sourceCombo);
    form->addRow("Target branch:", m_targetCombo);
    form->addRow("Strategy:", m_strategyCombo);
    form->addRow("", m_deleteAfterMerge);
    form->addRow("", m_abortOnConflict);
    layout->addLayout(form);
    layout->addWidget(m_buttons);
}

QString MergeBackDialog::sourceBranch() const {
    return m_sourceCombo->currentText();
}

QString MergeBackDialog::targetBranch() const {
    return m_targetCombo->currentText();
}

MergeBackDialog::Strategy MergeBackDialog::strategy() const {
    return static_cast<Strategy>(m_strategyCombo->currentData().toInt());
}

bool MergeBackDialog::deleteAfterMerge() const {
    return m_deleteAfterMerge->isChecked();
}

bool MergeBackDialog::abortOnConflict() const {
    return m_abortOnConflict->isChecked();
}

void MergeBackDialog::setSourceBranch(const QString &branch) {
    int idx = m_sourceCombo->findText(branch);
    if (idx >= 0) {
        m_sourceCombo->setCurrentIndex(idx);
    } else {
        m_sourceCombo->addItem(branch);
        m_sourceCombo->setCurrentIndex(m_sourceCombo->count() - 1);
    }
}