#pragma once

#include <QDialog>
#include <QString>
#include <QVector>

#include "core/AuthStore.h"

class AuthStore;
class ApiClient;
class IdentityStore;
class OAuthClient;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QTimer;
class QWidget;
class SshStore;
class ThemeManager;

// Settings window. Mirrors the /settings AuthPanel route: git identity,
// theme, OAuth accounts (GitHub/Bitbucket/GitLab) and SSH keys.
class SettingsDialog : public QDialog {
    Q_OBJECT
public:
    explicit SettingsDialog(AuthStore *auth, ApiClient *api, IdentityStore *identity,
                            OAuthClient *oauth, SshStore *ssh, ThemeManager *themes,
                            const QString &repoPath, QWidget *parent = nullptr);

    // Button that opens the AddAccountDialog (also used by tests).
    QPushButton *addAccountButton() const { return m_addAccountButton; }

private slots:
    void saveIdentity();
    void reloadIdentity();
    QString identityRepoScope() const;
    void browseSshKey(bool repoScope);
    void saveSshKey(bool repoScope, const QString &path);
    void refreshStatuses();

private:
    struct AccountRow {
        QWidget *widget = nullptr;
        QLabel *status = nullptr;
        QPushButton *connectButton = nullptr;
        AuthStore::AccountInfo info;
    };

    void setupIdentityTab(QWidget *tab);
    void setupAccountsTab(QWidget *tab);
    void setupSshTab(QWidget *tab);
    void setupThemeTab(QWidget *tab);

    void rebuildAccounts();
    void syncSshFields();
    AccountRow *findRow(const QString &host, const QString &accountId);
    QWidget *rowWidgetFor(const QString &host, const QString &accountId) const;
    void renderRow(AccountRow &row);
    QString statusText(const AuthStore::AccountInfo &info) const;
    bool providerAvailable(const QString &provider) const;

    void addAccount();
    void connectAccount(const QString &host, const QString &accountId);
    void disconnectAccount(const QString &host, const QString &accountId);
    void renameAccount(const QString &host, const QString &accountId);
    void removeAccount(const QString &host, const QString &accountId);

    AuthStore *m_auth;
    ApiClient *m_api;
    IdentityStore *m_identity;
    OAuthClient *m_oauth;
    SshStore *m_ssh;
    ThemeManager *m_themes;
    QString m_repoPath;

    class QLineEdit *m_nameEdit = nullptr;
    class QLineEdit *m_emailEdit = nullptr;
    class QLabel *m_identityState = nullptr;
    class QComboBox *m_identityScope = nullptr;
    class QLineEdit *m_globalKey = nullptr;
    class QLineEdit *m_repoKey = nullptr;
    class QLabel *m_agentLabel = nullptr;
    QTimer *m_identityTimer = nullptr;

    QWidget *m_accountsContainer = nullptr;
    class QVBoxLayout *m_accountsLayout = nullptr;
    QPushButton *m_addAccountButton = nullptr;
    QVector<AccountRow> m_rows;
};
