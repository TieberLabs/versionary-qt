#include "ui/MergeBackDialog.h"

#include <QtTest/QtTest>

class TestMergeBackDialog : public QObject {
    Q_OBJECT
private slots:
    void initTestCase() {
        QCoreApplication::setOrganizationName("VersionaryTest");
        QCoreApplication::setApplicationName("VersionaryTest");
    }

    void getters_defaultValues() {
        QStringList targetBranches = {"main", "develop", "release"};
        MergeBackDialog dlg("/path/to/worktree", targetBranches);

        QCOMPARE(dlg.sourceBranch(), QString(""));
        QCOMPARE(dlg.targetBranch(), QString("main")); // first item
        QCOMPARE(dlg.strategy(), MergeBackDialog::Merge); // first item
        QVERIFY(!dlg.deleteAfterMerge());
        QVERIFY(dlg.abortOnConflict()); // Default true
    }

    void setSourceBranch_existing() {
        QStringList targetBranches = {"main", "develop"};
        MergeBackDialog dlg("/path/to/worktree", targetBranches);

        dlg.setSourceBranch("feature-branch");
        QCOMPARE(dlg.sourceBranch(), QString("feature-branch"));
    }

    void setSourceBranch_new() {
        QStringList targetBranches = {"main", "develop"};
        MergeBackDialog dlg("/path/to/worktree", targetBranches);

        dlg.setSourceBranch("new-feature");
        QCOMPARE(dlg.sourceBranch(), QString("new-feature"));
        // Should be added to combo
        QComboBox *sourceCombo = dlg.findChild<QComboBox *>();
        QVERIFY(sourceCombo);
        QCOMPARE(sourceCombo->count(), 1);
        QCOMPARE(sourceCombo->itemText(0), QString("new-feature"));
    }

    void strategySelection() {
        QStringList targetBranches = {"main"};
        MergeBackDialog dlg("/path/to/worktree", targetBranches);

        QComboBox *strategyCombo = dlg.findChildren<QComboBox *>()[2]; // 3rd combo is strategy
        strategyCombo->setCurrentIndex(1); // Rebase
        QCOMPARE(dlg.strategy(), MergeBackDialog::Rebase);

        strategyCombo->setCurrentIndex(2); // Squash
        QCOMPARE(dlg.strategy(), MergeBackDialog::Squash);

        strategyCombo->setCurrentIndex(3); // FastForwardOnly
        QCOMPARE(dlg.strategy(), MergeBackDialog::FastForwardOnly);
    }

    void optionsToggle() {
        QStringList targetBranches = {"main"};
        MergeBackDialog dlg("/path/to/worktree", targetBranches);

        QList<QCheckBox *> checkboxes = dlg.findChildren<QCheckBox *>();
        QCOMPARE(checkboxes.size(), 2);

        // Default: deleteAfterMerge=false, abortOnConflict=true
        QVERIFY(!dlg.deleteAfterMerge());
        QVERIFY(dlg.abortOnConflict());

        checkboxes[0]->setChecked(true); // Delete after merge
        QVERIFY(dlg.deleteAfterMerge());

        checkboxes[1]->setChecked(false); // Don't abort on conflict
        QVERIFY(!dlg.abortOnConflict());
    }
};

QTEST_MAIN(TestMergeBackDialog)
#include "test_mergebackdialog.moc"
