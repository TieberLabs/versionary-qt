#include "ui/WorktreeCreateDialog.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QLineEdit>
#include <QPushButton>
#include <QtTest/QtTest>

class TestWorktreeCreateDialog : public QObject {
    Q_OBJECT
private slots:
    void initTestCase() {
        QCoreApplication::setOrganizationName("VersionaryTest");
        QCoreApplication::setApplicationName("VersionaryTest");
    }

    void validation_newBranch() {
        QStringList branches = {"main", "develop"};
        QStringList tags = {"v1.0.0"};
        WorktreeCreateDialog dlg(branches, tags);

        // Set destination
        dlg.findChild<QLineEdit *>()->setText("/tmp/worktree");
        // Enable new branch
        QCheckBox *newBranchCheck = dlg.findChild<QCheckBox *>("", Qt::FindDirectChildrenOnly);
        // Find the "Create new branch" checkbox
        QList<QCheckBox *> checkboxes = dlg.findChildren<QCheckBox *>();
        QVERIFY(checkboxes.size() >= 2); // newBranchCheck + checkoutCheck
        checkboxes[0]->setChecked(true); // Create new branch

        QLineEdit *branchEdit = dlg.findChild<QLineEdit *>("", Qt::FindDirectChildrenOnly);
        QList<QLineEdit *> edits = dlg.findChildren<QLineEdit *>();
        QVERIFY(edits.size() >= 2); // destEdit + branchEdit
        edits[1]->setText("new-feature"); // branch name

        QVERIFY(dlg.newBranch());
        QCOMPARE(dlg.sourceRef(), QString("new-feature"));
        QCOMPARE(dlg.startPoint(), QString("main")); // first branch as start point
        QCOMPARE(dlg.destinationPath(), QString("/tmp/worktree"));
        QVERIFY(dlg.checkout());
    }

    void validation_existingRef() {
        QStringList branches = {"main", "develop"};
        QStringList tags = {"v1.0.0"};
        WorktreeCreateDialog dlg(branches, tags);

        QList<QLineEdit *> edits = dlg.findChildren<QLineEdit *>();
        edits[0]->setText("/tmp/worktree"); // destination

        QComboBox *sourceCombo = dlg.findChild<QComboBox *>();
        QVERIFY(sourceCombo);
        sourceCombo->setCurrentText("feature-branch");

        QVERIFY(!dlg.newBranch());
        QCOMPARE(dlg.sourceRef(), QString("feature-branch"));
        QCOMPARE(dlg.startPoint(), QString(""));
        QCOMPARE(dlg.destinationPath(), QString("/tmp/worktree"));
    }

    void validation_emptyDestination() {
        QStringList branches = {"main"};
        QStringList tags = {};
        WorktreeCreateDialog dlg(branches, tags);

        // No destination set
        QVERIFY(dlg.destinationPath().isEmpty());

        QList<QCheckBox *> checkboxes = dlg.findChildren<QCheckBox *>();
        checkboxes[0]->setChecked(true); // Create new branch

        QList<QLineEdit *> edits = dlg.findChildren<QLineEdit *>();
        edits[1]->setText("new-branch"); // branch name

        // Should not be valid without destination
        // The OK button should be disabled
        QDialogButtonBox *buttons = dlg.findChild<QDialogButtonBox *>();
        QVERIFY(buttons);
        QVERIFY(!buttons->button(QDialogButtonBox::Ok)->isEnabled());
    }

    void checkoutDefault() {
        QStringList branches = {"main"};
        QStringList tags = {};
        WorktreeCreateDialog dlg(branches, tags);

        QVERIFY(dlg.checkout()); // Default is checked
    }
};

QTEST_MAIN(TestWorktreeCreateDialog)
#include "test_worktreecreatedialog.moc"
