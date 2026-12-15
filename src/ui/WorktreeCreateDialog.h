#pragma once

#include <QDialog>
#include <QComboBox>
#include <QLineEdit>
#include <QCheckBox>
#include <QDialogButtonBox>
#include <QStringList>

class WorktreeCreateDialog : public QDialog {
    Q_OBJECT
public:
    explicit WorktreeCreateDialog(const QStringList &branches, const QStringList &tags, QWidget *parent = nullptr);
    ~WorktreeCreateDialog() override = default;

    QString destinationPath() const;
    QString sourceRef() const;
    bool newBranch() const;
    QString startPoint() const;
    bool checkout() const;

signals:
    void accepted(const QString &destination, const QString &source, bool newBranch, const QString &startPoint, bool checkout);

private:
    QComboBox *m_sourceCombo = nullptr;
    QLineEdit *m_branchEdit = nullptr;
    QLineEdit *m_destEdit = nullptr;
    QCheckBox *m_newBranchCheck = nullptr;
    QCheckBox *m_checkoutCheck = nullptr;
    QDialogButtonBox *m_buttons = nullptr;

    void setupUi(const QStringList &branches, const QStringList &tags);
};