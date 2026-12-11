#include "core/AuthStore.h"
#include "core/GitRunner.h"
#include "ui/RepoManager.h"
#include "core/SshStore.h"
#include "core/SigningStore.h"
#include "git/GitService.h"
#include "ui/StagingWidget.h"
#include "net/ApiClient.h"

#include <QDir>
#include <QFile>
#include <QProcess>
#include <QCheckBox>
#include <QtWidgets>
#include <QTemporaryDir>
#include <QtTest>

class TestSigning : public QObject {
    Q_OBJECT

private slots:
    void initTestCase();
    void cleanupTestCase();

    void readDefaultsToUnsigned();
    void writeAndReadRoundTrip();
    void detectListsConfiguredKey();
    void sshCommitIsSignedAndVerified();
    void unsignedCommitIsUnaffected();
    void amendCanBeSigned();
    void signedTagCanBeCreated();
    void testSigningWorks();
    void missingKeyGivesFriendlyError();
    void missingGpgGivesFriendlyError();
    void clearRemovesSigningConfig();

    void ensureSignedSetup();
    void stagingCheckboxReflectsConfig();
    void stagingCommitSignsTheCommit();

private:
    QString runGit(const QStringList &args, const QString &repo = {}) const;
    QString gitOutput(const QStringList &args, const QString &repo = {}) const;
    bool gitHasConfig(const QStringList &args, const QString &repo) const;
    bool makeKey(const QString &name, QString *out);
    bool writeAllowedSigners(const QString &pubKey, QString *out);
    void writeSettings(const QString &pubKey, const QString &allowedFile);
    SigningSettings sshSettings(const QString &pubKey, const QString &allowedFile) const;

    QTemporaryDir *m_tmp = nullptr;
    QString m_repo;
    QString m_key;
    GitService *m_git = nullptr;
    SigningStore m_signing;
};

void TestSigning::initTestCase() {
    m_tmp = new QTemporaryDir();
    QVERIFY(m_tmp->isValid());
    m_repo = m_tmp->path() + "/repo";
    QVERIFY(runGit({"init", "-q", "-b", "main", m_repo}).isEmpty());
    QVERIFY(runGit({"config", "user.name", "Signing Tester"}, m_repo).isEmpty());
    QVERIFY(runGit({"config", "user.email", "tester@example.com"}, m_repo).isEmpty());

    auto *auth = new AuthStore(m_tmp->path() + "/tokens.json");
    auto *ssh = new SshStore(m_tmp->path() + "/ssh.json");
    auto *api = new ApiClient(this);
    m_git = new GitService(auth, ssh, api, this);
    m_git->setRepoPath(m_repo);
}

void TestSigning::cleanupTestCase() {
    delete m_git;
    delete m_tmp;
}

QString TestSigning::runGit(const QStringList &args, const QString &repo) const {
    GitRunner git;
    const GitResult r = git.run(args, repo.isEmpty() ? QDir::currentPath() : repo);
    if (!r.ok())
        return "ERROR: " + r.stderrText;
    return r.stdoutText;
}

QString TestSigning::gitOutput(const QStringList &args, const QString &repo) const {
    GitRunner git;
    const GitResult r = git.run(args, repo.isEmpty() ? QDir::currentPath() : repo);
    return r.ok() ? r.stdoutText.trimmed() : ("ERROR: " + r.stderrText);
}

bool TestSigning::gitHasConfig(const QStringList &args, const QString &repo) const {
    GitRunner git;
    return git.run(args, repo).ok();
}

bool TestSigning::makeKey(const QString &name, QString *out) {
    const QString path = m_tmp->path() + "/" + name;
    QProcess p;
    p.start("ssh-keygen", {"-q", "-t", "ed25519", "-N", "", "-f", path});
    if (!p.waitForFinished(30000) || p.exitCode() != 0)
        return false;
    if (!QFile::exists(path + ".pub"))
        return false;
    if (out)
        *out = path + ".pub";
    return true;
}

bool TestSigning::writeAllowedSigners(const QString &pubKey, QString *out) {
    const QString path = m_tmp->path() + "/allowed_signers";
    QFile pub(pubKey);
    if (!pub.open(QIODevice::ReadOnly))
        return false;
    const QString key = QString::fromUtf8(pub.readAll());
    pub.close();

    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text))
        return false;
    f.write(("tester@example.com " + key + "\n").toUtf8());
    f.close();
    if (out)
        *out = path;
    return true;
}

