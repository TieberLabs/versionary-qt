#pragma once

#include <QDialog>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QCheckBox>
#include <QStringList>

class MergeBackDialog : public QDialog {
    Q_OBJECT
public:
    enum Strategy { Merge, Rebase, Squash, FastForwardOnly };

    explicit MergeBackDialog(const QString &worktreePath, const QStringList &targetBranches, QWidget *parent = nullptr);
    ~MergeBackDialog() override = default;

    QString sourceBranch() const;
    QString targetBranch() const;
    Strategy strategy() const;
    bool deleteAfterMerge() const;
    bool abortOnConflict() const;

signals:
    void accepted(const QString &sourceBranch, const QString &targetBranch, Strategy strategy, bool deleteAfterMerge, bool abortOnConflict);

private:
    QComboBox *m_sourceCombo = nullptr;
    QComboBox *m_targetCombo = nullptr;
    QComboBox *m_strategyCombo = nullptr;
    QCheckBox *m_deleteAfterMerge = nullptr;
    QCheckBox *m_abortOnConflict = nullptr;
    QDialogButtonBox *m_buttons = nullptr;

    void setupUi(const QString &worktreePath, const QStringList &targetBranches);

public:
    void setSourceBranch(const QString &branch);
};