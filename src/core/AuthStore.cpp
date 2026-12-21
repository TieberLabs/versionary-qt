#include "AuthStore.h"
#include "AppConfig.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>

#include <algorithm>

namespace {

QStringList legacyTokenPaths(const QString &primary) {
    QStringList out;
    out << primary;
    // Electron client locations (tokens.json fallback next to userData).
    const QString home = QDir::homePath();
    out << home + "/.config/Versionary/tokens.json";
    out << home + "/.Versionary/tokens.json";
    return out;
}

// Lowercase ASCII slug: spaces/punctuation become dashes, runs collapse.
// "Work GitHub" -> "work-github"; a label with no ASCII alphanumerics yields
// an empty string so callers can fall back to a stable stem.
QString slugify(const QString &label) {
    QString slug;
    for (const QChar ch : label.trimmed().toLower()) {
        const bool alnum = (ch >= QLatin1Char('a') && ch <= QLatin1Char('z'))
            || (ch >= QLatin1Char('0') && ch <= QLatin1Char('9'));
        if (alnum) {
            slug += ch;
        } else if (!slug.isEmpty() && !slug.endsWith(QLatin1Char('-'))) {
            slug += '-';
        }
    }
    while (slug.endsWith(QLatin1Char('-')))
        slug.chop(1);
    return slug;
}

QString clientIdFor(const QString &key) {
    if (key == "github")
        return AppConfig::githubClientId();
    if (key == "bitbucket")
        return AppConfig::bitbucketClientId();
    if (key == "gitlab")
        return AppConfig::gitlabClientId();
    return {};
}

QString clientSecretFor(const QString &key) {
    if (key == "github")
        return AppConfig::githubClientSecret();
    if (key == "bitbucket")
        return AppConfig::bitbucketClientSecret();
    if (key == "gitlab")
        return AppConfig::gitlabClientSecret();
    return {};
}

} // namespace

AuthStore::AuthStore(const QString &vaultPath)
    : m_path(vaultPath.isEmpty() ? AppConfig::tokensPath() : vaultPath),
      // An explicit path (tests, alternate vaults) must never silently read the
      // user's real legacy tokens.json; only the default path gets fallbacks.
      m_includeLegacyFallbacks(vaultPath.isEmpty()) {}

QString AuthStore::keyOf(const QString &host, const QString &account) {
    return host + ":" + account;
}

bool AuthStore::isExpiringSoon(qint64 expiresAt, qint64 skewMs) {
    if (expiresAt <= 0)
        return true;
    return QDateTime::currentMSecsSinceEpoch() >= (expiresAt - skewMs);
}

QJsonObject AuthStore::readVault() const {
    const QStringList paths =
        m_includeLegacyFallbacks ? legacyTokenPaths(m_path) : QStringList{m_path};
    for (const QString &p : paths) {
        QFile f(p);
        if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
            continue;
        const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
        if (doc.isObject())
            return doc.object();
        return {};
    }
    return {};
}

bool AuthStore::writeVault(const QJsonObject &vault) const {
    AppConfig::ensureStorageDir();
    return AppConfig::writeFileAtomically(m_path, QJsonDocument(vault).toJson(QJsonDocument::Compact));
}

AuthStore::EntryView AuthStore::viewForEntry(const QString &key, const QJsonObject &entry) {
    EntryView v;
    v.key = key;
    const int colon = key.indexOf(':');
    v.host = entry.value("host").toString();
    v.account = entry.value("account").toString();
    if (v.host.isEmpty() && colon >= 0)
        v.host = key.left(colon);
    if (v.account.isEmpty() && colon >= 0)
        v.account = key.mid(colon + 1);
    v.label = entry.value("label").toString();
    if (v.label.isEmpty())
        v.label = v.account; // legacy entries: id is the display name
    v.provider = entry.value("provider").toString();
    v.linked = !entry.value("token_plain").toString().isEmpty();
    return v;
}

