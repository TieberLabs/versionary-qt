#pragma once

#include <QDialog>
#include <QList>
#include <QString>

#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>

#include "core/AuthStore.h"

// Dialog used by Settings -> Accounts -> Add account. Asks for a local display
// name and picks which OAuth provider to link; the browser sign-in follows
// immediately after the profile is created.
class AddAccountDialog : public QDialog {
    Q_OBJECT
public:
    explicit AddAccountDialog(QWidget *parent = nullptr);
    explicit AddAccountDialog(const QList<AuthStore::ProviderInfo> &providers,
                              QWidget *parent = nullptr);

    QString name() const { return m_nameEdit->text().trimmed(); }
    QString providerKey() const;
    QString host() const { return AuthStore::hostForProvider(providerKey()); }

    QLineEdit *nameEdit() const { return m_nameEdit; }
    QComboBox *providerCombo() const { return m_providerCombo; }
    QPushButton *okButton() const { return m_ok; }

private:
    void accept() override;
    void updateOkState();

    QLineEdit *m_nameEdit = nullptr;
    QComboBox *m_providerCombo = nullptr;
    QLabel *m_hint = nullptr;
    QLabel *m_error = nullptr;
    QPushButton *m_ok = nullptr;
    QList<AuthStore::ProviderInfo> m_providers;
};
