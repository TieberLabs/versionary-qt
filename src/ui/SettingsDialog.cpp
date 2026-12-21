#include "SettingsDialog.h"
#include "core/AppConfig.h"
#include "core/AuthStore.h"
#include "core/IdentityStore.h"
#include "core/SshStore.h"
#include "net/ApiClient.h"
#include "net/OAuthClient.h"
#include "ui/AddAccountDialog.h"
#include "ui/ErrorDialog.h"
#include "ui/ThemeManager.h"

#include <QApplication>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTabWidget>
#include <QTimer>
#include <QVBoxLayout>

#include <QFont>
#include <QInputDialog>
#include <QMessageBox>
#include <QPointer>
#include <QScrollArea>

#include <stdexcept>

SettingsDialog::SettingsDialog(AuthStore *auth, ApiClient *api, IdentityStore *identity,
                               OAuthClient *oauth, SshStore *ssh, ThemeManager *themes,
                               const QString &repoPath, QWidget *parent)
    : QDialog(parent), m_auth(auth), m_api(api), m_identity(identity), m_oauth(oauth),
      m_ssh(ssh), m_themes(themes), m_repoPath(repoPath) {
    setWindowTitle("Settings");
    setMinimumSize(520, 480);
    auto *layout = new QVBoxLayout(this);
    auto *tabs = new QTabWidget(this);
    layout->addWidget(tabs, 1);

    auto *identityTab = new QWidget(tabs);
    auto *accountsTab = new QWidget(tabs);
    auto *sshTab = new QWidget(tabs);
    auto *themeTab = new QWidget(tabs);
    tabs->addTab(identityTab, "Identity");
    tabs->addTab(accountsTab, "Accounts");
    tabs->addTab(sshTab, "SSH");
    tabs->addTab(themeTab, "Theme");

    setupIdentityTab(identityTab);
    setupAccountsTab(accountsTab);
    setupSshTab(sshTab);
    setupThemeTab(themeTab);

    auto *close = new QDialogButtonBox(QDialogButtonBox::Close, this);
    connect(close, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(close);
    syncSshFields();
}

void SettingsDialog::setupIdentityTab(QWidget *tab) {
    auto *layout = new QVBoxLayout(tab);
    auto *form = new QFormLayout();
    m_identityScope = new QComboBox(tab);
    m_identityScope->addItem("Global (~/.gitconfig)", "global");
    if (!m_repoPath.isEmpty())
        m_identityScope->addItem("This repository", "repo");
    form->addRow("Scope:", m_identityScope);
    m_nameEdit = new QLineEdit(tab);
    m_emailEdit = new QLineEdit(tab);
    form->addRow("Name:", m_nameEdit);
    form->addRow("Email:", m_emailEdit);
    m_identityState = new QLabel(tab);
    m_identityState->setProperty("class", "muted");
    form->addRow("", m_identityState);
    reloadIdentity();
    layout->addLayout(form);
    layout->addStretch();
    m_identityTimer = new QTimer(this);
    m_identityTimer->setSingleShot(true);
    m_identityTimer->setInterval(600);
    connect(m_identityTimer, &QTimer::timeout, this, &SettingsDialog::saveIdentity);
    connect(m_nameEdit, &QLineEdit::textEdited, m_identityTimer, qOverload<>(&QTimer::start));
    connect(m_emailEdit, &QLineEdit::textEdited, m_identityTimer, qOverload<>(&QTimer::start));
    connect(m_identityScope, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [&](int) { reloadIdentity(); });
}

QString SettingsDialog::identityRepoScope() const {
    if (m_identityScope && m_identityScope->currentData().toString() == "repo")
        return m_repoPath;
    return {};
}

void SettingsDialog::reloadIdentity() {
    const IdentityStore::Identity id = m_identity->load(identityRepoScope());
    const QSignalBlocker blockName(m_nameEdit);
    const QSignalBlocker blockEmail(m_emailEdit);
    m_nameEdit->setText(id.name);
    m_emailEdit->setText(id.email);
    m_identityState->clear();
}

void SettingsDialog::saveIdentity() {
    QString error;
    if (m_nameEdit->text().trimmed().isEmpty() || m_emailEdit->text().trimmed().isEmpty())
        return;
    if (m_identity->save(m_nameEdit->text().trimmed(), m_emailEdit->text().trimmed(), &error,
                         identityRepoScope())) {
        m_identityState->setText("Saved ✓");
        QTimer::singleShot(1200, this, [&] { m_identityState->clear(); });
    } else {
        m_identityState->setText("Save failed: " + error);
    }
}

void SettingsDialog::setupAccountsTab(QWidget *tab) {
    auto *layout = new QVBoxLayout(tab);

    auto *header = new QHBoxLayout();
    auto *title = new QLabel("Accounts", tab);
    QFont titleFont = title->font();
    titleFont.setBold(true);
    title->setFont(titleFont);
    header->addWidget(title);
    header->addStretch();
    m_addAccountButton = new QPushButton("Add account", tab);
    connect(m_addAccountButton, &QPushButton::clicked, this, &SettingsDialog::addAccount);
    header->addWidget(m_addAccountButton);
    layout->addLayout(header);

    auto *hint = new QLabel(
        "Each profile links its own browser session. HTTPS git operations use the first "
        "connected account for a host; rename or remove profiles here.",
        tab);
    hint->setProperty("class", "muted");
    hint->setWordWrap(true);
    layout->addWidget(hint);

    auto *scroll = new QScrollArea(tab);
    scroll->setWidgetResizable(true);
    m_accountsContainer = new QWidget(scroll);
    m_accountsLayout = new QVBoxLayout(m_accountsContainer);
    m_accountsLayout->setContentsMargins(0, 0, 0, 0);
    m_accountsLayout->setSpacing(4);
    scroll->setWidget(m_accountsContainer);
    layout->addWidget(scroll, 1);

    rebuildAccounts();
}

void SettingsDialog::rebuildAccounts() {
    if (!m_accountsLayout)
        return;
    while (m_accountsLayout->count() > 0) {
        QLayoutItem *item = m_accountsLayout->takeAt(0);
        if (QWidget *widget = item->widget()) {
            widget->hide();
            delete widget;
        } else {
            delete item;
        }
    }
    m_rows.clear();

    if (!m_auth) {
        auto *noAuth = new QLabel("No auth store configured.", m_accountsContainer);
        noAuth->setProperty("class", "muted");
        m_accountsLayout->addWidget(noAuth);
        return;
    }

    const QList<AuthStore::AccountInfo> infos = m_auth->listAccountInfos();
    if (infos.isEmpty()) {
        auto *empty = new QLabel(
            "No accounts yet. Click “Add account” to link a GitHub, Bitbucket or GitLab "
            "account.",
            m_accountsContainer);
        empty->setWordWrap(true);
        empty->setProperty("class", "muted");
        m_accountsLayout->addWidget(empty);
        return;
    }

    for (const AuthStore::AccountInfo &info : infos) {
        auto *row = new QWidget(m_accountsContainer);
        auto *rowLayout = new QHBoxLayout(row);
        rowLayout->setContentsMargins(8, 6, 8, 6);
        // Custom properties (never reserved QWidget names) let the add flow
        // re-locate this row's widgets after rebuilding the list.
        row->setProperty("accountHost", info.host);
        row->setProperty("accountId", info.account);
        row->setProperty("accountProvider", info.provider);

        auto *name = new QLabel(info.label, row);
        QFont nameFont = name->font();
        nameFont.setBold(true);
        name->setFont(nameFont);
        name->setToolTip(QString("Internal account id: %1").arg(info.account));

        auto *provider = new QLabel(AuthStore::providerLabel(info.provider), row);
        provider->setProperty("class", "muted");

        auto *status = new QLabel(row);
        status->setObjectName("accountStatus");
        status->setProperty("class", "muted");
        status->setWordWrap(true);

        auto *connectButton = new QPushButton(info.linked ? "Disconnect" : "Connect", row);
        connectButton->setObjectName("connectButton");
        auto *renameButton = new QPushButton("Rename", row);
        renameButton->setObjectName("renameButton");
        auto *removeButton = new QPushButton("Remove", row);
        removeButton->setObjectName("removeButton");

        rowLayout->addWidget(name);
        rowLayout->addWidget(provider);
        rowLayout->addWidget(status, 1);
        rowLayout->addWidget(connectButton);
        rowLayout->addWidget(renameButton);
        rowLayout->addWidget(removeButton);

        AccountRow rowData;
        rowData.widget = row;
        rowData.status = status;
        rowData.connectButton = connectButton;
        rowData.info = info;

        // Capture by value: these lambdas outlive the loop iteration.
        connect(connectButton, &QPushButton::clicked, this,
                [this, host = info.host, accountId = info.account, linked = info.linked] {
                    if (linked)
                        disconnectAccount(host, accountId);
                    else
                        connectAccount(host, accountId);
                });
        connect(renameButton, &QPushButton::clicked, this,
                [this, host = info.host, accountId = info.account] {
                    renameAccount(host, accountId);
                });
        connect(removeButton, &QPushButton::clicked, this,
                [this, host = info.host, accountId = info.account] {
                    removeAccount(host, accountId);
                });

        renderRow(rowData);
        m_rows.append(rowData);
        m_accountsLayout->addWidget(row);
    }
}

void SettingsDialog::syncSshFields() {
    if (!m_globalKey || !m_repoKey || !m_agentLabel)
        return;
    const SshSettings settings = m_ssh->settingsFor(m_repoPath);
    m_globalKey->setText(settings.globalKeyPath);
    m_repoKey->setText(settings.repoKeyPath);
    m_agentLabel->setText(settings.hasSshAgent ? "ssh-agent detected ✓"
                                              : "no ssh-agent detected");
}

SettingsDialog::AccountRow *SettingsDialog::findRow(const QString &host,
                                                    const QString &accountId) {
    for (AccountRow &row : m_rows)
        if (row.info.host == host && row.info.account == accountId)
            return &row;
    return nullptr;
}

QWidget *SettingsDialog::rowWidgetFor(const QString &host, const QString &accountId) const {
    if (!m_accountsContainer)
        return nullptr;
    const auto children = m_accountsContainer->findChildren<QWidget *>();
    for (QWidget *child : children) {
        if (child->property("accountHost").toString() == host
            && child->property("accountId").toString() == accountId
            && child->property("accountProvider").isValid())
            return child;
    }
    return nullptr;
}

bool SettingsDialog::providerAvailable(const QString &provider) const {
    return m_auth && m_auth->providerCredentialsConfigured(provider);
}

QString SettingsDialog::statusText(const AuthStore::AccountInfo &info) const {
    if (!m_auth)
        return "Not linked";
    const AuthStore::TokenRecord rec = m_auth->loadToken(info.host, info.account);
    if (rec.token.isEmpty())
        return "Not linked";
    if (!m_api)
        return "Connected ✓";

    ApiClient::Validation v;
    if (info.host == "github.com")
        v = m_api->validateGithub(rec.token);
    else if (info.host == "bitbucket.org")
        v = m_api->validateBitbucket(rec.token);
    else if (info.host == "gitlab.com")
        v = m_api->validateGitlab(rec.token);
    else
        return "Unsupported host: " + info.host;

    switch (v.status) {
    case ApiClient::Status::Valid:
        return "Connected ✓";
    case ApiClient::Status::Invalid:
        return "Token invalid — please reconnect";
    case ApiClient::Status::Missing:
        return "Not linked";
    case ApiClient::Status::Error:
        return v.error.isEmpty() ? "Connection problem — retry" : v.error;
    }
    return "Not linked";
}

void SettingsDialog::renderRow(AccountRow &row) {
    row.status->setText(statusText(row.info));
    row.connectButton->setText(row.info.linked ? "Disconnect" : "Connect");
    if (row.info.linked || providerAvailable(row.info.provider)) {
        row.connectButton->setEnabled(true);
        row.connectButton->setToolTip(QString());
    } else {
        row.connectButton->setEnabled(false);
        row.connectButton->setToolTip(
            "OAuth credentials for " + AuthStore::providerLabel(row.info.provider)
            + " are not configured (missing client ID/secret in .env), so this account "
            "cannot be linked yet. Renaming and removing it still work.");
    }
}

void SettingsDialog::refreshStatuses() {
    syncSshFields();
    for (AccountRow &row : m_rows)
        renderRow(row);
}

void SettingsDialog::addAccount() {
    const QList<AuthStore::ProviderInfo> providers = AuthStore::enabledProviders();
    if (providers.isEmpty()) {
        ErrorDialog::showWarning(
            this, "No OAuth providers",
            "Configure a client ID and secret for GitHub, Bitbucket or GitLab in your .env "
            "file, then restart the app.");
        return;
    }

    AddAccountDialog dialog(providers, this);
    if (dialog.exec() != QDialog::Accepted)
        return;

    const QString host = dialog.host();
    const QString provider = dialog.providerKey();
    QString error;
    const QString accountId = m_auth->createAccount(host, provider, dialog.name(), &error);
    if (accountId.isEmpty()) {
        ErrorDialog::showWarning(this, "Could not add account",
                                 error.isEmpty() ? "Invalid account name." : error);
        return;
    }

    rebuildAccounts();
    // Start linking the new profile immediately. If the browser flow is
    // cancelled the named, unlinked profile stays and can be retried later.
    connectAccount(host, accountId);
}

void SettingsDialog::connectAccount(const QString &host, const QString &accountId) {
    QWidget *row = rowWidgetFor(host, accountId);
    if (!row)
        return;
    const QString provider = row->property("accountProvider").toString();
    auto *status = row->findChild<QLabel *>("accountStatus");
    auto *button = row->findChild<QPushButton *>("connectButton");
    if (!status || !button)
        return;

    // The browser flow blocks the event loop; guard the widgets so a dialog
    // closed mid-flow can never be touched afterwards.
    QPointer<QLabel> statusGuard(status);
    QPointer<QPushButton> buttonGuard(button);
    const QString providerHost = host;
    const QString providerKey = provider;
    const QString profileId = accountId;

    status->setText("Waiting for browser…");
    button->setEnabled(false);

    try {
        OAuthClient::TokenResult tokens;
        if (providerKey == "github")
            tokens = m_oauth->oauthGithub(AppConfig::githubClientId(),
                                          AppConfig::githubClientSecret());
        else if (providerKey == "bitbucket")
            tokens = m_oauth->oauthBitbucket(AppConfig::bitbucketClientId(),
                                             AppConfig::bitbucketClientSecret());
        else if (providerKey == "gitlab")
            tokens = m_oauth->oauthGitlab(AppConfig::gitlabClientId(),
                                          AppConfig::gitlabClientSecret());
        else
            throw std::runtime_error(("Unknown provider: " + providerKey).toStdString());

        if (!statusGuard || !buttonGuard)
            return; // dialog closed while the browser flow was running

        m_auth->saveOAuth(providerHost, providerKey, profileId, tokens.accessToken,
                          tokens.refreshToken, tokens.expiresAt);
    } catch (const std::exception &e) {
        if (statusGuard && buttonGuard) {
            statusGuard->setText("Not linked");
            buttonGuard->setEnabled(true);
            ErrorDialog::showWarning(this, "Connect failed",
                                     QString::fromStdString(e.what()).trimmed());
        }
        return;
    }

    if (statusGuard && buttonGuard) {
        statusGuard->setText("Connected ✓");
        buttonGuard->setText("Disconnect");
        buttonGuard->setEnabled(true);
    }
    rebuildAccounts();
}

void SettingsDialog::disconnectAccount(const QString &host, const QString &accountId) {
    if (!m_auth->unlinkAccount(host, accountId))
        return;
    rebuildAccounts();
}

void SettingsDialog::renameAccount(const QString &host, const QString &accountId) {
    AccountRow *row = findRow(host, accountId);
    if (!row)
        return;
    bool accepted = false;
    const QString name = QInputDialog::getText(this, "Rename account", "Name",
                                              QLineEdit::Normal, row->info.label, &accepted);
    if (!accepted)
        return;
    QString error;
    if (!m_auth->renameAccount(host, accountId, name, &error)) {
        ErrorDialog::showWarning(this, "Rename failed",
                                 error.isEmpty() ? "Invalid account name." : error);
        return;
    }
    rebuildAccounts();
}

void SettingsDialog::removeAccount(const QString &host, const QString &accountId) {
    AccountRow *row = findRow(host, accountId);
    if (!row)
        return;
    const auto answer = QMessageBox::question(
        this, "Remove account",
        "Remove \"" + row->info.label + "\" and its stored token?\n\nThis cannot be undone.",
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (answer != QMessageBox::Yes)
        return;
    m_auth->deleteAccount(host, accountId);
    rebuildAccounts();
}

void SettingsDialog::setupSshTab(QWidget *tab) {
    auto *layout = new QVBoxLayout(tab);
    auto *form = new QFormLayout();
    m_globalKey = new QLineEdit(tab);
    auto *browseGlobal = new QPushButton("Browse", tab);
    connect(browseGlobal, &QPushButton::clicked, this, [&] { browseSshKey(false); });
    auto *globalRow = new QWidget(tab);
    auto *globalLayout = new QHBoxLayout(globalRow);
    globalLayout->setContentsMargins(0, 0, 0, 0);
    globalLayout->addWidget(m_globalKey, 1);
    globalLayout->addWidget(browseGlobal);
    form->addRow("Global key:", globalRow);

    m_repoKey = new QLineEdit(tab);
    auto *browseRepo = new QPushButton("Browse", tab);
    connect(browseRepo, &QPushButton::clicked, this, [&] { browseSshKey(true); });
    auto *clearRepo = new QPushButton("Clear", tab);
    connect(clearRepo, &QPushButton::clicked, this, [&] { saveSshKey(true, {}); });
    auto *repoRow = new QWidget(tab);
    auto *repoLayout = new QHBoxLayout(repoRow);
    repoLayout->setContentsMargins(0, 0, 0, 0);
    repoLayout->addWidget(m_repoKey, 1);
    repoLayout->addWidget(browseRepo);
    repoLayout->addWidget(clearRepo);
    form->addRow("Repo key:", repoRow);
    auto *repoHint = new QLabel(m_repoPath.isEmpty() ? "(open a repository first)" : m_repoPath,
                                tab);
    repoHint->setProperty("class", "muted");
    repoHint->setWordWrap(true);
    form->addRow("", repoHint);
    m_agentLabel = new QLabel(tab);
    m_agentLabel->setProperty("class", "muted");
    form->addRow("Agent:", m_agentLabel);
    layout->addLayout(form);
    layout->addStretch();
    connect(m_globalKey, &QLineEdit::editingFinished, this,
            [&] { saveSshKey(false, m_globalKey->text()); });
}

void SettingsDialog::browseSshKey(bool repoScope) {
    const QString path =
        QFileDialog::getOpenFileName(this, "Select SSH private key", QDir::homePath());
    if (path.isEmpty())
        return;
    saveSshKey(repoScope, path);
}

void SettingsDialog::saveSshKey(bool repoScope, const QString &path) {
    if (!path.trimmed().isEmpty() && !QFile::exists(path.trimmed())) {
        ErrorDialog::showWarning(this, "SSH",
                                 "That SSH key file was not found. Choose an existing key file.");
        return;
    }
    if (!repoScope) {
        m_ssh->setGlobalKeyPath(path.trimmed());
    } else {
        if (m_repoPath.isEmpty()) {
            ErrorDialog::showWarning(this, "SSH", "Open a repository first.");
            return;
        }
        m_ssh->setRepoKeyPath(m_repoPath, path.trimmed());
    }
    refreshStatuses();
}

void SettingsDialog::setupThemeTab(QWidget *tab) {
    auto *layout = new QVBoxLayout(tab);
    auto *form = new QFormLayout();
    auto *box = new QComboBox(tab);
    box->addItem("System", "system");
    box->addItem("Light", "light");
    box->addItem("Dark", "dark");
    const int idx = box->findData(ThemeManager::preferenceName(m_themes->preference()));
    box->setCurrentIndex(qMax(0, idx));
    connect(box, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this, box](int i) {
        // Hide the popup first and apply after it is torn down: re-polishing
        // the whole application while the combo popup is visible segfaults
        // on some styles/platforms.
        box->hidePopup();
        const QString name = box->itemData(i).toString();
        QTimer::singleShot(0, this, [this, name] {
            m_themes->setPreference(ThemeManager::preferenceFromName(name));
            if (auto *app = qobject_cast<QApplication *>(QCoreApplication::instance()))
                m_themes->applyTo(app);
        });
    });
    form->addRow("Appearance:", box);
    layout->addLayout(form);
    layout->addStretch();
}
