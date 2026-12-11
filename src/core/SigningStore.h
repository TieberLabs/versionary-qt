#pragma once

#include <QString>
#include <QStringList>

// A key git can sign with: a GPG secret key (OpenPGP format) or an SSH key
// (gpg.format=ssh).
struct SigningKey {
    QString id;    // GPG fingerprint, or SSH public-key path
    QString type;  // "openpgp" | "ssh"
    QString label; // human readable: uid for GPG, key filename for SSH
    QString path;  // private key file for SSH (empty for GPG)
};

struct SigningSettings {
    bool enabled = false;
    QString format;    // "openpgp" | "ssh"
    QString keyId;     // GPG fingerprint or SSH public-key path
    QString allowedSignersFile; // SSH only: file verifying signed commits

    bool isConfigured() const {
        return enabled && !format.isEmpty() && !keyId.isEmpty();
    }
};

// Owns signing configuration by writing git's own config keys
// (gpg.format / user.signingkey / commit.gpgsign / gpg.ssh.allowedSignersFile),
// so `git log`, GitHub and other tools see exactly what Versionary uses.
class SigningStore {
public:
    // Effective config: repo-local git config wins over global.
    SigningSettings read(const QString &repoPath) const;

    // Writes signing config. globalScope=false -> this repository's config.
    bool write(const QString &repoPath, const SigningSettings &settings, bool globalScope,
               QString *error = nullptr) const;

    // Removes gpg.format / user.signingkey / commit.gpgsign /
    // gpg.ssh.allowedSignersFile from the given scope.
    bool clear(const QString &repoPath, bool globalScope, QString *error = nullptr) const;

    // GPG secret keys plus SSH keys present in ~/.ssh (and any key already
    // configured in git). Returns an empty list when nothing is found.
    QList<SigningKey> detectKeys(const QString &repoPath) const;

    struct TestResult {
        bool ok = false;
        QString message;
    };

    // Creates a throwaway repo, signs an empty commit with the settings and
    // verifies it. Fails with a human-readable message when pinentry/agent or
    // the key itself is unusable.
    TestResult test(const QString &repoPath, const SigningSettings &settings) const;

    // Maps raw git/gpg/ssh stderr onto something a non-expert can act on.
    static QString friendlyError(const QString &stderrText, const SigningSettings &settings);

private:
    SigningSettings readScope(const QString &repoPath, bool globalScope) const;
    bool writeScope(const QString &repoPath, const SigningSettings &settings, bool globalScope,
                    QString *error) const;

    static QString gitValue(const QString &cwd, const QStringList &args);
    static QList<SigningKey> gpgSecretKeys();
    static QList<SigningKey> sshKeys(const QString &configuredKey);
};