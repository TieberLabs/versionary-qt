#include "SigningStore.h"

#include "core/GitRunner.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>
#include <QTemporaryDir>

namespace {

QString firstLine(const QString &text) {
    const QStringList lines = text.trimmed().split('\n', Qt::SkipEmptyParts);
    return lines.isEmpty() ? QString() : lines.first().trimmed();
}

// GPG colon output: the key id is field 5 of "sec", the fingerprint of the
// primary key is field 9 of the following "fpr", and the user id is field 9
// of the following "uid".
QString colonField(const QString &line, int field) {
    const QStringList f = line.split(':');
    return f.value(field);
}

bool containsAny(const QString &text, const QStringList &needles) {
    for (const QString &n : needles) {
        if (text.contains(n, Qt::CaseInsensitive))
            return true;
    }
    return false;
}

} // namespace

SigningSettings SigningStore::readScope(const QString &repoPath, bool globalScope) const {
    const QString cwd = repoPath.isEmpty() ? QDir::homePath() : repoPath;

    SigningSettings s;
    if (globalScope) {
        s.format = gitValue(cwd, {"config", "--global", "--get", "gpg.format"});
        s.keyId = gitValue(cwd, {"config", "--global", "--get", "user.signingkey"});
        s.allowedSignersFile =
            gitValue(cwd, {"config", "--global", "--get", "gpg.ssh.allowedSignersFile"});
        const QString gpgsign = gitValue(cwd, {"config", "--global", "--get", "commit.gpgsign"});
        if (gpgsign == "false")
            s.enabled = false;
        else if (gpgsign == "true")
            s.enabled = true;
        else
            s.enabled = !s.format.isEmpty() && !s.keyId.isEmpty();
    } else {
        // Effective config: local overrides global.
        s.format = gitValue(cwd, {"config", "--get", "gpg.format"});
        s.keyId = gitValue(cwd, {"config", "--get", "user.signingkey"});
        s.allowedSignersFile =
            gitValue(cwd, {"config", "--get", "gpg.ssh.allowedSignersFile"});
        const QString gpgsign = gitValue(cwd, {"config", "--get", "commit.gpgsign"});
        if (gpgsign == "false")
            s.enabled = false;
        else if (gpgsign == "true")
            s.enabled = true;
        else
            s.enabled = !s.format.isEmpty() && !s.keyId.isEmpty();
    }
    if (s.format == "gpg")
        s.format = "openpgp";
    if (s.format.isEmpty())
        s.enabled = false;
    return s;
}

SigningSettings SigningStore::read(const QString &repoPath) const {
    // Without a repository scope only global config applies.
    if (repoPath.isEmpty())
        return readScope({}, true);
    // git config --get already resolves local-over-global, so one read is enough.
    return readScope(repoPath, false);
}

QString SigningStore::gitValue(const QString &cwd, const QStringList &args) {
    GitRunner git;
    const GitResult r = git.run(args, cwd);
    return r.ok() ? r.stdoutText.trimmed() : QString();
}

bool SigningStore::writeScope(const QString &repoPath, const SigningSettings &settings,
                              bool globalScope, QString *error) const {
    const QString cwd = repoPath.isEmpty() ? QDir::homePath() : repoPath;
    const QStringList cfgBase =
        QStringList{"config"} + (globalScope ? QStringList{"--global"} : QStringList{"--local"});
    GitRunner git;

    auto run = [&](const QStringList &args) -> bool {
        const GitResult r = git.run(args, cwd);
        if (!r.ok()) {
            if (error)
                *error = r.stderrText.trimmed().isEmpty() ? "git config failed"
                                                         : r.stderrText.trimmed();
            return false;
        }
        return true;
    };

    if (!run(cfgBase + QStringList{"commit.gpgsign", settings.enabled ? "true" : "false"}))
        return false;

    if (!settings.format.isEmpty() && !settings.keyId.isEmpty()) {
        if (!run(cfgBase + QStringList{"gpg.format", settings.format}))
            return false;
        if (!run(cfgBase + QStringList{"user.signingkey", settings.keyId}))
            return false;
    } else {
        run(cfgBase + QStringList{"--unset", "gpg.format"});
        run(cfgBase + QStringList{"--unset", "user.signingkey"});
    }

    if (settings.format == "ssh" && !settings.allowedSignersFile.isEmpty()) {
        if (!run(cfgBase + QStringList{"gpg.ssh.allowedSignersFile",
                                       settings.allowedSignersFile}))
            return false;
    } else {
        run(cfgBase + QStringList{"--unset", "gpg.ssh.allowedSignersFile"});
    }
    return true;
}

