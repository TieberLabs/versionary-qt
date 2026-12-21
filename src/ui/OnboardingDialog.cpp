#include "OnboardingDialog.h"
#include "core/GitRunner.h"
#include "ui/AsyncHelper.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QSettings>
#include <QVBoxLayout>

namespace {
const char kDismissKey[] = "onboarding/dismissed";
}

OnboardingDialog::OnboardingDialog(QWidget *parent) : QDialog(parent) {
    setWindowTitle("Welcome to Versionary");
    setMinimumWidth(420);
    auto *layout = new QVBoxLayout(this);
    auto *title = new QLabel("Welcome to Versionary", this);
    title->setProperty("class", "header");
    m_status = new QLabel("Checking for Git…", this);
    m_status->setWordWrap(true);
    m_status->setObjectName("onboardingStatus");
    // Indeterminate bar makes the pending state visible while the git probe
    // runs on a worker thread (a broken install can take seconds).
    m_progress = new QProgressBar(this);
    m_progress->setRange(0, 0);
    m_progress->setTextVisible(false);
    m_progress->setObjectName("onboardingProgress");
    m_progress->setVisible(false);
    auto *buttons = new QHBoxLayout();
    m_primary = new QPushButton("Next", this);
    m_primary->setProperty("class", "primary");
    m_primary->setEnabled(false);
    m_primary->setObjectName("onboardingNext");
    m_refresh = new QPushButton("Refresh", this);
    m_refresh->setObjectName("onboardingRefresh");
    auto *skip = new QPushButton("Skip", this);
    buttons->addStretch();
    buttons->addWidget(m_refresh);
    buttons->addWidget(skip);
    buttons->addWidget(m_primary);
    layout->addWidget(title);
    layout->addWidget(m_status);
    layout->addWidget(m_progress);
    layout->addLayout(buttons);
    connect(m_refresh, &QPushButton::clicked, this, &OnboardingDialog::checkGit);
    connect(skip, &QPushButton::clicked, this, [&] {
        dismiss();
        reject();
    });
    connect(m_primary, &QPushButton::clicked, this, [&] {
        dismiss();
        accept(); // MainWindow opens Settings next
    });
    checkGit();
}

bool OnboardingDialog::shouldShow(bool hasRepositories) {
    if (hasRepositories)
        return false;
    return !QSettings().value(kDismissKey, false).toBool();
}

void OnboardingDialog::dismiss() { QSettings().setValue(kDismissKey, true); }

void OnboardingDialog::checkGit() {
    if (m_checking)
        return;
    m_checking = true;
    m_refresh->setEnabled(false);
    m_primary->setEnabled(false);
    m_status->setText("Checking for Git…");
    m_progress->setVisible(true);

    // Probing git can block for seconds (missing wrapper, slow install,
    // credential helper). Never run it on the GUI thread: hand it to a
    // worker and update the UI when it finishes.
    runBackground<bool>(
        this, [] { return GitRunner::isGitInstalled(); },
        [this](bool installed) {
            m_checking = false;
            m_progress->setVisible(false);
            m_refresh->setEnabled(true);
            if (installed) {
                m_status->setText("Git was detected. Click Next to continue setup.");
                m_primary->setEnabled(true);
            } else {
                m_status->setText("Git was not detected. Install Git, then click Refresh.");
                m_primary->setEnabled(false);
            }
        },
        [this](const QString &error) {
            m_checking = false;
            m_progress->setVisible(false);
            m_refresh->setEnabled(true);
            m_status->setText(
                QString("Could not check for Git: %1 Click Refresh to try again.")
                    .arg(error));
            m_primary->setEnabled(false);
        });
}

void OnboardingDialog::goToSettings() { accept(); }