SigningSettings TestSigning::sshSettings(const QString &pubKey,
                                         const QString &allowedFile) const {
    SigningSettings s;
    s.format = "ssh";
    s.enabled = true;
    s.keyId = pubKey;
    s.allowedSignersFile = allowedFile;
    return s;
}

void TestSigning::writeSettings(const QString &pubKey, const QString &allowedFile) {
    QString error;
    const SigningSettings s = sshSettings(pubKey, allowedFile);
    QVERIFY2(m_signing.write(m_repo, s, false, &error), qPrintable(error));
}

void TestSigning::readDefaultsToUnsigned() {
    const SigningSettings s = m_signing.read(m_repo);
    QVERIFY(!s.enabled);
    QVERIFY(s.format.isEmpty());
    QVERIFY(s.keyId.isEmpty());
}

void TestSigning::writeAndReadRoundTrip() {
    QString pub; QVERIFY(makeKey("id_ed25519_roundtrip", &pub));
    QString allowed; QVERIFY(writeAllowedSigners(pub, &allowed));
    writeSettings(pub, allowed);

    const SigningSettings s = m_signing.read(m_repo);
    QVERIFY(s.enabled);
    QCOMPARE(s.format, QString("ssh"));
    QCOMPARE(s.keyId, pub);
    QCOMPARE(s.allowedSignersFile, allowed);

    // The values are real git config, visible to git itself.
    QCOMPARE(gitOutput({"config", "--local", "--get", "gpg.format"}, m_repo), QString("ssh"));
    QCOMPARE(gitOutput({"config", "--local", "--get", "user.signingkey"}, m_repo), pub);
}

void TestSigning::detectListsConfiguredKey() {
    QString pub; QVERIFY(makeKey("id_ed25519_detect", &pub));
    QString allowed; QVERIFY(writeAllowedSigners(pub, &allowed));
    writeSettings(pub, allowed);

    const QList<SigningKey> keys = m_signing.detectKeys(m_repo);
    bool found = false;
    for (const SigningKey &key : keys) {
        if (key.id == pub && key.type == "ssh")
            found = true;
    }
    QVERIFY2(found, "Configured SSH key should be listed by detectKeys()");
}

void TestSigning::sshCommitIsSignedAndVerified() {
    QString pub; QVERIFY(makeKey("id_ed25519_sign", &pub));
    QString allowed; QVERIFY(writeAllowedSigners(pub, &allowed));
    writeSettings(pub, allowed);

    QFile f(m_repo + "/signed.txt");
    QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Text));
    f.write("signed\n");
    f.close();
    QVERIFY(runGit({"add", "signed.txt"}, m_repo).isEmpty());

    m_git->commit("signed commit", true);

    const QString status = gitOutput({"log", "-1", "--format=%G?"}, m_repo);
    QVERIFY2(status == "G" || status == "U", qPrintable("unexpected status: " + status));
    QVERIFY(!gitOutput({"verify-commit", "HEAD"}, m_repo).startsWith("ERROR"));

    const auto commits = m_git->commitLog(0, 10, "HEAD", {}, false);
    QVERIFY(!commits.isEmpty());
    QVERIFY(commits.first().hasSignature());
    QVERIFY(commits.first().isVerified());
    QVERIFY(!commits.first().signerKey.isEmpty());
}

void TestSigning::unsignedCommitIsUnaffected() {
    // Start from a clean slate: the previous test left signing configured,
    // and commit.gpgsign would sign an otherwise plain commit.
    QString error;
    QVERIFY(m_signing.clear(m_repo, false, &error));

    QFile f(m_repo + "/plain.txt");
    QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Text));
    f.write("plain\n");
    f.close();
    QVERIFY(runGit({"add", "plain.txt"}, m_repo).isEmpty());

    m_git->commit("unsigned commit"); // default: no signing

    QCOMPARE(gitOutput({"log", "-1", "--format=%G?"}, m_repo), QString("N"));
    const auto commits = m_git->commitLog(0, 10, "HEAD", {}, false);
    QVERIFY(!commits.isEmpty());
    QCOMPARE(commits.first().signatureStatus, QString("N"));
    QVERIFY(!commits.first().isVerified());
}