int AuthStore::providerRank(const QString &provider) {
    if (provider == "github")
        return 0;
    if (provider == "bitbucket")
        return 1;
    if (provider == "gitlab")
        return 2;
    return 3;
}

bool AuthStore::sameLabel(const QString &a, const QString &b) {
    return a.trimmed().compare(b.trimmed(), Qt::CaseInsensitive) == 0;
}

QString AuthStore::setError(QString *error, const QString &message) {
    if (error)
        *error = message;
    return {};
}

QList<AuthStore::AccountInfo> AuthStore::listAccountInfos() const {
    const QJsonObject vault = readVault();
    QList<AccountInfo> out;
    for (const QString &key : vault.keys()) {
        const EntryView v = viewForEntry(key, vault.value(key).toObject());
        if (v.host.isEmpty() || v.account.isEmpty())
            continue;
        AccountInfo info;
        info.host = v.host;
        info.provider = v.provider;
        info.account = v.account;
        info.label = v.label;
        info.linked = v.linked;
        out << info;
    }
    std::sort(out.begin(), out.end(), [](const AccountInfo &a, const AccountInfo &b) {
        const int ra = providerRank(a.provider);
        const int rb = providerRank(b.provider);
        if (ra != rb)
            return ra < rb;
        const int c = a.label.compare(b.label, Qt::CaseInsensitive);
        if (c != 0)
            return c < 0;
        return a.account < b.account;
    });
    return out;
}

QString AuthStore::createAccount(const QString &host, const QString &provider,
                                const QString &label, QString *error) {
    const QString cleanHost = host.trimmed();
    const QString cleanProvider = provider.trimmed();
    const QString cleanLabel = label.trimmed();
    if (cleanHost.isEmpty())
        return setError(error, "Host is required to create an account.");
    if (cleanProvider.isEmpty())
        return setError(error, "Provider is required to create an account.");
    if (cleanLabel.isEmpty())
        return setError(error, "Account name is required.");

    for (const AccountInfo &existing : listAccountInfos()) {
        if (existing.host == cleanHost && sameLabel(existing.label, cleanLabel)) {
            setError(error,
                     "An account named \"" + cleanLabel + "\" already exists on " + cleanHost + ".");
            return {};
        }
    }

    QJsonObject vault = readVault();
    const QString stem = slugify(cleanLabel);
    const QString base = stem.isEmpty() ? "account" : stem;
    QString id = base;
    int suffix = 2;
    while (vault.contains(keyOf(cleanHost, id)))
        id = base + "-" + QString::number(suffix++);

    QJsonObject entry;
    entry.insert("host", cleanHost);
    entry.insert("account", id);
    entry.insert("label", cleanLabel);
    entry.insert("token_plain", QString());
    entry.insert("type", "oauth");
    entry.insert("provider", cleanProvider);
    entry.insert("refresh_token", QString());
    entry.insert("expires_at", QString::number(0));
    vault.insert(keyOf(cleanHost, id), entry);
    if (!writeVault(vault)) {
        setError(error, "Could not write the token vault at " + m_path + ".");
        return {};
    }
    return id;
}

