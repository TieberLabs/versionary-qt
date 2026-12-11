#include "git/RebaseSequence.h"
#include "models/GitTypes.h"

#include <QtTest/QtTest>

class TestRebaseSequence : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        qRegisterMetaType<Rebase::Action>("Rebase::Action");
        qRegisterMetaType<Rebase::TodoEntry>("Rebase::TodoEntry");
        qRegisterMetaType<Rebase::TodoList>("Rebase::TodoList");
    }

    // --- Basic parsing tests ---

    void parseSimplePick() {
        const QString text = "pick abc1234 Initial commit\n";
        const Rebase::TodoList list = Rebase::parseTodoList(text);

        QCOMPARE(list.size(), 1);
        QCOMPARE(list[0].action, Rebase::Action::Pick);
        QCOMPARE(list[0].shortOid, QString("abc1234"));
        QCOMPARE(list[0].message, QString("Initial commit"));
    }

    void parseMultipleActions() {
        const QString text =
            "pick abc1234 First commit\n"
            "reword def5678 Second commit\n"
            "squash ghi9012 Third commit\n"
            "fixup jkl3456 Fourth commit\n"
            "drop mno7890 Fifth commit\n";

        const Rebase::TodoList list = Rebase::parseTodoList(text);

        QCOMPARE(list.size(), 5);
        QCOMPARE(list[0].action, Rebase::Action::Pick);
        QCOMPARE(list[1].action, Rebase::Action::Reword);
        QCOMPARE(list[2].action, Rebase::Action::Squash);
        QCOMPARE(list[3].action, Rebase::Action::Fixup);
        QCOMPARE(list[4].action, Rebase::Action::Drop);
    }

    void parseShortActionNames() {
        const QString text =
            "p abc1234 Pick\n"
            "r def5678 Reword\n"
            "e ghi9012 Edit\n"
            "s jkl3456 Squash\n"
            "f mno7890 Fixup\n"
            "d pqr1234 Drop\n";

        const Rebase::TodoList list = Rebase::parseTodoList(text);

        QCOMPARE(list.size(), 6);
        QCOMPARE(list[0].action, Rebase::Action::Pick);
        QCOMPARE(list[1].action, Rebase::Action::Reword);
        QCOMPARE(list[2].action, Rebase::Action::Edit);
        QCOMPARE(list[3].action, Rebase::Action::Squash);
        QCOMPARE(list[4].action, Rebase::Action::Fixup);
        QCOMPARE(list[5].action, Rebase::Action::Drop);
    }

    void parseIgnoresComments() {
        const QString text =
            "# This is a comment\n"
            "pick abc1234 Real commit\n"
            "# Another comment\n"
            "reword def5678 Another commit\n";

        const Rebase::TodoList list = Rebase::parseTodoList(text);

        QCOMPARE(list.size(), 2);
        QCOMPARE(list[0].action, Rebase::Action::Pick);
        QCOMPARE(list[1].action, Rebase::Action::Reword);
    }

    void parseExecAction() {
        const QString text = "exec make test\n";
        const Rebase::TodoList list = Rebase::parseTodoList(text);

        QCOMPARE(list.size(), 1);
        QCOMPARE(list[0].action, Rebase::Action::Exec);
        QCOMPARE(list[0].execCommand, QString("make test"));
    }

    void parseLabelResetMerge() {
        const QString text =
            "label mylabel\n"
            "reset mylabel\n"
            "merge -C abc1234 mylabel\n";

        const Rebase::TodoList list = Rebase::parseTodoList(text);

        QCOMPARE(list.size(), 3);
        QCOMPARE(list[0].action, Rebase::Action::Label);
        QCOMPARE(list[0].label, QString("mylabel"));
        QCOMPARE(list[1].action, Rebase::Action::Reset);
        QCOMPARE(list[1].label, QString("mylabel"));
        QCOMPARE(list[2].action, Rebase::Action::Merge);
        QCOMPARE(list[2].label, QString("mylabel"));
    }

    // --- Generation tests ---

    void generateTodoListFromCommits() {
        QList<CommitInfo> commits;
        CommitInfo c1; c1.oid = "aaaaaaa11111111111111111111111111111111"; c1.message = "First";
        CommitInfo c2; c2.oid = "bbbbbbb22222222222222222222222222222222"; c2.message = "Second";
        CommitInfo c3; c3.oid = "ccccccc33333333333333333333333333333333"; c3.message = "Third";
        commits << c1 << c2 << c3;

        const Rebase::TodoList list = Rebase::generateTodoList(commits);

        QCOMPARE(list.size(), 3);
        // Should be in chronological order (oldest first)
        QCOMPARE(list[0].shortOid, QString("aaaaaaa"));
        QCOMPARE(list[0].message, QString("First"));
        QCOMPARE(list[1].shortOid, QString("bbbbbbb"));
        QCOMPARE(list[2].shortOid, QString("ccccccc"));
    }

    void generateEmptyList() {
        QList<CommitInfo> commits;
        const Rebase::TodoList list = Rebase::generateTodoList(commits);
        QCOMPARE(list.size(), 0);
    }

    // --- Serialization tests ---

    void serializeTodoList() {
        Rebase::TodoList list;
        Rebase::TodoEntry e1; e1.action = Rebase::Action::Pick; e1.shortOid = "abc1234"; e1.message = "First";
        Rebase::TodoEntry e2; e2.action = Rebase::Action::Squash; e2.shortOid = "def5678"; e2.message = "Second";
        list << e1 << e2;

        const QString text = Rebase::todoListToText(list);

        QVERIFY(text.contains("pick abc1234 First"));
        QVERIFY(text.contains("squash def5678 Second"));
        QVERIFY(text.contains("# This is a combination of commits"));
        QVERIFY(text.contains("# If you remove a line here THAT COMMIT WILL BE LOST"));
    }

    void serializeExecAction() {
        Rebase::TodoList list;
        Rebase::TodoEntry e; e.action = Rebase::Action::Exec; e.execCommand = "make test";
        list << e;

        const QString text = Rebase::todoListToText(list);
        QVERIFY(text.contains("exec make test"));
    }

    void serializeLabelResetMerge() {
        Rebase::TodoList list;
        Rebase::TodoEntry e1; e1.action = Rebase::Action::Label; e1.label = "mylabel";
        Rebase::TodoEntry e2; e2.action = Rebase::Action::Reset; e2.label = "mylabel";
        Rebase::TodoEntry e3; e3.action = Rebase::Action::Merge; e3.label = "mylabel";
        list << e1 << e2 << e3;

        const QString text = Rebase::todoListToText(list);
        QVERIFY(text.contains("label mylabel"));
        QVERIFY(text.contains("reset mylabel"));
        QVERIFY(text.contains("merge"));
    }

    // --- Round-trip tests ---

    void roundTripParseSerialize() {
        const QString original =
            "pick abc1234 First commit\n"
            "reword def5678 Second commit\n"
            "squash ghi9012 Third commit\n";

        const Rebase::TodoList parsed = Rebase::parseTodoList(original);
        const QString serialized = Rebase::todoListToText(parsed);
        const Rebase::TodoList reparsed = Rebase::parseTodoList(serialized);

        QCOMPARE(reparsed.size(), parsed.size());
        for (int i = 0; i < parsed.size(); ++i) {
            QCOMPARE(reparsed[i].action, parsed[i].action);
            QCOMPARE(reparsed[i].shortOid, parsed[i].shortOid);
            QCOMPARE(reparsed[i].message, parsed[i].message);
        }
    }

    // --- Validation tests ---

    void validateValidList() {
        Rebase::TodoList list;
        Rebase::TodoEntry e1; e1.action = Rebase::Action::Pick; e1.oid = "abc1234567890"; e1.shortOid = "abc1234"; e1.message = "First";
        Rebase::TodoEntry e2; e2.action = Rebase::Action::Squash; e2.oid = "def5678901234"; e2.shortOid = "def5678"; e2.message = "Second";
        list << e1 << e2;

        const Rebase::ValidationResult result = Rebase::validateTodoList(list);
        QVERIFY(result.valid);
        QVERIFY(result.errorMessage.isEmpty());
    }

    void validateEmptyList() {
        Rebase::TodoList list;
        const Rebase::ValidationResult result = Rebase::validateTodoList(list);
        QVERIFY(!result.valid);
        QVERIFY(result.errorMessage.contains("empty"));
    }

    void validateFirstCommitNotSquash() {
        Rebase::TodoList list;
        Rebase::TodoEntry e1; e1.action = Rebase::Action::Squash; e1.oid = "abc1234567890"; e1.shortOid = "abc1234"; e1.message = "First";
        list << e1;

        const Rebase::ValidationResult result = Rebase::validateTodoList(list);
        QVERIFY(!result.valid);
        QVERIFY(result.errorMessage.contains("First commit cannot be"));
    }

    void validateFirstCommitNotFixup() {
        Rebase::TodoList list;
        Rebase::TodoEntry e1; e1.action = Rebase::Action::Fixup; e1.oid = "abc1234567890"; e1.shortOid = "abc1234"; e1.message = "First";
        list << e1;

        const Rebase::ValidationResult result = Rebase::validateTodoList(list);
        QVERIFY(!result.valid);
        QVERIFY(result.errorMessage.contains("First commit cannot be"));
    }

    void validateSquashAfterDrop() {
        Rebase::TodoList list;
        Rebase::TodoEntry e1; e1.action = Rebase::Action::Drop; e1.oid = "abc1234567890"; e1.shortOid = "abc1234"; e1.message = "First";
        Rebase::TodoEntry e2; e2.action = Rebase::Action::Squash; e2.oid = "def5678901234"; e2.shortOid = "def5678"; e2.message = "Second";
        list << e1 << e2;

        const Rebase::ValidationResult result = Rebase::validateTodoList(list);
        QVERIFY(!result.valid);
        QVERIFY(result.errorMessage.contains("must follow"));
    }

    void validateSquashAfterPick() {
        Rebase::TodoList list;
        Rebase::TodoEntry e1; e1.action = Rebase::Action::Pick; e1.oid = "abc1234567890"; e1.shortOid = "abc1234"; e1.message = "First";
        Rebase::TodoEntry e2; e2.action = Rebase::Action::Squash; e2.oid = "def5678901234"; e2.shortOid = "def5678"; e2.message = "Second";
        list << e1 << e2;

        const Rebase::ValidationResult result = Rebase::validateTodoList(list);
        QVERIFY(result.valid);
    }

    void validateFixupAfterReword() {
        Rebase::TodoList list;
        Rebase::TodoEntry e1; e1.action = Rebase::Action::Reword; e1.oid = "abc1234567890"; e1.shortOid = "abc1234"; e1.message = "First";
        Rebase::TodoEntry e2; e2.action = Rebase::Action::Fixup; e2.oid = "def5678901234"; e2.shortOid = "def5678"; e2.message = "Second";
        list << e1 << e2;

        const Rebase::ValidationResult result = Rebase::validateTodoList(list);
        QVERIFY(result.valid);
    }

    void validateAllDropped() {
        Rebase::TodoList list;
        Rebase::TodoEntry e1; e1.action = Rebase::Action::Drop; e1.oid = "abc1234567890"; e1.shortOid = "abc1234"; e1.message = "First";
        Rebase::TodoEntry e2; e2.action = Rebase::Action::Drop; e2.oid = "def5678901234"; e2.shortOid = "def5678"; e2.message = "Second";
        list << e1 << e2;

        const Rebase::ValidationResult result = Rebase::validateTodoList(list);
        QVERIFY(!result.valid);
        QVERIFY(result.errorMessage.contains("No commits to apply"));
    }

    // --- Reorder tests ---

    void reorderCommits() {
        Rebase::TodoList original;
        Rebase::TodoEntry e1; e1.action = Rebase::Action::Pick; e1.oid = "aaa"; e1.shortOid = "aaa"; e1.message = "First"; e1.originalIndex = 0;
        Rebase::TodoEntry e2; e2.action = Rebase::Action::Pick; e2.oid = "bbb"; e2.shortOid = "bbb"; e2.message = "Second"; e2.originalIndex = 1;
        Rebase::TodoEntry e3; e3.action = Rebase::Action::Pick; e3.oid = "ccc"; e3.shortOid = "ccc"; e3.message = "Third"; e3.originalIndex = 2;
        original << e1 << e2 << e3;

        // Reorder: Third, First, Second
        Rebase::TodoList modified;
        Rebase::TodoEntry m1; m1.action = Rebase::Action::Pick; m1.oid = "ccc"; m1.shortOid = "ccc"; m1.message = "Third"; m1.originalIndex = 2;
        Rebase::TodoEntry m2; m2.action = Rebase::Action::Pick; m2.oid = "aaa"; m2.shortOid = "aaa"; m2.message = "First"; m2.originalIndex = 0;
        Rebase::TodoEntry m3; m3.action = Rebase::Action::Pick; m3.oid = "bbb"; m3.shortOid = "bbb"; m3.message = "Second"; m3.originalIndex = 1;
        modified << m1 << m2 << m3;

        const Rebase::TodoList result = Rebase::applyModifications(original, modified);
        QCOMPARE(result.size(), 3);
        QCOMPARE(result[0].shortOid, QString("ccc"));
        QCOMPARE(result[1].shortOid, QString("aaa"));
        QCOMPARE(result[2].shortOid, QString("bbb"));
        QCOMPARE(result[0].originalIndex, 2);
        QCOMPARE(result[1].originalIndex, 0);
        QCOMPARE(result[2].originalIndex, 1);
    }

    // --- findRebaseBase tests ---

    void findRebaseBaseFromCommits() {
        QList<CommitInfo> allCommits;
        CommitInfo c1; c1.oid = "aaaaaaa11111111111111111111111111111111"; c1.parents << "parent1";
        CommitInfo c2; c2.oid = "bbbbbbb22222222222222222222222222222222"; c2.parents << "parent2";
        allCommits << c1 << c2;

        Rebase::TodoList list;
        Rebase::TodoEntry e; e.action = Rebase::Action::Pick; e.oid = "aaaaaaa11111111111111111111111111111111"; e.shortOid = "aaaaaaa"; e.message = "First";
        list << e;

        const QString base = Rebase::findRebaseBase(list, allCommits);
        QCOMPARE(base, QString("parent1"));
    }

    void findRebaseBaseSkipsDropped() {
        QList<CommitInfo> allCommits;
        CommitInfo c1; c1.oid = "aaaaaaa11111111111111111111111111111111"; c1.parents << "parent1";
        CommitInfo c2; c2.oid = "bbbbbbb22222222222222222222222222222222"; c2.parents << "parent2";
        allCommits << c1 << c2;

        Rebase::TodoList list;
        Rebase::TodoEntry e1; e1.action = Rebase::Action::Drop; e1.oid = "aaaaaaa11111111111111111111111111111111"; e1.shortOid = "aaaaaaa"; e1.message = "First";
        Rebase::TodoEntry e2; e2.action = Rebase::Action::Pick; e2.oid = "bbbbbbb22222222222222222222222222222222"; e2.shortOid = "bbbbbbb"; e2.message = "Second";
        list << e1 << e2;

        const QString base = Rebase::findRebaseBase(list, allCommits);
        QCOMPARE(base, QString("parent2"));
    }

    // --- Complex message handling ---

    void parseCommitMessageWithSpaces() {
        const QString text = "pick abc1234 This is a commit message with spaces\n";
        const Rebase::TodoList list = Rebase::parseTodoList(text);

        QCOMPARE(list.size(), 1);
        QCOMPARE(list[0].message, QString("This is a commit message with spaces"));
    }

    void parseCommitMessageWithSpecialChars() {
        const QString text = "pick abc1234 Fix: handle 'quotes' and \"double quotes\" & symbols\n";
        const Rebase::TodoList list = Rebase::parseTodoList(text);

        QCOMPARE(list.size(), 1);
        QCOMPARE(list[0].message, QString("Fix: handle 'quotes' and \"double quotes\" & symbols"));
    }

    // --- Action string conversion ---

    void actionToStringAndBack() {
        const QVector<Rebase::Action> actions = {
            Rebase::Action::Pick, Rebase::Action::Reword, Rebase::Action::Edit,
            Rebase::Action::Squash, Rebase::Action::Fixup, Rebase::Action::Exec,
            Rebase::Action::Drop, Rebase::Action::Break, Rebase::Action::Label,
            Rebase::Action::Reset, Rebase::Action::Merge
        };

        for (Rebase::Action action : actions) {
            const QString str = Rebase::actionToString(action);
            QVERIFY(!str.isEmpty());
            QCOMPARE(Rebase::actionFromString(str), action);
            // Also test short form. Git's abbreviations collide for "reset"
            // ("r" is reword, reset is "t") and exec ("e" is edit, exec is
            // "x"), so use the real table instead of left(1).
            const QHash<Rebase::Action, QString> shortForms = {
                {Rebase::Action::Pick, "p"},    {Rebase::Action::Reword, "r"},
                {Rebase::Action::Edit, "e"},    {Rebase::Action::Squash, "s"},
                {Rebase::Action::Fixup, "f"},   {Rebase::Action::Exec, "x"},
                {Rebase::Action::Drop, "d"},    {Rebase::Action::Break, "b"},
                {Rebase::Action::Label, "l"},   {Rebase::Action::Reset, "t"},
                {Rebase::Action::Merge, "m"},
            };
            QCOMPARE(Rebase::actionFromString(shortForms.value(action)), action);
        }
    }

    // --- Coverage additions (t_581f6297): index recovery, invalid-entry
    // --- serialization, and findRebaseBase edge cases ---

    void applyModificationsRecoversOriginalIndexByOid() {
        Rebase::TodoList original;
        Rebase::TodoEntry e1; e1.action = Rebase::Action::Pick; e1.oid = "aaa"; e1.shortOid = "aaa"; e1.message = "First"; e1.originalIndex = 0;
        Rebase::TodoEntry e2; e2.action = Rebase::Action::Pick; e2.oid = "bbb"; e2.shortOid = "bbb"; e2.message = "Second"; e2.originalIndex = 1;
        original << e1 << e2;

        // Entries produced by user edits may not carry an originalIndex yet;
        // applyModifications must recover it by matching oids against the
        // original list (the branch reorderCommits does not exercise, since
        // it pre-sets indices on both sides).
        Rebase::TodoList modified;
        Rebase::TodoEntry m1; m1.action = Rebase::Action::Squash; m1.oid = "bbb"; m1.shortOid = "bbb"; m1.message = "Second"; m1.originalIndex = -1;
        Rebase::TodoEntry m2; m2.action = Rebase::Action::Pick; m2.oid = "aaa"; m2.shortOid = "aaa"; m2.message = "First"; m2.originalIndex = -1;
        modified << m1 << m2;

        const Rebase::TodoList result = Rebase::applyModifications(original, modified);
        QCOMPARE(result.size(), 2);
        QCOMPARE(result[0].shortOid, QString("bbb"));
        QCOMPARE(result[0].originalIndex, 1);
        QCOMPARE(result[0].action, Rebase::Action::Squash);
        QCOMPARE(result[1].shortOid, QString("aaa"));
        QCOMPARE(result[1].originalIndex, 0);
    }

    void serializeSkipsInvalidEntries() {
        Rebase::TodoList list;
        Rebase::TodoEntry good; good.action = Rebase::Action::Pick; good.shortOid = "abc1234"; good.message = "First";
        Rebase::TodoEntry missingOid; missingOid.action = Rebase::Action::Pick; missingOid.shortOid = ""; missingOid.message = "NoOidSubject";
        Rebase::TodoEntry invalidAction; invalidAction.action = Rebase::Action::Invalid;
        list << good << missingOid << invalidAction;

        const QString text = Rebase::todoListToText(list);
        QVERIFY(text.contains("pick abc1234 First"));
        QVERIFY(!text.contains("NoOidSubject"));

        // No non-comment line may be empty or malformed: exactly one command
        // line survives, and it is the valid entry.
        int commandLines = 0;
        QString onlyCommand;
        const QStringList all = text.split('\n', Qt::SkipEmptyParts);
        for (const QString &line : all) {
            if (line.startsWith('#')) continue;
            ++commandLines;
            onlyCommand = line;
        }
        QCOMPARE(commandLines, 1);
        QCOMPARE(onlyCommand, QString("pick abc1234 First"));
    }

    void findRebaseBaseSkipsNonCommitEntries() {
        QList<CommitInfo> allCommits;
        CommitInfo c1; c1.oid = "aaaaaaa11111111111111111111111111111111"; c1.parents << "parent1";
        allCommits << c1;

        // break/exec/label lines carry no committish and must be skipped
        // when locating the rebase base.
        Rebase::TodoList list;
        Rebase::TodoEntry brk; brk.action = Rebase::Action::Break;
        Rebase::TodoEntry exe; exe.action = Rebase::Action::Exec; exe.execCommand = "make test";
        Rebase::TodoEntry lbl; lbl.action = Rebase::Action::Label; lbl.label = "start";
        Rebase::TodoEntry pick; pick.action = Rebase::Action::Pick; pick.oid = "aaaaaaa11111111111111111111111111111111"; pick.shortOid = "aaaaaaa"; pick.message = "First";
        list << brk << exe << lbl << pick;

        QCOMPARE(Rebase::findRebaseBase(list, allCommits), QString("parent1"));
    }

    void findRebaseBaseRootCommitReturnsEmpty() {
        QList<CommitInfo> allCommits;
        CommitInfo c1; c1.oid = "aaaaaaa11111111111111111111111111111111"; // root: no parents
        allCommits << c1;

        Rebase::TodoList list;
        Rebase::TodoEntry pick; pick.action = Rebase::Action::Pick; pick.oid = "aaaaaaa11111111111111111111111111111111"; pick.shortOid = "aaaaaaa"; pick.message = "Root";
        list << pick;

        // Rebasing a root commit has no base — callers treat empty as "onto nothing".
        QCOMPARE(Rebase::findRebaseBase(list, allCommits), QString());
    }

};

QTEST_MAIN(TestRebaseSequence)
#include "test_rebase.moc"
