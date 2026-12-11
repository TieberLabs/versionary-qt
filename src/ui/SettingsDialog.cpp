#include "SettingsDialog.h"
#include "core/AppConfig.h"
#include "core/AuthStore.h"
#include "core/IdentityStore.h"
#include "core/SigningStore.h"
#include "core/SshStore.h"
#include "net/ApiClient.h"
#include "net/OAuthClient.h"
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
#include <QStandardPaths>
#include <QTimer>
#include <QVBoxLayout>

namespace {
struct ProviderDef {
    QString key;
    QString host;
    QString label;
};

QList<ProviderDef> enabledProviders() {
    QList<ProviderDef> out;
    if (!AppConfig::githubClientId().isEmpty() && !AppConfig::githubClientSecret().isEmpty())
        out << ProviderDef{"github", "github.com", "GitHub"};
    if (!AppConfig::bitbucketClientId().isEmpty()
        && !AppConfig::bitbucketClientSecret().isEmpty())
        out << ProviderDef{"bitbucket", "bitbucket.org", "Bitbucket"};
    if (!AppConfig::gitlabClientId().isEmpty() && !AppConfig::gitlabClientSecret().isEmpty())
        out << ProviderDef{"gitlab", "gitlab.com", "GitLab"};
    return out;
}
} // namespace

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
    auto *signingTab = new QWidget(tabs);
    auto *themeTab = new QWidget(tabs);
    tabs->addTab(identityTab, "Identity");
    tabs->addTab(accountsTab, "Accounts");
    tabs->addTab(sshTab, "SSH");
    tabs->addTab(signingTab, "Commit signing");
    tabs->addTab(themeTab, "Theme");

    setupIdentityTab(identityTab);
    setupAccountsTab(accountsTab);
    setupSshTab(sshTab);
    setupSigningTab(signingTab);
    setupThemeTab(themeTab);

    auto *close = new QDialogButtonBox(QDialogButtonBox::Close, this);
    connect(close, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(close);
    refreshStatuses();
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
    for (const ProviderDef &p : enabledProviders()) {
        auto *row = new QHBoxLayout();
        auto *label = new QLabel(p.label, tab);
        label->setMinimumWidth(90);
        auto *status = new QLabel("…", tab);
        status->setProperty("class", "muted");
        auto *action = new QPushButton("Connect", tab);
        connect(action, &QPushButton::clicked, this, [&, key = p.key] {
            if (m_providerRows.value(key).action->text() == "Connect")
                connectProvider(key);
            else
                disconnectProvider(key);
        });
        row->addWidget(label);
        row->addWidget(status, 1);
        row->addWidget(action);
        layout->addLayout(row);
        m_providerRows.insert(p.key, {status, action, p.host, p.label, {}});
    }
    if (m_providerRows.isEmpty()) {
        auto *hint = new QLabel("No OAuth providers configured (missing client IDs in .env).",
                                tab);
        hint->setWordWrap(true);
        layout->addWidget(hint);
    }
    layout->addStretch();
}

void SettingsDialog::connectProvider(const QString &provider) {
    ProviderRow &row = m_providerRows[provider];
    row.action->setEnabled(false);
    row.status->setText("Waiting for browser…");
    try {
        if (provider == "github") {
            const auto t = m_oauth->oauthGithub(AppConfig::githubClientId(),
                                                AppConfig::githubClientSecret());
            m_auth->saveOAuth("github.com", "github", "git", t.accessToken);
        } else if (provider == "bitbucket") {
            const auto t = m_oauth->oauthBitbucket(AppConfig::bitbucketClientId(),
                                                   AppConfig::bitbucketClientSecret());
            m_auth->saveOAuth("bitbucket.org", "bitbucket", "default", t.accessToken,
                              t.refreshToken, t.expiresAt);
        } else if (provider == "gitlab") {
            const auto t = m_oauth->oauthGitlab(AppConfig::gitlabClientId(),
                                                AppConfig::gitlabClientSecret());
            m_auth->saveOAuth("gitlab.com", "gitlab", "git", t.accessToken);
        }
    } catch (const std::exception &e) {
        ErrorDialog::showWarning(this, "Connect failed",
                                 QString::fromStdString(e.what()).trimmed());
    }
    row.action->setEnabled(true);
    refreshStatuses();
}

void SettingsDialog::disconnectProvider(const QString &provider) {
    m_auth->deleteAllForHost(m_providerRows.value(provider).host);
    refreshStatuses();
}

