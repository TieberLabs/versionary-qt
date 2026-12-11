// End-to-end "Add Branch" base handling: MainWindow must fork from the
// branch it is given (the context-menu selection) and fall back to HEAD
// when none is given (toolbar path). Drives the real dialog and service.
#include "core/GitRunner.h"
#include "ui/BranchDialog.h"
#include "ui/MainWindow.h"

#include <QApplication>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTemporaryDir>
#include <QTimer>
#include <QtTest/QtTest>

class TestBranchBase : public QObject {
    Q_OBJECT
private slots:
    void initTestCase() {
        m_tmp = new QTemporaryDir();
        QVERIFY(m_tmp->isValid());
        qputenv("XDG_CONFIG_HOME", (m_tmp->path() + "/config").toUtf8());
        qputenv("VERSIONARY_STORAGE_DIR", (m_tmp->path() + "/storage").toUtf8());
        QDir().mkpath(m_tmp->path() + "/storage");

        m_repo = m_tmp->path() + "/repo";
        QDir().mkpath(m_repo);
        GitRunner git;
        auto run = [&](const QStringList &args) {
            const GitResult r = git.run(args, m_repo);
            QVERIFY2(r.ok(), qPrintable(r.stderrText));
        };
        auto write = [&](const QString &name, const QString &content) {
            QFile f(m_repo + "/" + name);
            QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Text));
            f.write(content.toUtf8());
            f.close();
        };
        run({"init", "-b", "main", "."});
        run({"config", "user.name", "T"});
        run({"config", "user.email", "t@t.t"});
        write("a.txt", "hi\n");
        run({"add", "."});
        run({"commit", "-m", "init"});
        run({"checkout", "-qb", "feature"});
        write("b.txt", "feat\n");
        run({"add", "."});
        run({"commit", "-m", "feat"});
        run({"checkout", "-q", "main"});

        // Same storage layout the real app uses; MainWindow picks this
        // repo up on startup and selects it.
        QFile repos(m_tmp->path() + "/storage/repositories.json");
        QVERIFY(repos.open(QIODevice::WriteOnly | QIODevice::Text));
        repos.write(QString("[{\"name\":\"repo\",\"path\":\"%1\",\"branch\":\"\",\"group\":0}]")
                        .arg(m_repo)
                        .toUtf8());
        repos.close();
    }

    // Right-click "New Branch…" on a non-checked-out branch passes that
    // branch; the dialog must show it and create from it, leaving HEAD.
    void dialogCreatesFromSelectedBranch() {
        openAndCreate(QStringLiteral("feature"), QStringLiteral("feature"),
                      QStringLiteral("from-feature"));
    }

    // Toolbar path (no selection): empty base falls back to HEAD.
    void dialogFallsBackToHeadWithoutSelection() {
        openAndCreate(QString(), QStringLiteral("main"),
                      QStringLiteral("from-head"));
    }

private:
    // Opens the real Add-Branch dialog with `baseRef`, fills it in and
    // accepts, then asserts the new branch points at expectedBase's tip
    // while HEAD stays put. The dialog is modal and blocks the GUI thread,
    // so a timer fills it in from inside the dialog's nested event loop.
    void openAndCreate(const QString &baseRef, const QString &expectedBase,
                       const QString &branchName) {
        MainWindow w;
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w, 15000));
        QTest::qWait(2000); // let the repo load/refresh settle
        QTRY_VERIFY_WITH_TIMEOUT(!w.isBusy(), 15000);

        QString seenBase;
        QTimer::singleShot(800, this, [this, &seenBase, branchName] {
            auto *dlg = qobject_cast<BranchDialog *>(QApplication::activeModalWidget());
            if (!dlg)
                return;
            seenBase = dialogBaseLabel(dlg);
            if (auto *name = dlg->findChild<QLineEdit *>())
                name->setText(branchName);
            if (auto *buttons = dlg->findChild<QDialogButtonBox *>()) {
                if (auto *ok = buttons->button(QDialogButtonBox::Ok))
                    ok->click();
            }
        });
        QMetaObject::invokeMethod(&w, "openBranchDialog", Qt::DirectConnection,
                                  Q_ARG(QString, baseRef));

        QVERIFY2(!seenBase.isEmpty(), "branch dialog did not open");
        QVERIFY2(seenBase.contains(expectedBase), qPrintable(seenBase));

        const GitResult want = m_git.run({"rev-parse", expectedBase}, m_repo);
        QVERIFY2(want.ok(), qPrintable(want.stderrText));
        QTRY_VERIFY_WITH_TIMEOUT(branchTip(branchName) == want.stdoutText.trimmed(), 15000);
        QCOMPARE(currentBranch(), QString("main"));
        // Let the completion handler run before MainWindow is destroyed.
        QTRY_VERIFY_WITH_TIMEOUT(!w.isBusy(), 15000);
    }

    QString dialogBaseLabel(BranchDialog *dlg) {
        for (QLabel *l : dlg->findChildren<QLabel *>()) {
            if (l->text().startsWith(QStringLiteral("⑂ ")))
                return l->text();
        }
        return QString();
    }

    QString branchTip(const QString &branch) {
        const GitResult r = m_git.run({"rev-parse", "--verify", branch}, m_repo);
        return r.ok() ? r.stdoutText.trimmed() : QString();
    }

    QString currentBranch() {
        return m_git.run({"symbolic-ref", "--short", "HEAD"}, m_repo)
            .stdoutText.trimmed();
    }

    QTemporaryDir *m_tmp = nullptr;
    QString m_repo;
    GitRunner m_git;
};

QTEST_MAIN(TestBranchBase)
#include "test_branch_base.moc"