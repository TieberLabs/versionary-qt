#include "core/AppConfig.h"
#include "core/AuthStore.h"

#include <QDateTime>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QtTest/QtTest>

namespace {

bool hasProvider(const QList<AuthStore::ProviderInfo> &providers, const QString &key) {
    for (const AuthStore::ProviderInfo &p : providers)
        if (p.key == key)
            return true;
    return false;
}



} // namespace

class TestAuthStore : public QObject {
    Q_OBJECT
private slots:
    void saveAndLoadRoundTrip() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        AuthStore store(dir.filePath("tokens.json"));
        QVERIFY(store.saveOAuth("github.com", "github", "git", "secret-token"));
        const AuthStore::TokenRecord rec = store.loadToken("github.com", "git");
        QCOMPARE(rec.token, QString("secret-token"));
        QCOMPARE(rec.provider, QString("github"));
    }

    void missingTokenIsEmpty() {
        QTemporaryDir dir;
        AuthStore store(dir.filePath("tokens.json"));
        QVERIFY(store.loadToken("github.com", "nobody").token.isEmpty());
    }

    void deleteToken() {
        QTemporaryDir dir;
        AuthStore store(dir.filePath("tokens.json"));
        store.saveOAuth("github.com", "github", "git", "tok");
        QVERIFY(store.deleteToken("github.com", "git"));
        QVERIFY(store.loadToken("github.com", "git").token.isEmpty());
    }

    void accountsForHost() {
        QTemporaryDir dir;
        AuthStore store(dir.filePath("tokens.json"));
        store.saveOAuth("github.com", "github", "git", "a");
        store.saveOAuth("github.com", "github", "work", "b");
        store.saveOAuth("gitlab.com", "gitlab", "git", "c");
        QCOMPARE(store.accountsForHost("github.com").size(), 2);
        QCOMPARE(store.accountsForHost("gitlab.com").size(), 1);
    }

    void expiringSoon() {
        QVERIFY(AuthStore::isExpiringSoon(0));
        QVERIFY(AuthStore::isExpiringSoon(QDateTime::currentMSecsSinceEpoch() + 1000));
        QVERIFY(!AuthStore::isExpiringSoon(QDateTime::currentMSecsSinceEpoch() + 3600000));
    }

    void bitbucketRefreshFieldsPersist() {
        QTemporaryDir dir;
        AuthStore store(dir.filePath("tokens.json"));
        const qint64 exp = QDateTime::currentMSecsSinceEpoch() + 7000000;
        store.saveOAuth("bitbucket.org", "bitbucket", "default", "acc", "ref", exp);
        const AuthStore::TokenRecord rec = store.loadToken("bitbucket.org", "default");
        QCOMPARE(rec.refreshToken, QString("ref"));
        QCOMPARE(rec.expiresAt, exp);
    }

    // --- multi-account profiles ----------------------------------------

    void createAccountIsUnlinkedPlaceholder() {
        QTemporaryDir dir;
        AuthStore store(dir.filePath("tokens.json"));
        QString error;
        const QString id = store.createAccount("github.com", "github", "Personal", &error);
        QVERIFY2(!id.isEmpty(), qPrintable(error));

        // Listed as a profile, but invisible to token lookup / git operations.
        QVERIFY(store.loadToken("github.com", id).token.isEmpty());
        QVERIFY(!store.accountsForHost("github.com").contains(id));
        QVERIFY(store.listAccounts().isEmpty());

        const auto infos = store.listAccountInfos();
        QCOMPARE(infos.size(), 1);
        QCOMPARE(infos.first().host, QString("github.com"));
        QCOMPARE(infos.first().provider, QString("github"));
        QCOMPARE(infos.first().account, id);
        QCOMPARE(infos.first().label, QString("Personal"));
        QVERIFY(!infos.first().linked);
        QCOMPARE(store.loadToken("github.com", id).label, QString("Personal"));
    }

    void twoAccountsCoexistWithDistinctTokens() {
        QTemporaryDir dir;
        AuthStore store(dir.filePath("tokens.json"));
        QString error;
        const QString personal = store.createAccount("github.com", "github", "Personal", &error);
        const QString work = store.createAccount("github.com", "github", "Work", &error);
        QVERIFY2(!personal.isEmpty() && !work.isEmpty(), qPrintable(error));
        QVERIFY(store.saveOAuth("github.com", "github", personal, "personal-token"));
        QVERIFY(store.saveOAuth("github.com", "github", work, "work-token"));

        QCOMPARE(store.loadToken("github.com", personal).token, QString("personal-token"));
        QCOMPARE(store.loadToken("github.com", work).token, QString("work-token"));
        QCOMPARE(store.loadToken("github.com", personal).label, QString("Personal"));
        QCOMPARE(store.loadToken("github.com", work).label, QString("Work"));

        // Linked accounts are ordered by label; placeholders never appear.
        QCOMPARE(store.accountsForHost("github.com"), (QStringList{"personal", "work"}));
        const auto infos = store.listAccountInfos();
        QCOMPARE(infos.size(), 2);
        for (const AuthStore::AccountInfo &info : infos)
            QVERIFY(info.linked);
        const auto grouped = store.listAccounts();
        QCOMPARE(grouped.size(), 1);
        QCOMPARE(grouped.first().accounts, (QStringList{"personal", "work"}));
    }

    void tokenRefreshPreservesLabel() {
        QTemporaryDir dir;
        AuthStore store(dir.filePath("tokens.json"));
        QString error;
        const QString id = store.createAccount("github.com", "github", "Work", &error);
        QVERIFY(!id.isEmpty());
        QVERIFY(store.saveOAuth("github.com", "github", id, "old-token"));
        // Bitbucket-style refresh callback: no label argument.
        QVERIFY(store.saveOAuth("github.com", "github", id, "new-token", "refresh", 12345));

        const AuthStore::TokenRecord rec = store.loadToken("github.com", id);
        QCOMPARE(rec.token, QString("new-token"));
        QCOMPARE(rec.refreshToken, QString("refresh"));
        QCOMPARE(rec.expiresAt, qint64(12345));
        QCOMPARE(rec.label, QString("Work"));
        QCOMPARE(store.listAccountInfos().first().label, QString("Work"));
    }

    void duplicateLabelsRejectedPerHost() {
        QTemporaryDir dir;
        AuthStore store(dir.filePath("tokens.json"));
        QString error;
        const QString first = store.createAccount("github.com", "github", "Work", &error);
        QVERIFY(!first.isEmpty());

        // Same label on the same host, different case / padding -> rejected.
        QVERIFY(store.createAccount("github.com", "github", " work ", &error).isEmpty());
        QVERIFY(!error.isEmpty());
        QVERIFY(store.createAccount("github.com", "github", "WORK", &error).isEmpty());
        QVERIFY(!error.isEmpty());

        // Same label on another host is fine.
        const QString other = store.createAccount("gitlab.com", "gitlab", "Work", &error);
        QVERIFY2(!other.isEmpty(), qPrintable(error));

        // Empty label rejected.
        QVERIFY(store.createAccount("github.com", "github", "   ", &error).isEmpty());
        QVERIFY(!error.isEmpty());
        QVERIFY(store.createAccount("github.com", "github", "", &error).isEmpty());
        QVERIFY(!error.isEmpty());
    }

    void slugCollisionsGetDistinctIds() {
        QTemporaryDir dir;
        AuthStore store(dir.filePath("tokens.json"));
        QString error;
        const QString first = store.createAccount("github.com", "github", "Work!", &error);
        const QString second = store.createAccount("github.com", "github", "Work?", &error);
        QVERIFY2(!first.isEmpty() && !second.isEmpty(), qPrintable(error));
        QVERIFY(first != second);
        QCOMPARE(first, QString("work"));
        QCOMPARE(second, QString("work-2"));
        bool sawBang = false;
        bool sawQuestion = false;
        for (const AuthStore::AccountInfo &info : store.listAccountInfos()) {
            if (info.label == QLatin1String("Work!"))
                sawBang = true;
            if (info.label == QLatin1String("Work?"))
                sawQuestion = true;
        }
        QVERIFY(sawBang && sawQuestion);
    }

    void renameKeepsIdAndToken() {
        QTemporaryDir dir;
        AuthStore store(dir.filePath("tokens.json"));
        QString error;
        const QString id = store.createAccount("github.com", "github", "Personal", &error);
        QVERIFY(!id.isEmpty());
        QVERIFY(store.saveOAuth("github.com", "github", id, "stable-token"));

        QVERIFY(store.renameAccount("github.com", id, "Work", &error));
        const AuthStore::TokenRecord rec = store.loadToken("github.com", id);
        QCOMPARE(rec.token, QString("stable-token"));
        QCOMPARE(rec.label, QString("Work"));
        QCOMPARE(store.listAccountInfos().first().account, id);

        // Cannot push a rename onto a sibling's name.
        const QString sibling = store.createAccount("github.com", "github", "Other", &error);
        QVERIFY(!sibling.isEmpty());
        QVERIFY(!store.renameAccount("github.com", id, "Other", &error));
        QVERIFY(!error.isEmpty());
        QCOMPARE(store.loadToken("github.com", id).label, QString("Work"));

        // Unknown account rejected.
        QVERIFY(!store.renameAccount("github.com", "ghost", "Nope", &error));
        QVERIFY(!error.isEmpty());
    }

    void unlinkKeepsProfileClearsToken() {
        QTemporaryDir dir;
        AuthStore store(dir.filePath("tokens.json"));
        QString error;
        const QString id = store.createAccount("github.com", "github", "Personal", &error);
        QVERIFY(!id.isEmpty());
        QVERIFY(store.saveOAuth("github.com", "github", id, "token"));

        QVERIFY(store.unlinkAccount("github.com", id));
        QVERIFY(store.loadToken("github.com", id).token.isEmpty());
        const auto infos = store.listAccountInfos();
        QCOMPARE(infos.size(), 1);
        QCOMPARE(infos.first().label, QString("Personal"));
        QVERIFY(!infos.first().linked);
        QVERIFY(store.accountsForHost("github.com").isEmpty());
        QVERIFY(store.listAccounts().isEmpty());

        // Profile can be re-linked later.
        QVERIFY(store.saveOAuth("github.com", "github", id, "token-again"));
        QCOMPARE(store.loadToken("github.com", id).label, QString("Personal"));
        QVERIFY(store.listAccountInfos().first().linked);
    }

    void deleteRemovesProfile() {
        QTemporaryDir dir;
        AuthStore store(dir.filePath("tokens.json"));
        QString error;
        const QString id = store.createAccount("github.com", "github", "Personal", &error);
        QVERIFY(!id.isEmpty());
        QVERIFY(store.saveOAuth("github.com", "github", id, "token"));

        QVERIFY(store.deleteAccount("github.com", id));
        QVERIFY(store.loadToken("github.com", id).token.isEmpty());
        QVERIFY(store.listAccountInfos().isEmpty());
        QVERIFY(!store.deleteAccount("github.com", id)); // already gone
    }

    void legacyEntryHasFallbackLabel() {
        QTemporaryDir dir;
        AuthStore store(dir.filePath("tokens.json"));

        QJsonObject entry;
        entry.insert("host", "github.com");
        entry.insert("account", "git");
        entry.insert("token_plain", "legacy-token");
        entry.insert("type", "oauth");
        entry.insert("provider", "github");
        entry.insert("refresh_token", "");
        entry.insert("expires_at", "0");
        QJsonObject vault;
        vault.insert("github.com:git", entry);
        QFile vaultFile(dir.filePath("tokens.json"));
        QVERIFY(vaultFile.open(QIODevice::WriteOnly | QIODevice::Truncate));
        vaultFile.write(QJsonDocument(vault).toJson(QJsonDocument::Compact));
        vaultFile.flush();
        vaultFile.close(); // release the handle before AuthStore reads it (Windows)

        const auto infos = store.listAccountInfos();
        QCOMPARE(infos.size(), 1);
        QCOMPARE(infos.first().label, QString("git")); // falls back to the id
        QVERIFY(infos.first().linked);
        QCOMPARE(store.loadToken("github.com", "git").token, QString("legacy-token"));
        QCOMPARE(store.loadToken("github.com", "git").label, QString("git"));

        // Renaming a legacy entry writes a label but leaves the token alone.
        QString error;
        QVERIFY(store.renameAccount("github.com", "git", "Personal", &error));
        QCOMPARE(store.loadToken("github.com", "git").token, QString("legacy-token"));
        QCOMPARE(store.loadToken("github.com", "git").label, QString("Personal"));
        QCOMPARE(store.listAccountInfos().first().account, QString("git"));
    }

    void providerCatalog() {
        const auto known = AuthStore::knownProviders();
        QCOMPARE(known.size(), 3);
        QCOMPARE(AuthStore::providerByKey("github").host, QString("github.com"));
        QCOMPARE(AuthStore::providerByKey("github").label, QString("GitHub"));
        QCOMPARE(AuthStore::hostForProvider("bitbucket"), QString("bitbucket.org"));
        QCOMPARE(AuthStore::providerByHost("gitlab.com").key, QString("gitlab"));
        QCOMPARE(AuthStore::providerLabel("gitlab"), QString("GitLab"));
        QCOMPARE(AuthStore::providerLabel("unknown"), QString("unknown"));
        QVERIFY(AuthStore::isKnownProvider("gitlab"));
        QVERIFY(!AuthStore::isKnownProvider("gitlab-ee"));
        QVERIFY(AuthStore::providerByKey("nope").key.isEmpty());
        QVERIFY(AuthStore::providerByHost("example.com").key.isEmpty());
    }

    void enabledProvidersFiltersCredentials() {
        const auto enabled = AuthStore::enabledProviders();
        QList<QString> expected;
        if (!AppConfig::githubClientId().isEmpty() && !AppConfig::githubClientSecret().isEmpty())
            expected << QString("github");
        if (!AppConfig::bitbucketClientId().isEmpty()
            && !AppConfig::bitbucketClientSecret().isEmpty())
            expected << QString("bitbucket");
        if (!AppConfig::gitlabClientId().isEmpty() && !AppConfig::gitlabClientSecret().isEmpty())
            expected << QString("gitlab");

        QList<QString> actual;
        for (const AuthStore::ProviderInfo &p : enabled)
            actual << p.key;
        QCOMPARE(actual, expected);
        for (const AuthStore::ProviderInfo &p : enabled) {
            QVERIFY(!p.host.isEmpty());
            QVERIFY(!p.label.isEmpty());
            QVERIFY(AuthStore::providerCredentialsConfigured(p.key));
        }
    }

    void enabledProvidersRequiresSecret() {
        const QByteArray oldId = qgetenv("VERSIONARY_GITLAB_CLIENT_ID");
        const QByteArray oldSecret = qgetenv("VERSIONARY_GITLAB_CLIENT_SECRET");
        // Start from a clean slate so a developer .env can't mask the result.
        qputenv("VERSIONARY_GITLAB_CLIENT_ID", "");
        qputenv("VERSIONARY_GITLAB_CLIENT_SECRET", "");
        qputenv("VERSIONARY_GITLAB_CLIENT_ID", "test-id-only");
        QVERIFY(!hasProvider(AuthStore::enabledProviders(), "gitlab"));

        qputenv("VERSIONARY_GITLAB_CLIENT_SECRET", "test-secret");
        QVERIFY(hasProvider(AuthStore::enabledProviders(), "gitlab"));

        // Restore the ambient environment so later tests see the original setup.
        if (oldId.isEmpty())
            qunsetenv("VERSIONARY_GITLAB_CLIENT_ID");
        else
            qputenv("VERSIONARY_GITLAB_CLIENT_ID", oldId);
        if (oldSecret.isEmpty())
            qunsetenv("VERSIONARY_GITLAB_CLIENT_SECRET");
        else
            qputenv("VERSIONARY_GITLAB_CLIENT_SECRET", oldSecret);
    }

    void explicitVaultIsSelfContained() {
        // An explicitly constructed vault must be self-contained: it reads and
        // writes only its own path (no implicit fallback to the user's vault).
        QTemporaryDir dir;
        AuthStore store(dir.filePath("tokens.json"));
        QVERIFY(store.saveOAuth("gitlab.com", "gitlab", "personal", "isolated-token"));
        QCOMPARE(store.loadToken("gitlab.com", "personal").token, QString("isolated-token"));
        QCOMPARE(store.listAccountInfos().size(), 1);
        QCOMPARE(store.listAccountInfos().first().label, QString("personal"));
    }
};

QTEST_MAIN(TestAuthStore)
#include "test_authstore.moc"
