#include "GitService.h"
#include "git/StashUtils.h"

#include <QDir>
#include <QFile>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QTemporaryFile>
#include <QTextStream>

namespace {
// Reads a git-dir marker file (MERGE_HEAD, etc.).
bool hasMarker(GitRunner &git, const QString &repo, const QString &name) {
    const QString gitDir = GitRunner::resolveGitDir(repo);
    return QFile::exists(gitDir + "/" + name);
}

QString readMarkerFile(const QString &repo, const QString &name) {
    QFile f(GitRunner::resolveGitDir(repo) + "/" + name);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
        return {};
    return QString::fromUtf8(f.readAll()).trimmed();
}
} // namespace

OperationState GitService::operationState() {
    requireRepo();
    OperationState state;
    state.merging = hasMarker(m_git, m_repo, "MERGE_HEAD");
    state.cherryPicking = hasMarker(m_git, m_repo, "CHERRY_PICK_HEAD");
    const QString gitDir = GitRunner::resolveGitDir(m_repo);
    const bool rebaseMerge = QFile::exists(gitDir + "/rebase-merge");
    const bool rebaseApply = QFile::exists(gitDir + "/rebase-apply");
    state.rebasing = rebaseMerge || rebaseApply;
    if (state.rebasing) {
        QString headName = readMarkerFile(
            m_repo, rebaseMerge ? "rebase-merge/head-name" : "rebase-apply/head-name");
        state.rebaseHeadName = headName.remove("refs/heads/");
    }
    return state;
}

QStringList GitService::conflictedFiles() {
    const GitResult r = m_git.run({"ls-files", "-u", "-z"}, m_repo);
    if (!r.ok())
        throw GitException(formatGitError(r));
    QStringList out;
    for (const QString &rec : r.stdoutText.split(QChar('\0'))) {
        // Unmerged records look like "<mode> <sha> <stage>\t<path>".
        const QString t = rec.section('\t', -1).trimmed();
        if (!t.isEmpty() && !out.contains(t))
            out << t;
    }
    return out;
}

void GitService::checkoutOurs(const QString &file) {
    runOrThrow({"checkout", "--ours", "--", file});
    runOrThrow({"add", "--", file});
}

void GitService::checkoutTheirs(const QString &file) {
    runOrThrow({"checkout", "--theirs", "--", file});
    runOrThrow({"add", "--", file});
}

void GitService::markResolved(const QString &file) {
    runOrThrow({"add", "--", file});
}

void GitService::mergeAbort() {
    runOrThrow({"merge", "--abort"});
}

void GitService::mergeContinue() {
    // Finalize with the prepared MERGE_MSG; --continue would open an
    // editor when no terminal is attached.
    const GitResult r = m_git.run({"commit", "--no-edit"}, m_repo);
    if (!r.ok())
        throw GitException(formatGitError(r));
}

void GitService::amend(const QString &message) {
    if (message.trimmed().isEmpty())
        runOrThrow({"commit", "--amend", "--no-edit"});
    else
        runOrThrow({"commit", "--amend", "-m", message});
}

void GitService::undoLastCommit() {
    runOrThrow({"reset", "--soft", "HEAD~1"});
}

void GitService::cherryPick(const QString &oid) {
    const QString rev = oid.trimmed();
    if (rev.isEmpty())
        throw GitException("That commit could not be found. Refresh and try again.");
    const GitResult r = m_git.run({"cherry-pick", rev}, m_repo);
    if (!r.ok())
        throw GitException(formatGitError(r));
}

void GitService::cherryPickAbort() {
    runOrThrow({"cherry-pick", "--abort"});
}

void GitService::cherryPickContinue() {
    runOrThrow({"cherry-pick", "--continue"});
}

void GitService::revertCommit(const QString &oid) {
    const QString rev = oid.trimmed();
    if (rev.isEmpty())
        throw GitException("That commit could not be found. Refresh and try again.");
    const GitResult r = m_git.run({"revert", "--no-edit", rev}, m_repo);
    if (!r.ok())
        throw GitException(formatGitError(r));
}

void GitService::rebaseOnto(const QString &upstream) {
    const QString rev = upstream.trimmed();
    if (rev.isEmpty())
        throw GitException("That commit could not be found. Refresh and try again.");
    const GitResult r = m_git.run({"rebase", rev}, m_repo);
    if (!r.ok())
        throw GitException(formatGitError(r));
}

void GitService::rebaseAbort() {
    runOrThrow({"rebase", "--abort"});
}