void TestSigning::ensureSignedSetup() {
    if (!m_key.isEmpty())
        return;
    QVERIFY(makeKey("id_ed25519_shared", &m_key));
    QString allowed;
    QVERIFY(writeAllowedSigners(m_key, &allowed));
    writeSettings(m_key, allowed);
}

void TestSigning::amendCanBeSigned() {
    ensureSignedSetup();
    QFile f(m_repo + "/amend.txt");
    QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Text));
    f.write("amend\n");
    f.close();
    QVERIFY(runGit({"add", "amend.txt"}, m_repo).isEmpty());

    m_git->commit("before amend", true);
    m_git->amend("amended commit", true);

    const QString status = gitOutput({"log", "-1", "--format=%G?"}, m_repo);
    QVERIFY2(status == "G" || status == "U", qPrintable("unexpected status: " + status));
    QVERIFY(!gitOutput({"verify-commit", "HEAD"}, m_repo).startsWith("ERROR"));
}

void TestSigning::signedTagCanBeCreated() {
    ensureSignedSetup();
    m_git->createTag("v-signed", {}, true);
    QCOMPARE(gitOutput({"cat-file", "-t", "v-signed"}, m_repo), QString("tag"));
    QVERIFY(!gitOutput({"verify-tag", "v-signed"}, m_repo).startsWith("ERROR"));
}

void TestSigning::testSigningWorks() {
    QString pub; QVERIFY(makeKey("id_ed25519_test", &pub));
    QString allowed; QVERIFY(writeAllowedSigners(pub, &allowed));
    writeSettings(pub, allowed);

    const auto result = m_signing.test(m_repo, sshSettings(pub, allowed));
    QVERIFY2(result.ok, qPrintable(result.message));
}

void TestSigning::missingKeyGivesFriendlyError() {
    SigningSettings s = sshSettings("/nonexistent/key.pub",
                                   m_tmp->path() + "/allowed_signers");
    QString error;
    QVERIFY(m_signing.write(m_repo, s, false, &error));

    QFile f(m_repo + "/missing-key.txt");
    QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Text));
    f.write("x\n");
    f.close();
    QVERIFY(runGit({"add", "missing-key.txt"}, m_repo).isEmpty());

    bool threw = false;
    QString message;
    try {
        m_git->commit("will fail signing", true);
    } catch (const GitException &e) {
        threw = true;
        message = e.qmessage();
    }
    QVERIFY(threw);
    QVERIFY2(message.contains("SSH key", Qt::CaseInsensitive), qPrintable(message));
}

void TestSigning::missingGpgGivesFriendlyError() {
    SigningSettings s;
    s.format = "openpgp";
    s.enabled = true;
    s.keyId = "0000000000000000000000000000000000000000";
    QString error;
    QVERIFY(m_signing.write(m_repo, s, false, &error));

    QFile f(m_repo + "/missing-gpg.txt");
    QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Text));
    f.write("x\n");
    f.close();
    QVERIFY(runGit({"add", "missing-gpg.txt"}, m_repo).isEmpty());

    bool threw = false;
    QString message;
    try {
        m_git->commit("will fail gpg signing", true);
    } catch (const GitException &e) {
        threw = true;
        message = e.qmessage();
    }
    QVERIFY(threw);
    QVERIFY2(message.contains("GPG", Qt::CaseInsensitive), qPrintable(message));
}