bool AuthStore::renameAccount(const QString &host, const QString &account,
                             const QString &label, QString *error) {
    const QString cleanHost = host.trimmed();
    const QString cleanAccount = account.trimmed();
    const QString cleanLabel = label.trimmed();
    if (cleanHost.isEmpty()) {
        setError(error, "Host is required to rename an account.");
        return false;
    }
    if (cleanAccount.isEmpty()) {
        setError(error, "Unknown account: the account id is empty.");
        return false;
    }
    if (cleanLabel.isEmpty()) {
        setError(error, "Account name is required.");
        return false;
    }

    QJsonObject vault = readVault();
    const QString key = keyOf(cleanHost, cleanAccount);
    if (!vault.contains(key)) {
        setError(error, "Account \"" + cleanAccount + "\" was not found on " + cleanHost + ".");
        return false;
    }
    for (const QString &otherKey : vault.keys()) {
        if (otherKey == key)
            continue;
        const EntryView other = viewForEntry(otherKey, vault.value(otherKey).toObject());
        if (other.host == cleanHost && sameLabel(other.label, cleanLabel)) {
            setError(error, "Another account on " + cleanHost + " already uses the name \"" + cleanLabel
                               + "\".");
            return false;
        }
    }

    QJsonObject entry = vault.value(key).toObject();
    entry.insert("label", cleanLabel);
    entry.insert("account", cleanAccount);
    vault.insert(key, entry);
    if (!writeVault(vault)) {
        setError(error, "Could not write the token vault at " + m_path + ".");
        return false;
    }
    return true;
}

bool AuthStore::unlinkAccount(const QString &host, const QString &account) {
    QJsonObject vault = readVault();
    const QString key = keyOf(host.trimmed(), account.trimmed());
    if (!vault.contains(key))
        return false;
    QJsonObject entry = vault.value(key).toObject();
    entry.insert("token_plain", QString());
    entry.insert("refresh_token", QString());
    entry.insert("expires_at", QString::number(0));
    vault.insert(key, entry);
    writeVault(vault);
    return true;
}

bool AuthStore::deleteAccount(const QString &host, const QString &account) {
    QJsonObject vault = readVault();
    const QString key = keyOf(host.trimmed(), account.trimmed());
    if (!vault.contains(key))
        return false;
    vault.remove(key);
    writeVault(vault);
    return true;
}

QStringList AuthStore::accountsForHost(const QString &host) const {
    QList<AccountInfo> linked;
    for (const AccountInfo &info : listAccountInfos()) {
        if (info.host == host && info.linked)
            linked << info;
    }
    std::sort(linked.begin(), linked.end(), [](const AccountInfo &a, const AccountInfo &b) {
        const int c = a.label.compare(b.label, Qt::CaseInsensitive);
        if (c != 0)
            return c < 0;
        return a.account < b.account;
    });
    QStringList out;
    for (const AccountInfo &info : linked)
        out << info.account;
    return out;
}

QList<AuthStore::HostAccounts> AuthStore::listAccounts() const {
    QMap<QString, QList<AccountInfo>> byHost;
    for (const AccountInfo &info : listAccountInfos()) {
        if (!info.linked)
            continue;
        byHost[info.host].append(info);
    }
    QList<HostAccounts> out;
    for (auto it = byHost.cbegin(); it != byHost.cend(); ++it) {
        QList<AccountInfo> infos = it.value();
        std::sort(infos.begin(), infos.end(), [](const AccountInfo &a, const AccountInfo &b) {
            const int c = a.label.compare(b.label, Qt::CaseInsensitive);
            if (c != 0)
                return c < 0;
            return a.account < b.account;
        });
        HostAccounts g;
        g.host = it.key();
        g.provider = infos.first().provider;
        for (const AccountInfo &info : infos)
            g.accounts << info.account;
        out << g;
    }
    return out;
}

bool AuthStore::saveOAuth(const QString &host, const QString &provider,
                          const QString &account, const QString &token,
                          const QString &refreshToken, qint64 expiresAt) {
    QJsonObject vault = readVault();
    const QString key = keyOf(host, account);

    // Preserve the user-chosen name when overwriting an existing profile.
    // Bitbucket refresh callbacks call saveOAuth without a label.
    QString label;
    if (vault.contains(key)) {
        const QJsonObject existing = vault.value(key).toObject();
        label = existing.value("label").toString();
        if (label.isEmpty()) {
            const QString storedAccount = existing.value("account").toString();
            label = storedAccount.isEmpty() ? account : storedAccount;
        }
    }
    if (label.isEmpty())
        label = account;

    QJsonObject entry;
    entry.insert("host", host);
    entry.insert("account", account);
    entry.insert("label", label);
    entry.insert("token_plain", token);
    entry.insert("type", "oauth");
    entry.insert("provider", provider);
    entry.insert("refresh_token", refreshToken);
    entry.insert("expires_at", QString::number(expiresAt));
    vault.insert(key, entry);
    writeVault(vault);
    return true;
}