void GitService::rebaseContinue() {
    const GitResult r = m_git.run({"rebase", "--continue"}, m_repo);
    if (!r.ok())
        throw GitException(formatGitError(r));
}

void GitService::rebaseSkip() {
    runOrThrow({"rebase", "--skip"});
}

QString GitService::stashDiff(const QString &ref) {
    requireRepo();
    const GitResult r =
        m_git.run({"stash", "show", "-p", QString("stash@{%1}").arg(StashUtils::toRefIdx(ref))},
                  m_repo);
    if (!r.ok())
        throw GitException(formatGitError(r));
    return r.stdoutText;
}

QList<CommitInfo> GitService::fileLog(const QString &path, int limit) {
    requireRepo();
    const QString fp = normalizeRelPath(path);
    if (fp.isEmpty())
        throw GitException("Could not load the history for this file.");
    const int bounded = qBound(1, limit, 500);
    const GitResult r = m_git.run(
        {"log", "--follow", "--decorate=short",
         "--pretty=format:%H%x1f%P%x1f%an%x1f%ae%x1f%at%x1f%s%x1f%D%x1e", "--max-count",
         QString::number(bounded), "--", fp},
        m_repo);
    if (!r.ok())
        throw GitException(formatGitError(r));
    QList<CommitInfo> out;
    for (const QString &rec : r.stdoutText.split('\x1e', Qt::SkipEmptyParts)) {
        if (rec.trimmed().isEmpty())
            continue;
        const QStringList f = rec.split('\x1f');
        if (f.size() < 7)
            continue;
        CommitInfo c;
        c.oid = f.at(0).trimmed();
        c.message = f.at(5);
        c.parents = f.at(1).split(' ', Qt::SkipEmptyParts);
        c.author.name = f.at(2);
        c.author.email = f.at(3);
        c.author.timestamp = f.at(4).toLongLong();
        c.decorations = f.at(6).split(", ", Qt::SkipEmptyParts);
        if (!c.oid.isEmpty())
            out << c;
    }
    return out;
}

namespace {
BlameLine parseBlamePorcelainBlock(const QStringList &lines, int &pos, int lineNo) {
    // Porcelain: "<sha> <orig> <result> <n>" then "author ...", "author-mail ...",
    // "author-time ...", then "\t<content>".
    BlameLine line;
    line.lineNo = lineNo;
    const QString header = lines.value(pos);
    line.commit = header.split(' ').value(0);
    ++pos;
    while (pos < lines.size() && !lines.at(pos).startsWith('\t')) {
        const QString l = lines.at(pos);
        if (l.startsWith("author "))
            line.author = l.mid(7);
        else if (l.startsWith("author-mail "))
            line.email = l.mid(12).remove('<').remove('>');
        else if (l.startsWith("author-time "))
            line.timestamp = l.mid(12).toLongLong();
        ++pos;
    }
    if (pos < lines.size() && lines.at(pos).startsWith('\t')) {
        line.text = lines.at(pos).mid(1);
        ++pos;
    }
    return line;
}
} // namespace

QList<BlameLine> GitService::blame(const QString &path, const QString &rev) {
    requireRepo();
    const QString fp = normalizeRelPath(path);
    if (fp.isEmpty())
        throw GitException("Could not load blame for this file.");
    const GitResult r =
        m_git.run({"blame", "--porcelain", rev.isEmpty() ? "HEAD" : rev, "--", fp}, m_repo);
    if (!r.ok())
        throw GitException(formatGitError(r));
    QList<BlameLine> out;
    const QStringList lines = r.stdoutText.split('\n');
    int pos = 0;
    int lineNo = 1;
    while (pos < lines.size()) {
        if (lines.at(pos).isEmpty()) {
            ++pos;
            continue;
        }
        out << parseBlamePorcelainBlock(lines, pos, lineNo);
        ++lineNo;
    }
    return out;
}