bool SigningStore::write(const QString &repoPath, const SigningSettings &settings,
                         bool globalScope, QString *error) const {
    return writeScope(repoPath, settings, globalScope, error);
}

bool SigningStore::clear(const QString &repoPath, bool globalScope, QString *error) const {
    const QString cwd = repoPath.isEmpty() ? QDir::homePath() : repoPath;
    const QStringList cfgBase =
        QStringList{"config"} + (globalScope ? QStringList{"--global"} : QStringList{"--local"});
    GitRunner git;
    bool ok = true;
    for (const QString &key : {"commit.gpgsign", "gpg.format", "user.signingkey",
                              "gpg.ssh.allowedSignersFile"}) {
        const GitResult r = git.run(cfgBase + QStringList{"--unset", key}, cwd);
        if (!r.ok() && !r.stderrText.contains("not found", Qt::CaseInsensitive) &&
            !r.stderrText.contains("no such", Qt::CaseInsensitive))
            ok = false;
    }
    if (!ok && error)
        *error = "Could not clear the signing configuration.";
    return ok;
}

QList<SigningKey> SigningStore::gpgSecretKeys() {
    QList<SigningKey> keys;
    GitRunner git;
    const GitResult r = git.run({"gpg", "--batch", "--with-colons", "--list-secret-keys"},
                               QDir::homePath());
    if (!r.ok())
        return keys; // gpg missing or no secret keys

    QString fpr, uid;
    bool haveKey = false;
    auto add = [&]() {
        if (!haveKey || fpr.isEmpty())
            return;
        for (const SigningKey &k : keys) {
            if (k.id == fpr)
                return;
        }
        SigningKey k;
        k.id = fpr;
        k.type = "openpgp";
        k.path.clear();
        k.label = uid.isEmpty() ? fpr : uid;
        keys.append(k);
    };

    for (const QString &line : r.stdoutText.split('\n')) {
        if (line.startsWith("sec:")) {
            add();
            fpr.clear();
            uid.clear();
            haveKey = false;
        } else if (line.startsWith("fpr:") && !haveKey) {
            fpr = colonField(line, 9);
            haveKey = !fpr.isEmpty();
        } else if (line.startsWith("uid:") && haveKey) {
            uid = colonField(line, 9);
            add();
        }
    }
    add();
    return keys;
}

QList<SigningKey> SigningStore::sshKeys(const QString &configuredKey) {
    QList<SigningKey> keys;
    auto add = [&](const QString &privatePath, const QString &publicPath) {
        for (const SigningKey &k : keys) {
            if (k.id == publicPath || k.path == privatePath)
                return;
        }
        SigningKey k;
        k.type = "ssh";
        k.path = privatePath;
        k.id = publicPath;
        QFileInfo fi(publicPath);
        k.label = fi.completeBaseName();
        keys.append(k);
    };

    const QDir sshDir(QStandardPaths::HomeLocation + "/.ssh");
    if (sshDir.isReadable()) {
        const QStringList names = sshDir.entryList({"*.pub"}, QDir::Files, QDir::Name);
        for (const QString &name : names) {
            const QString pub = sshDir.filePath(name);
            const QString priv = pub.left(pub.lastIndexOf('.'));
            if (QFile::exists(priv))
                add(priv, pub);
            else
                add(pub, pub); // public-only key: still usable via ssh-agent/config
        }
    }

    // A key explicitly configured in git (or passed by the caller) is always
    // listed, even outside ~/.ssh.
    if (!configuredKey.isEmpty() && QFile::exists(configuredKey)) {
        const bool looksPublic = configuredKey.endsWith(".pub", Qt::CaseInsensitive);
        add(looksPublic ? configuredKey.left(configuredKey.lastIndexOf('.')) : configuredKey,
            configuredKey);
    }
    return keys;
}