AuthStore::TokenRecord AuthStore::loadToken(const QString &host,
                                           const QString &account) const {
    const QJsonObject vault = readVault();
    const QJsonValue v = vault.value(keyOf(host, account));
    if (!v.isObject())
        return {};
    const QJsonObject e = v.toObject();
    // Accept both plaintext and legacy numeric expires_at shapes.
    bool numOk = false;
    qint64 expires = e.value("expires_at").toVariant().toLongLong(&numOk);
    if (!numOk)
        expires = e.value("expires_at").toString().toLongLong();

    const QString entryAccount = e.value("account").toString().isEmpty() ? account
                                                                        : e.value("account").toString();

    TokenRecord r;
    r.token = e.value("token_plain").toString();
    r.provider = e.value("provider").toString();
    r.refreshToken = e.value("refresh_token").toString();
    r.expiresAt = expires;
    r.label = e.value("label").toString();
    if (r.label.isEmpty())
        r.label = entryAccount; // legacy entries: fall back to the internal id
    // Return the record even when unlinked (token empty) so callers can show
    // the profile label; token.isEmpty() still means "no credentials".
    return r;
}

bool AuthStore::deleteToken(const QString &host, const QString &account) {
    QJsonObject vault = readVault();
    if (!vault.contains(keyOf(host, account)))
        return false;
    vault.remove(keyOf(host, account));
    writeVault(vault);
    return true;
}

bool AuthStore::deleteAllForHost(const QString &host) {
    QJsonObject vault = readVault();
    bool mutated = false;
    for (const QString &k : vault.keys()) {
        const QJsonObject e = vault.value(k).toObject();
        QString entryHost = e.value("host").toString();
        if (entryHost.isEmpty() && k.contains(':'))
            entryHost = k.left(k.indexOf(':'));
        if (entryHost == host) {
            vault.remove(k);
            mutated = true;
        }
    }
    if (mutated)
        writeVault(vault);
    return mutated;
}

QList<AuthStore::ProviderInfo> AuthStore::knownProviders() {
    return {ProviderInfo{"github", "github.com", "GitHub"},
            ProviderInfo{"bitbucket", "bitbucket.org", "Bitbucket"},
            ProviderInfo{"gitlab", "gitlab.com", "GitLab"}};
}

QList<AuthStore::ProviderInfo> AuthStore::enabledProviders() {
    QList<ProviderInfo> out;
    for (const ProviderInfo &p : knownProviders()) {
        if (!clientIdFor(p.key).isEmpty() && !clientSecretFor(p.key).isEmpty())
            out << p;
    }
    return out;
}

AuthStore::ProviderInfo AuthStore::providerByKey(const QString &key) {
    for (const ProviderInfo &p : knownProviders())
        if (p.key == key)
            return p;
    return {};
}

AuthStore::ProviderInfo AuthStore::providerByHost(const QString &host) {
    for (const ProviderInfo &p : knownProviders())
        if (p.host == host)
            return p;
    return {};
}

QString AuthStore::providerLabel(const QString &provider) {
    const ProviderInfo p = providerByKey(provider);
    return p.key.isEmpty() ? provider : p.label;
}

QString AuthStore::hostForProvider(const QString &provider) {
    return providerByKey(provider).host;
}

bool AuthStore::isKnownProvider(const QString &provider) {
    return !providerByKey(provider).key.isEmpty();
}

bool AuthStore::providerCredentialsConfigured(const QString &provider) {
    return !clientIdFor(provider).isEmpty() && !clientSecretFor(provider).isEmpty();
}
