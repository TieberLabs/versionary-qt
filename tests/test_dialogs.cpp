#include "core/AuthStore.h"
#include "core/IdentityStore.h"
#include "core/SshStore.h"
#include "core/WorkspaceStore.h"
#include "net/ApiClient.h"
#include "net/OAuthClient.h"
#include "ui/AddAccountDialog.h"
#include "ui/BlameDialog.h"
#include "ui/BranchDialog.h"
#include "ui/CloneDialog.h"
#include "ui/ConflictDialog.h"
#include "ui/FileHistoryDialog.h"
#include "ui/OnboardingDialog.h"
#include "ui/QuickOpenDialog.h"
#include "ui/SettingsDialog.h"
#include "ui/StashDialog.h"
#include "ui/StashViewerDialog.h"
#include "ui/CompareDialog.h"
#include "ui/ThemeManager.h"

#include <QAbstractButton>
#include <QTemporaryDir>
#include <QtTest/QtTest>

// Every dialog must at least construct and show without crashing
// (regression test for the Settings identity-tab nullptr crash).
class TestDialogs : public QObject {
    Q_OBJECT
private slots:
    void settingsConstructsWithUnlinkedAccount() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        AuthStore auth(tmp.filePath("tokens.json"));
        SshStore ssh(tmp.filePath("ssh.json"));
        ApiClient api;
        IdentityStore ident;
        OAuthClient oauth;
        ThemeManager themes;

        QString error;
        const QString id = auth.createAccount("github.com", "github", "Personal", &error);
        QVERIFY2(!id.isEmpty(), qPrintable(error));

        SettingsDialog settings(&auth, &api, &ident, &oauth, &ssh, &themes, {});
        settings.show();
        QVERIFY(QTest::qWaitForWindowExposed(&settings, 15000));