QList<SigningKey> SigningStore::detectKeys(const QString &repoPath) const {
    QList<SigningKey> keys = gpgSecretKeys();
    const SigningSettings s = read(repoPath);
    keys += sshKeys(s.keyId);
    return keys;
}

SigningStore::TestResult SigningStore::test(const QString &, const SigningSettings &settings) const {
    TestResult result;
    if (!settings.isConfigured()) {
        result.message = "No signing key selected. Choose a GPG or SSH key first.";
        return result;
    }

    QTemporaryDir dir;
    if (!dir.isValid()) {
        result.message = "Could not create a temporary directory to test signing.";
        return result;
    }
    const QString repo = dir.path() + "/repo";
    GitRunner git;
    auto run = [&](const QStringList &args) {
        const GitResult r = git.run(args, repo);
        if (!r.ok())
            result.message = friendlyError(r.stderrText, settings);
        return r.ok();
    };

    QDir().mkpath(repo);
    if (!run({"init", "-q", "-b", "main", "."}) ||
        !run({"config", "user.name", "Versionary Signing Test"}) ||
        !run({"config", "user.email", "signing-test@localhost"}))
        return result;

    SigningSettings tmp = settings;
    tmp.enabled = true;
    QString error;
    if (!writeScope(repo, tmp, false, &error)) {
        result.message = "Could not apply the signing settings: " + error;
        return result;
    }

    if (!run({"commit", "--allow-empty", "-S", "-m", "versionary signing test"})) {
        if (result.message.isEmpty())
            result.message = "Could not create a signed commit.";
        return result;
    }
    if (!run({"verify-commit", "HEAD"})) {
        if (result.message.isEmpty())
            result.message = "The test commit could not be verified.";
        return result;
    }

    const GitResult log = git.run({"log", "-1", "--format=%G?"}, repo);
    const QString status = log.ok() ? log.stdoutText.trimmed() : QString();
    if (status != "G" && status != "U") {
        result.message = "The test commit is not reported as a valid signature (" +
                         (status.isEmpty() ? "unknown" : status) + ").";
        return result;
    }

    result.ok = true;
    result.message = QString("Works — a test commit was signed and verified with %1")
                         .arg(settings.keyId);
    return result;
}

QString SigningStore::friendlyError(const QString &stderrText, const SigningSettings &settings) {
    const QString e = stderrText.trimmed();
    if (e.isEmpty())
        return "Signing failed.";

    if (containsAny(e, {"No secret key", "skipped", "there is no secret"}))
        return "No GPG key matching that signature configuration is available on this "
               "machine. Choose a key that has a secret half in Settings → Commit signing.";
    if (containsAny(e, {"Inappropriate ioctl for device", "can't query passphrase",
                       "cannot query passphrase", "No pinentry", "pinentry",
                       "could not prompt", "No terminal"}))
        return "GPG could not prompt for the passphrase (no pinentry or no terminal "
               "available). Unlock the key in gpg-agent or sign with an SSH key instead.";
    if (containsAny(e, {"gpg: command not found", "gpg: not found", "not found: gpg",
                       "cannot run gpg"}))
        return "GPG (gpg) is not installed or not on PATH. Install it, or choose an SSH "
               "key for signing.";
    if (containsAny(e, {"Couldn't load public key", "No such file or directory"}))
        return "The configured SSH key (or its public half) was not found. Pick an "
               "existing key in Settings → Commit signing.";
    if (containsAny(e, {"No principal matched", "Unable to open allowed keys file",
                       "allowed signers", "allowed_signers"}))
        return "The SSH key is not in the allowed signers file (or the file is missing). "
               "Add a line like '<principal> <public-key>' to that file, then test again.";
    if (containsAny(e, {"Permission denied", "agent refused", "signing failed",
                       "publickey", "could not sign"}))
        return "SSH could not sign with the configured key (permission denied or the "
               "ssh-agent refused). Check the key path and that ssh-agent has the key loaded.";
    if (containsAny(e, {"unknown trust", "untrusted"}))
        return "The signing key is trusted for signing but not validated by the key "
               "network; the signature is still cryptographically valid.";

    return "Signing failed: " + firstLine(e);
}