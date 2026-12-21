#pragma once

#include <QJsonObject>
#include <QList>
#include <QMap>
#include <QString>
#include <QStringList>

// Token vault compatible with the Electron client's tokens.json fallback
// shape: { "host:account": { host, account, token_plain, type, provider,
// refresh_token, expires_at, label? } }. Plain JSON so existing tokens.json
// files from the Electron client keep working.
//
// Several named profiles may share a host. `account` is the stable internal id
// (vault key suffix) and `label` the user-facing name; renaming a profile only
// rewrites `label`, never the id or the token. Entries without a label (legacy
// single-account installs) surface with label == the account id.
class AuthStore {
public:
    struct TokenRecord {
        QString token;
        QString provider;
        QString refreshToken;
        qint64 expiresAt = 0;
        QString label; // effective display label (falls back to the account id)
    };

    struct AccountInfo {
        QString host;
        QString provider;
        QString account; // stable internal id (vault key suffix)
        QString label;
        bool linked = false;
    };

    struct ProviderInfo {
        QString key;   // "github"
        QString host;  // "github.com"
        QString label; // "GitHub"
    };

    struct HostAccounts {
        QString host;
        QString provider;
        QStringList accounts;
    };

    explicit AuthStore(const QString &vaultPath = {});

    // --- named accounts ------------------------------------------------

    // Creates an unlinked placeholder profile. Returns the new internal id, or
    // an empty string plus a human-readable error when the label is empty or
    // already used by another profile on the same host (case-insensitive).
    QString createAccount(const QString &host, const QString &provider, const QString &label,
                          QString *error = nullptr);

    // Renames a profile: label only, id and token untouched. Fails when the
    // label is empty or another profile on the host already uses it.
    bool renameAccount(const QString &host, const QString &account, const QString &label,
                       QString *error = nullptr);

    // Clears the token/refresh/expiry but keeps the profile for re-linking.
    bool unlinkAccount(const QString &host, const QString &account);

    // Removes the profile and its token entirely.
    bool deleteAccount(const QString &host, const QString &account);

    // All profiles, linked and unlinked, sorted by provider (github,
    // bitbucket, gitlab) then label.
    QList<AccountInfo> listAccountInfos() const;

    // Legacy views: linked accounts only, ordered by label. Unlinked
    // placeholders never shadow real tokens in git operations.
    QStringList accountsForHost(const QString &host) const;
    QList<HostAccounts> listAccounts() const;

    // --- tokens ---------------------------------------------------------

    // Saves/overwrites a token. When the profile already exists its chosen
    // label is preserved (token-refresh callbacks don't pass one).
    bool saveOAuth(const QString &host, const QString &provider, const QString &account,
                   const QString &token, const QString &refreshToken = {},
                   qint64 expiresAt = 0);
    TokenRecord loadToken(const QString &host, const QString &account) const;
    bool deleteToken(const QString &host, const QString &account);
    bool deleteAllForHost(const QString &host);

    static bool isExpiringSoon(qint64 expiresAt, qint64 skewMs = 60000);

    // --- provider catalog ------------------------------------------------

    static QList<ProviderInfo> knownProviders();
    // Only providers with both a client id and a client secret configured
    // (AppConfig / .env).
    static QList<ProviderInfo> enabledProviders();
    static ProviderInfo providerByKey(const QString &key);
    static ProviderInfo providerByHost(const QString &host);
    static QString providerLabel(const QString &provider);
    static QString hostForProvider(const QString &provider);
    static bool isKnownProvider(const QString &provider);
    static bool providerCredentialsConfigured(const QString &provider);

private:
    struct EntryView {
        QString key;
        QString host;
        QString account;
        QString label;
        QString provider;
        bool linked = false;
    };

    QString m_path;
    bool m_includeLegacyFallbacks = false;
    QJsonObject readVault() const;
    bool writeVault(const QJsonObject &vault) const;
    static QString keyOf(const QString &host, const QString &account);
    static EntryView viewForEntry(const QString &key, const QJsonObject &entry);
    static int providerRank(const QString &provider);
    static bool sameLabel(const QString &a, const QString &b);
    static QString setError(QString *error, const QString &message);
};