void GitService::rebaseInteractive(const QString &upstream, const Rebase::TodoList &todoList) {
    // Validate the todo list first
    const Rebase::ValidationResult validation = Rebase::validateTodoList(todoList);
    if (!validation.valid) {
        throw GitException(validation.errorMessage.isEmpty()
            ? "Invalid rebase todo list"
            : validation.errorMessage);
    }

    // git rebase -i runs GIT_EDITOR for reword (and squash). Supplying the
    // new reword messages as a tiny helper script lets the GUI edit messages
    // without a terminal: the script replaces the message file for every
    // non-combination (reword) invocation, in todo order, and accepts git's
    // default combination message for squash. Rewords without a prepared
    // message keep the original (keep-marker semantics: no msg_N file).
    QTemporaryDir editorDir;
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert("GIT_EDITOR", "true");
    bool needsRewordEditor = false;
    for (const Rebase::TodoEntry &entry : todoList) {
        if (entry.action == Rebase::Action::Reword) {
            needsRewordEditor = true;
            break;
        }
    }
    if (needsRewordEditor) {
        if (!editorDir.isValid())
            throw GitException("Failed to create a temporary directory for the reword editor");
        const QString messagesDir = editorDir.filePath("messages");
        if (!QDir().mkpath(messagesDir))
            throw GitException("Failed to create a temporary directory for the reword messages");

        const QString scriptPath = editorDir.filePath("edit-message.sh");
        QFile scriptFile(scriptPath);
        if (!scriptFile.open(QIODevice::WriteOnly | QIODevice::Text))
            throw GitException("Failed to create the reword editor script");
        QTextStream scriptOut(&scriptFile);
        scriptOut << "#!/bin/sh\n"
                  << "msgfile=\"$1\"\n"
                  << "dir='" << messagesDir << "'\n"
                  << "n=$(cat \"$dir/count\" 2>/dev/null || echo 0)\n"
                  << "if grep -q '^# This is a combination of' \"$msgfile\" 2>/dev/null; then\n"
                  << "    # squash: keep git's combined default message, but still consume\n"
                  << "    # an editor slot so a later reword doesn't reuse this index\n"
                  << "    n=$((n + 1))\n"
                  << "    printf '%s\\n' \"$n\" > \"$dir/count\"\n"
                  << "    exit 0\n"
                  << "fi\n"
                  << "if [ -f \"$dir/msg_$n\" ]; then\n"
                  << "    cp \"$dir/msg_$n\" \"$msgfile\"\n"
                  << "fi\n"
                  << "n=$((n + 1))\n"
                  << "printf '%s\\n' \"$n\" > \"$dir/count\"\n"
                  << "exit 0\n";
        scriptFile.close();
        // Make the helper executable and point GIT_EDITOR at it directly:
        // git appends the message file path as $1, which a "sh <script>"
        // wrapper would swallow.
        QFile::setPermissions(scriptPath,
            QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
        env.insert("GIT_EDITOR", scriptPath);

        int index = 0;
        for (const Rebase::TodoEntry &entry : todoList) {
            // Only reword/squash invoke the editor; fixup/pick/exec/etc. do not.
            if (entry.action != Rebase::Action::Reword &&
                entry.action != Rebase::Action::Squash)
                continue;
            // Every editor-invoking entry consumes one slot. Squash consumes
            // an index without a message so later rewords address the right
            // msg_N file; an empty reword message keeps the original.
            if (entry.action == Rebase::Action::Reword &&
                !entry.rewordMessage.isEmpty()) {
                const QString msgPath = messagesDir + "/msg_" + QString::number(index);
                QFile msg(msgPath);
                if (!msg.open(QIODevice::WriteOnly)) {
                    throw GitException("Failed to write a reword message");
                }
                msg.write(entry.rewordMessage.toUtf8());
                msg.close();
            }
            ++index;
        }
    }

    // Generate the todo list text for GIT_SEQUENCE_EDITOR
    const QString todoText = Rebase::todoListToText(todoList);

    // Write todo list to a temporary file
    QTemporaryFile tempFile;
    if (!tempFile.open()) {
        throw GitException("Failed to create temporary file for rebase todo list");
    }
    QTextStream out(&tempFile);
    out.setEncoding(QStringConverter::Utf8);
    out << todoText;
    out.flush();
    tempFile.close(); // Close but keep file (auto-remove on destruction)

    const QString tempFilePath = tempFile.fileName();

    // Use a shell command as GIT_SEQUENCE_EDITOR that copies our temp file to the target
    // git passes the todo file path as the first argument to GIT_SEQUENCE_EDITOR
    // With `sh -c`, the argument git appends (the todo file) becomes $0,
    // not $1 — using $1 here made the copy target empty.
    const QString sequenceEditorScript = QString(
        "sh -c 'cp \"%1\" \"$0\"'"
    ).arg(QDir::toNativeSeparators(tempFilePath));

    env.insert("GIT_SEQUENCE_EDITOR", sequenceEditorScript);

    // Run the interactive rebase
    // The temp file will be auto-removed when tempFile goes out of scope (after rebase completes)
    // runOrThrow throws on failure, so a non-zero rebase never falls through.
    runOrThrow({"rebase", "-i", upstream.trimmed()}, env, QByteArray(),
               /*allowEditors=*/true);
}