        QVERIFY(settings.addAccountButton());
        // The unlinked profile is listed as a row with a Connect action, and
        // no network validation is triggered (token is empty).
        bool foundRow = false;
        bool foundConnect = false;
        for (QWidget *child : settings.findChildren<QWidget *>()) {
            if (child->property("accountHost").toString() != "github.com"
                || child->property("accountId").toString() != id)
                continue;
            foundRow = true;
            for (QAbstractButton *button : child->findChildren<QAbstractButton *>()) {
                if (button->objectName() == "connectButton" && button->text() == "Connect") {
                    foundConnect = true;
                }
            }
        }
        QVERIFY(foundRow);
        QVERIFY(foundConnect);
        settings.close();
    }

    void settingsConnectFollowsCredentials() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        AuthStore auth(tmp.filePath("tokens.json"));
        SshStore ssh(tmp.filePath("ssh.json"));
        ApiClient api;
        IdentityStore ident;
        OAuthClient oauth;
        ThemeManager themes;

        QString error;
        const QString id = auth.createAccount("github.com", "github", "Personal", &error);
        QVERIFY2(!id.isEmpty(), qPrintable(error));

        // No credentials in the environment: Connect must be disabled with an
        // explanatory tooltip, while the row stays usable for rename/remove.
        {
            SettingsDialog settings(&auth, &api, &ident, &oauth, &ssh, &themes, {});
            settings.show();
            QVERIFY(QTest::qWaitForWindowExposed(&settings, 15000));
            QVERIFY(!AuthStore::providerCredentialsConfigured("github"));
            bool found = false;
            for (QWidget *child : settings.findChildren<QWidget *>()) {
                if (child->property("accountId").toString() != id)
                    continue;
                for (QAbstractButton *button : child->findChildren<QAbstractButton *>()) {
                    if (button->objectName() != "connectButton")
                        continue;
                    found = true;
                    QVERIFY(!button->isEnabled());
                    QVERIFY(!button->toolTip().isEmpty());
                }
            }
            QVERIFY(found);
            settings.close();
        }

        // With a client id/secret present, Connect becomes enabled.
        const QByteArray oldId = qgetenv("VERSIONARY_GITHUB_CLIENT_ID");
        const QByteArray oldSecret = qgetenv("VERSIONARY_GITHUB_CLIENT_SECRET");
        qputenv("VERSIONARY_GITHUB_CLIENT_ID", "test-client-id");
        qputenv("VERSIONARY_GITHUB_CLIENT_SECRET", "test-client-secret");
        {
            SettingsDialog settings(&auth, &api, &ident, &oauth, &ssh, &themes, {});
            settings.show();
            QVERIFY(QTest::qWaitForWindowExposed(&settings, 15000));
            QVERIFY(AuthStore::providerCredentialsConfigured("github"));
            bool found = false;
            for (QWidget *child : settings.findChildren<QWidget *>()) {
                if (child->property("accountId").toString() != id)
                    continue;
                for (QAbstractButton *button : child->findChildren<QAbstractButton *>()) {
                    if (button->objectName() != "connectButton")
                        continue;
                    found = true;
                    QVERIFY(button->isEnabled());
                }
            }
            QVERIFY(found);
            settings.close();
        }
        if (oldId.isEmpty())
            qunsetenv("VERSIONARY_GITHUB_CLIENT_ID");
        else
            qputenv("VERSIONARY_GITHUB_CLIENT_ID", oldId);
        if (oldSecret.isEmpty())
            qunsetenv("VERSIONARY_GITHUB_CLIENT_SECRET");
        else
            qputenv("VERSIONARY_GITHUB_CLIENT_SECRET", oldSecret);
    }

    void addAccountDialogWithProviders() {
        const QList<AuthStore::ProviderInfo> providers = {
            {"github", "github.com", "GitHub"},
            {"gitlab", "gitlab.com", "GitLab"},
        };
        AddAccountDialog dialog(providers);
        dialog.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dialog, 15000));
        QCOMPARE(dialog.providerCombo()->count(), 2);
        QVERIFY(dialog.okButton()->isEnabled());
        QCOMPARE(dialog.host(), QString("github.com"));
        dialog.close();
    }

    void addAccountDialogEmptyProviders() {
        AddAccountDialog dialog({});
        dialog.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dialog, 15000));
        QCOMPARE(dialog.providerCombo()->count(), 0);
        QVERIFY(!dialog.okButton()->isEnabled());
        dialog.close();
    }

    void addAccountDialogRejectsEmptyName() {
        AddAccountDialog dialog({{"github", "github.com", "GitHub"}});
        dialog.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dialog, 15000));
        dialog.nameEdit()->setText("   ");
        QTest::mouseClick(dialog.okButton(), Qt::LeftButton);
        QCOMPARE(dialog.result(), QDialog::Rejected);
        dialog.close();
    }

    void constructAll() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        AuthStore auth(tmp.filePath("tokens.json"));
        SshStore ssh(tmp.filePath("ssh.json"));
        ApiClient api;
        IdentityStore ident;
        OAuthClient oauth;
        ThemeManager themes;
        WorkspaceState ws;

        StashDialog stash({"a.txt"});
        BranchDialog branch("main");
        CloneDialog clone(&auth, &api, &ssh, ws);
        SettingsDialog settings(&auth, &api, &ident, &oauth, &ssh, &themes, {});
        OnboardingDialog onboarding;
        ConflictDialog conflict(nullptr, {"a.txt"});
        BlameDialog blame("a.txt", {});
        FileHistoryDialog history(nullptr, "a.txt", {});
        const QVector<RepositoryEntry> quickRepos = {{"demo", "/tmp/demo"}};
        QuickOpenDialog quick(quickRepos);
        StashViewerDialog stashViewer("{0}: WIP on main");
        CompareDialog compare(nullptr, "feature", {"main", "feature"});
        const QList<QDialog *> dialogs = {&stash, &branch, &clone, &settings,
                                                &onboarding, &conflict, &blame, &history,
                                                &quick, &stashViewer, &compare};
        for (QDialog *dlg : dialogs) {
            dlg->show();
            QVERIFY(QTest::qWaitForWindowExposed(dlg, 15000));
            dlg->close();
        }
    }
};

QTEST_MAIN(TestDialogs)
#include "test_dialogs.moc"