void SettingsDialog::refreshStatuses() {
    for (auto it = m_providerRows.begin(); it != m_providerRows.end(); ++it) {
        const QString provider = it.key();
        ProviderRow &row = it.value();
        const QString account = provider == "bitbucket" ? "default" : "git";
        const AuthStore::TokenRecord rec = m_auth->loadToken(row.host, account);
        if (rec.token.isEmpty()) {
            row.status->setText("Not connected");
            row.action->setText("Connect");
            continue;
        }
        ApiClient::Validation v{ApiClient::Status::Error, {}};
        if (row.host == "github.com")
            v = m_api->validateGithub(rec.token);
        else if (row.host == "bitbucket.org")
            v = m_api->validateBitbucket(rec.token);
        else if (row.host == "gitlab.com")
            v = m_api->validateGitlab(rec.token);
        if (v.status == ApiClient::Status::Valid || v.status == ApiClient::Status::Error) {
            row.status->setText("Connected ✓");
        } else if (v.status == ApiClient::Status::Invalid) {
            row.status->setText("Token invalid — please reconnect");
        } else {
            row.status->setText(v.error);
        }
        row.action->setText("Disconnect");
    }
    if (m_globalKey) {
        const SshSettings s = m_ssh->settingsFor(m_repoPath);
        m_globalKey->setText(s.globalKeyPath);
        m_repoKey->setText(s.repoKeyPath);
        m_agentLabel->setText(s.hasSshAgent ? "ssh-agent detected ✓" : "no ssh-agent detected");
    }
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

void SettingsDialog::setupSigningTab(QWidget *tab) {
    auto *layout = new QVBoxLayout(tab);
    auto *form = new QFormLayout;

    m_signScope = new QComboBox(tab);
    m_signScope->addItem("Global (~/.gitconfig)", "global");
    if (!m_repoPath.isEmpty())
        m_signScope->addItem("This repository", "repo");
    // With a repository open, edit that repo's effective config first.
    m_signScope->setCurrentIndex(m_repoPath.isEmpty() ? 0 : 1);
    form->addRow("Scope:", m_signScope);

    m_signFormat = new QComboBox(tab);
    m_signFormat->addItem("Don't sign", "");
    m_signFormat->addItem("GPG (OpenPGP)", "openpgp");
    m_signFormat->addItem("SSH key", "ssh");
    form->addRow("Signing method:", m_signFormat);

    m_signKey = new QComboBox(tab);
    auto *refreshKeys = new QPushButton("Refresh", tab);
    connect(refreshKeys, &QPushButton::clicked, this, [this] {
        reloadSigning();
        saveSigning();
    });
    auto *keyRow = new QWidget(tab);
    auto *keyLayout = new QHBoxLayout(keyRow);
    keyLayout->setContentsMargins(0, 0, 0, 0);
    keyLayout->addWidget(m_signKey, 1);
    keyLayout->addWidget(refreshKeys);
    form->addRow("Key:", keyRow);

    m_signAllowed = new QLineEdit(tab);
    m_signAllowed->setEnabled(false);
    auto *browseAllowed = new QPushButton("Browse", tab);
    connect(browseAllowed, &QPushButton::clicked, this, [this] {
        const QString path = QFileDialog::getOpenFileName(
            this, "Allowed signers file", QDir::homePath(), "Text files (*.txt);;All files (*)");
        if (!path.isEmpty()) {
            m_signAllowed->setText(path);
            saveSigning();
        }
    });
    auto *allowedRow = new QWidget(tab);
    auto *allowedLayout = new QHBoxLayout(allowedRow);
    allowedLayout->setContentsMargins(0, 0, 0, 0);
    allowedLayout->addWidget(m_signAllowed, 1);
    allowedLayout->addWidget(browseAllowed);
    form->addRow("Allowed signers file:", allowedRow);

    m_signStatus = new QLabel(tab);
    m_signStatus->setProperty("class", "muted");
    m_signStatus->setWordWrap(true);
    form->addRow("", m_signStatus);

    layout->addLayout(form);

    auto *hint = new QLabel(
        "GitHub shows a Verified badge when the commit is signed with a key registered "
        "to your account (GPG key or SSH signing key). Per-repo settings write git's "
        "local config, so unsigned repos stay untouched.",
        tab);
    hint->setProperty("class", "muted");
    hint->setWordWrap(true);
    layout->addWidget(hint);

    m_signTest = new QPushButton("Test signing", tab);
    connect(m_signTest, &QPushButton::clicked, this, &SettingsDialog::testSigning);
    layout->addWidget(m_signTest);

    m_signResult = new QLabel(tab);
    m_signResult->setWordWrap(true);
    layout->addWidget(m_signResult);

    layout->addStretch();

    m_signTimer = new QTimer(this);
    m_signTimer->setSingleShot(true);
    m_signTimer->setInterval(400);
    connect(m_signTimer, &QTimer::timeout, this, &SettingsDialog::saveSigning);

    connect(m_signScope, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [this](int) { reloadSigning(); });
    connect(m_signFormat, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [this](int i) {
                m_signAllowed->setEnabled(m_signFormat->itemData(i).toString() == "ssh");
                m_signTimer->start();
            });
    connect(m_signKey, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [this](int) { m_signTimer->start(); });
    connect(m_signAllowed, &QLineEdit::editingFinished, this, [this] {
        if (m_signFormat->currentData().toString() == "ssh")
            m_signTimer->start();
    });

    reloadSigning();
}

void SettingsDialog::reloadSigning() {
    if (!m_signScope || !m_signFormat || !m_signKey)
        return;
    const bool global = m_signScope->currentData().toString() == "global";
    const SigningSettings s = m_signing.read(global ? QString() : m_repoPath);

    const QSignalBlocker blockFormat(m_signFormat);
    const QSignalBlocker blockKey(m_signKey);
    m_signFormat->blockSignals(true);
    int formatIndex = m_signFormat->findData(s.format);
    m_signFormat->setCurrentIndex(formatIndex < 0 ? 0 : formatIndex);
    m_signFormat->blockSignals(false);

    const QList<SigningKey> keys = m_signing.detectKeys(global ? QString() : m_repoPath);
    m_signKey->clear();
    for (const SigningKey &key : keys)
        m_signKey->addItem(key.label, key.id);
    if (!s.keyId.isEmpty() && m_signKey->findData(s.keyId) < 0)
        m_signKey->addItem(s.keyId, s.keyId);
    const int keyIndex = m_signKey->findData(s.keyId);
    m_signKey->setCurrentIndex(keyIndex < 0 ? 0 : keyIndex);

    m_signAllowed->setEnabled(s.format == "ssh");
    m_signAllowed->setText(s.allowedSignersFile);

    if (!s.isConfigured()) {
        m_signStatus->setText("No signing key configured — commits will be unsigned.");
    } else {
        m_signStatus->setText(QString(
            "Signing: %1 (%2). Allowed signers: %3")
                                  .arg(s.format == "ssh" ? "SSH" : "GPG",
                                       s.keyId,
                                       s.allowedSignersFile.isEmpty() ? "not set" : s.allowedSignersFile));
    }
}

SigningSettings SettingsDialog::currentSigningSettings() const {
    SigningSettings s;
    s.format = m_signFormat->currentData().toString();
    s.enabled = !s.format.isEmpty();
    s.keyId = m_signKey->currentData().toString();
    s.allowedSignersFile = m_signAllowed->text().trimmed();
    if (s.format == "ssh" && s.allowedSignersFile.isEmpty())
        s.allowedSignersFile = QStandardPaths::HomeLocation + "/.ssh/allowed_signers";
    return s;
}

void SettingsDialog::saveSigning() {
    if (!m_signScope || !m_signFormat || !m_signKey)
        return;
    const bool global = m_signScope->currentData().toString() == "global";
    const SigningSettings s = currentSigningSettings();
    QString error;
    if (m_signing.write(global ? QString() : m_repoPath, s, global, &error)) {
        m_signResult->setText(QString("Saved to %1 git config ✓")
                                  .arg(global ? QString("global") : QString("repository")));
    } else {
        m_signResult->setText("Save failed: " + error);
    }
    reloadSigning();
}

void SettingsDialog::testSigning() {
    if (!m_signFormat || !m_signKey)
        return;
    const SigningSettings s = currentSigningSettings();
    if (!s.isConfigured()) {
        m_signResult->setText("Choose a signing method and key first.");
        return;
    }
    m_signTest->setEnabled(false);
    const auto result = m_signing.test(QString(), s);
    m_signResult->setText((result.ok ? "✓ " : "✗ ") + result.message);
    m_signTest->setEnabled(true);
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