void TestSigning::stagingCheckboxReflectsConfig() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString repo = dir.path() + "/repo";
    QVERIFY(runGit({"init", "-q", "-b", "main", repo}).isEmpty());
    QVERIFY(runGit({"config", "user.name", "UI Tester"}, repo).isEmpty());
    QVERIFY(runGit({"config", "user.email", "ui@example.com"}, repo).isEmpty());

    AuthStore auth(dir.filePath("tokens.json"));
    SshStore ssh(dir.filePath("ssh.json"));
    ApiClient api;
    RepoManager repos;
    repos.addRepository(repo);
    repos.selectRepository(0);

    GitService git(&auth, &ssh, &api, this);
    git.setRepoPath(repo);
    StagingWidget staging(&git, &repos, nullptr);

    auto findBox = [&]() -> QCheckBox * {
        for (QCheckBox *box : staging.findChildren<QCheckBox *>())
            if (box->text() == "Sign commit")
                return box;
        return nullptr;
    };
    QVERIFY(findBox());
    staging.refresh();
    // Not configured -> the box is disabled and commits stay unsigned; the
    // user picks a key in Settings instead of guessing one for git.
    QVERIFY(!findBox()->isEnabled());
    QVERIFY(!findBox()->isChecked());

    QString pub;
    QVERIFY(makeKey("id_ed25519_ui", &pub));
    QString allowed;
    QVERIFY(writeAllowedSigners(pub, &allowed));
    QString error;
    QVERIFY(m_signing.write(repo, sshSettings(pub, allowed), false, &error));

    staging.refresh();
    QVERIFY2(findBox()->isEnabled(), "signing configured with a usable key should enable the box");
    QVERIFY(findBox()->isChecked());

    // A per-commit override survives refreshes (e.g. an unsigned commit while
    // signing is configured), and is not re-enabled behind the user's back.
    findBox()->setChecked(false);
    staging.refresh();
    QVERIFY(!findBox()->isChecked());
    findBox()->setChecked(true);
    staging.refresh();
    QVERIFY(findBox()->isChecked());
}

void TestSigning::stagingCommitSignsTheCommit() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString repo = dir.path() + "/repo";
    QVERIFY(runGit({"init", "-q", "-b", "main", repo}).isEmpty());
    QVERIFY(runGit({"config", "user.name", "UI Tester"}, repo).isEmpty());
    QVERIFY(runGit({"config", "user.email", "ui@example.com"}, repo).isEmpty());

    QString pub;
    QVERIFY(makeKey("id_ed25519_ui_commit", &pub));
    QString allowed;
    QVERIFY(writeAllowedSigners(pub, &allowed));
    QString error;
    QVERIFY(m_signing.write(repo, sshSettings(pub, allowed), false, &error));

    QFile f(repo + "/from-ui.txt");
    QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Text));
    f.write("from the UI\n");
    f.close();
    QVERIFY(runGit({"add", "."}, repo).isEmpty());

    AuthStore auth(dir.filePath("tokens.json"));
    SshStore ssh(dir.filePath("ssh.json"));
    ApiClient api;
    RepoManager repos;
    repos.addRepository(repo);
    repos.selectRepository(0);

    GitService git(&auth, &ssh, &api, this);
    git.setRepoPath(repo);
    StagingWidget staging(&git, &repos, nullptr);

    QComboBox *message = nullptr;
    for (QComboBox *cb : staging.findChildren<QComboBox *>()) {
        if (cb->isEditable()) {
            message = cb;
            break;
        }
    }
    QVERIFY(message);
    QVERIFY(message->lineEdit());
    message->lineEdit()->setText("signed from the staging UI");

    QSignalSpy committed(&staging, &StagingWidget::committed);
    QMetaObject::invokeMethod(&staging, "doCommit");
    QVERIFY2(committed.wait(10000), "commit did not finish");

    const QString status = gitOutput({"log", "-1", "--format=%G?"}, repo);
    QVERIFY2(status == "G" || status == "U", qPrintable("unexpected status: " + status));
    QVERIFY(!gitOutput({"verify-commit", "HEAD"}, repo).startsWith("ERROR"));
}

void TestSigning::clearRemovesSigningConfig() {
    QString pub; QVERIFY(makeKey("id_ed25519_clear", &pub));
    QString allowed; QVERIFY(writeAllowedSigners(pub, &allowed));
    writeSettings(pub, allowed);

    QString error;
    QVERIFY(m_signing.clear(m_repo, false, &error));

    const SigningSettings s = m_signing.read(m_repo);
    QVERIFY(!s.enabled);
    QVERIFY(s.format.isEmpty());
    QVERIFY(s.keyId.isEmpty());
    // commit.gpgsign is gone, so git falls back to its default (unsigned).
    QVERIFY(!gitHasConfig({"config", "--local", "--get", "commit.gpgsign"}, m_repo));
}
QTEST_MAIN(TestSigning)
#include "test_signing.moc"
