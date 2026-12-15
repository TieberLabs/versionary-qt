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

        // The editable source combo owns an internal QLineEdit, so look
        // widgets up by objectName instead of by child order.
        QVERIFY(dlg.findChild<QLineEdit *>("destEdit"));
        QVERIFY(dlg.findChild<QCheckBox *>("newBranchCheck"));
        QVERIFY(dlg.findChild<QLineEdit *>("branchEdit"));
        dlg.findChild<QLineEdit *>("destEdit")->setText("/tmp/worktree");
        dlg.findChild<QCheckBox *>("newBranchCheck")->setChecked(true); // Create new branch
        dlg.findChild<QLineEdit *>("branchEdit")->setText("new-feature"); // branch name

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

        dlg.findChild<QLineEdit *>("destEdit")->setText("/tmp/worktree"); // destination

        QComboBox *sourceCombo = dlg.findChild<QComboBox *>("sourceCombo");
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

        dlg.findChild<QCheckBox *>("newBranchCheck")->setChecked(true); // Create new branch
        dlg.findChild<QLineEdit *>("branchEdit")->setText("new-branch"); // branch name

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
