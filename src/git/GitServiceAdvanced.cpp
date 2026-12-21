#include "GitService.h"
#include "git/StashUtils.h"

#include <QDir>
#include <QFile>
#include <QHash>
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
    clearRebaseEditor();
}

void GitService::rebaseContinue() {
    // Resuming a rebase runs GIT_EDITOR for the resolved commit and for every
    // pending reword/squash todo entry. Rebuild the editor plan from the live
    // sequencer state (the conflict stop shifts which invocation maps to which
    // message), then reuse the assets prepared by rebaseInteractive() for this
    // repo when they exist, or the pending rewords would be lost.
    const QString script = rebaseEditorScriptPath();
    GitResult r;
    if (script.isEmpty()) {
        r = m_git.run({"rebase", "--continue"}, m_repo);
    } else {
        prepareRebaseEditorResume(/*skipStopped=*/false);
        QProcessEnvironment env;
        env.insert("GIT_EDITOR", script);
        r = m_git.run({"rebase", "--continue"}, m_repo, env, QByteArray(), 120000,
                      /*allowEditors=*/true);
    }
    if (!r.ok())
        throw GitException(formatGitError(r));
    if (!operationState().rebasing)
        clearRebaseEditor();
}

void GitService::rebaseSkip() {
    // Skip drops the stopped commit, so the plan starts at the remaining todo.
    const QString script = rebaseEditorScriptPath();
    if (script.isEmpty()) {
        runOrThrow({"rebase", "--skip"});
    } else {
        prepareRebaseEditorResume(/*skipStopped=*/true);
        QProcessEnvironment env;
        env.insert("GIT_EDITOR", script);
        runOrThrow({"rebase", "--skip"}, env, QByteArray(), /*allowEditors=*/true);
    }
    if (!operationState().rebasing)
        clearRebaseEditor();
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

void GitService::rebaseInteractive(const QString &upstream,
                                   const Rebase::TodoList &todoList,
                                   ProgressCallback progress) {
    // Validate the todo list first
    const Rebase::ValidationResult validation = Rebase::validateTodoList(todoList);
    if (!validation.valid) {
        throw GitException(validation.errorMessage.isEmpty()
            ? "Invalid rebase todo list"
            : validation.errorMessage);
    }

    // git rebase -i runs GIT_EDITOR for reword (and squash), and also for the
    // resolved commit when a conflicted rebase is resumed. Supplying the new
    // reword messages as a tiny helper script lets the GUI edit messages
    // without a terminal: a `plan` file lists one instruction per expected
    // invocation (copy:msg_N for a prepared reword, keep for everything else)
    // and the script executes the plan line-by-line. Rewords without a
    // prepared message keep the original (keep semantics).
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
        // Own the editor assets for the lifetime of the rebase: a conflict
        // stop resumes later via rebaseContinue()/rebaseSkip(), which need
        // the same helper script and msg_N files.
        clearRebaseEditor();
        auto editorDir = std::make_unique<QTemporaryDir>();
        if (!editorDir->isValid())
            throw GitException("Failed to create a temporary directory for the reword editor");
        const QString messagesDir = editorDir->filePath("messages");
        if (!QDir().mkpath(messagesDir))
            throw GitException("Failed to create a temporary directory for the reword messages");

        const QString scriptPath = editorDir->filePath("edit-message.sh");
        QFile scriptFile(scriptPath);
        if (!scriptFile.open(QIODevice::WriteOnly | QIODevice::Text))
            throw GitException("Failed to create the reword editor script");
        QTextStream scriptOut(&scriptFile);
        // Plan-driven editor: each invocation consumes the next plan line.
        // A plain slot counter cannot work because `--continue` after a
        // conflict stop also edits the resolved commit's message, shifting
        // every later reword onto the wrong commit.
        scriptOut << "#!/bin/sh\n"
                  << "msgfile=\"$1\"\n"
                  << "dir='" << messagesDir << "'\n"
                  << "n=$(cat \"$dir/count\" 2>/dev/null || echo 0)\n"
                  << "line=$(sed -n \"$((n + 1))p\" \"$dir/plan\" 2>/dev/null)\n"
                  << "case \"$line\" in\n"
                  << "    copy:*)\n"
                  << "        src=\"$dir/${line#copy:}\"\n"
                  << "        [ -f \"$src\" ] && cp \"$src\" \"$msgfile\"\n"
                  << "        ;;\n"
                  << "esac\n"
                  << "printf '%s\\n' \"$((n + 1))\" > \"$dir/count\"\n"
                  << "exit 0\n";
        scriptFile.close();
        // Make the helper executable and point GIT_EDITOR at it directly:
        // git appends the message file path as $1, which a "sh <script>"
        // wrapper would swallow.
        QFile::setPermissions(scriptPath,
            QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
        env.insert("GIT_EDITOR", scriptPath);

        int index = 0;
        QStringList plan;
        for (const Rebase::TodoEntry &entry : todoList) {
            // Only reword/squash invoke the editor; fixup/pick/exec/etc. do not.
            if (entry.action != Rebase::Action::Reword &&
                entry.action != Rebase::Action::Squash)
                continue;
            // Every editor-invoking entry gets exactly one plan line. Squash
            // keeps git's combined default message; a reword replays its
            // prepared message, or keeps the original when none was prepared.
            if (entry.action == Rebase::Action::Reword &&
                !entry.rewordMessage.isEmpty()) {
                const QString msgPath = messagesDir + "/msg_" + QString::number(index);
                QFile msg(msgPath);
                if (!msg.open(QIODevice::WriteOnly)) {
                    throw GitException("Failed to write a reword message");
                }
                msg.write(entry.rewordMessage.toUtf8());
                msg.close();
                plan << QStringLiteral("copy:msg_") + QString::number(index);
            } else {
                plan << QStringLiteral("keep");
            }
            ++index;
        }
        m_rebaseTodo = todoList;
        m_rebaseEditorDir = std::move(editorDir);
        m_rebaseEditorRepo = m_repo;
        writeRebaseEditorPlan(plan);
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

    // Run the interactive rebase.
    // The temp file will be auto-removed when tempFile goes out of scope
    // (after rebase completes). Run git directly instead of via runOrThrow()
    // so the optional progress callback can distinguish a resumable stop
    // (conflict — the sequencer state is still live) from a flat failure
    // before the error is thrown.
    const GitResult r = m_git.run({"rebase", "-i", upstream.trimmed()}, m_repo, env,
                                  QByteArray(), 120000, /*allowEditors=*/true);
    if (!r.ok()) {
        if (progress && operationState().rebasing)
            progress(GitProgress{QStringLiteral("stopped"), -1});
        throw GitException(formatGitError(r));
    }
    if (progress)
        progress(GitProgress{QStringLiteral("completed"), 100});
    // Rebase completed without stopping: no pending editor invocations remain.
    clearRebaseEditor();
}

QString GitService::rebaseEditorScriptPath() const {
    if (!m_rebaseEditorDir || m_rebaseEditorRepo != m_repo)
        return {};
    const QString script = m_rebaseEditorDir->filePath("edit-message.sh");
    return QFile::exists(script) ? script : QString();
}

void GitService::clearRebaseEditor() {
    m_rebaseEditorDir.reset();
    m_rebaseEditorRepo.clear();
    m_rebaseTodo.clear();
}

void GitService::writeRebaseEditorPlan(const QStringList &instructions) {
    if (!m_rebaseEditorDir)
        return;
    const QString messagesDir = m_rebaseEditorDir->filePath("messages");
    QFile planFile(messagesDir + "/plan");
    if (!planFile.open(QIODevice::WriteOnly | QIODevice::Text))
        throw GitException("Failed to write the rebase editor plan");
    QTextStream out(&planFile);
    for (const QString &line : instructions)
        out << line << '\n';
    planFile.close();
    // The plan is positional per invocation: restart the counter with it.
    QFile countFile(messagesDir + "/count");
    if (countFile.open(QIODevice::WriteOnly)) {
        countFile.write("0");
        countFile.close();
    }
}

void GitService::prepareRebaseEditorResume(bool skipStopped) {
    // Rebuild the editor plan from the live sequencer state.
    //
    // `--continue` after a conflict stop re-runs the stopped todo entry: git
    // commits the resolved changes and invokes GIT_EDITOR for that commit's
    // message FIRST, then processes the remaining entries (every reword/squash
    // invokes the editor again). So plan line 0 must map the stopped entry —
    // identified by `stopped-sha` against the todo list this service generated
    // (the sequencer records the stopped entry in `done`, not in
    // `git-rebase-todo`, on git 2.47; stopped-sha is the authoritative marker
    // either way). A reword replays its prepared message, everything else
    // keeps git's message. `--skip` discards the stopped entry, so its plan
    // starts at the remaining todo. The todo scan filters the stopped sha out
    // so alignment holds whether or not the sequencer left it in the file.
    // Line 0 is always emitted on --continue, so the resolved commit can never
    // consume a later reword's line even if state looks odd.
    const QString gitDir = GitRunner::resolveGitDir(m_repo);
    if (!QFile::exists(gitDir + "/rebase-merge"))
        return; // no sequencer state; git will report the error itself

    // Map each todo entry that invokes the editor to its msg_N slot.
    QHash<QString, int> slotOfOid;
    int slot = 0;
    for (const Rebase::TodoEntry &entry : m_rebaseTodo) {
        if (entry.action == Rebase::Action::Reword ||
            entry.action == Rebase::Action::Squash)
            slotOfOid.insert(entry.oid, slot++);
    }
    // The sequencer writes full or abbreviated oids; match either way.
    auto sameOid = [](const QString &a, const QString &b) {
        return !a.isEmpty() && !b.isEmpty() &&
               (a == b || a.startsWith(b) || b.startsWith(a));
    };
    auto planLineForOid = [this, &slotOfOid, &sameOid](const QString &sha) -> QString {
        for (auto it = slotOfOid.constBegin(); it != slotOfOid.constEnd(); ++it) {
            if (!sameOid(it.key(), sha))
                continue;
            const QString msgPath = m_rebaseEditorDir->filePath("messages") +
                                    "/msg_" + QString::number(it.value());
            // Only reword entries get msg_N files; squash/pick slots fall
            // through to keep.
            return QFile::exists(msgPath)
                ? QStringLiteral("copy:msg_") + QString::number(it.value())
                : QStringLiteral("keep");
        }
        return QStringLiteral("keep");
    };

    const QString stoppedSha = readMarkerFile(m_repo, "rebase-merge/stopped-sha");

    QStringList instructions;
    if (!skipStopped) {
        // The resolved commit's editor invocation is always the first one.
        instructions << (stoppedSha.isEmpty() ? QStringLiteral("keep")
                                              : planLineForOid(stoppedSha));
    }
    // Remaining todo entries, in the order the sequencer will process them.
    const QStringList todoLines =
        readMarkerFile(m_repo, "rebase-merge/git-rebase-todo").split('\n');
    for (const QString &raw : todoLines) {
        const QString line = raw.trimmed();
        if (line.isEmpty() || line.startsWith('#'))
            continue;
        const QStringList parts = line.split(' ', Qt::SkipEmptyParts);
        if (parts.size() < 2)
            continue;
        if (sameOid(stoppedSha, parts.at(1)))
            continue; // already mapped as line 0 (or dropped on --skip)
        if (parts.at(0) == QLatin1String("reword"))
            instructions << planLineForOid(parts.at(1));
        else if (parts.at(0) == QLatin1String("squash"))
            instructions << QStringLiteral("keep");
        // pick/fixup/drop/exec/label/reset/break do not invoke the editor.
    }
    writeRebaseEditorPlan(instructions);
}
