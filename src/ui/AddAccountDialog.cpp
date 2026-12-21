#include "AddAccountDialog.h"

#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>

AddAccountDialog::AddAccountDialog(QWidget *parent)
    : AddAccountDialog(AuthStore::enabledProviders(), parent) {}

AddAccountDialog::AddAccountDialog(const QList<AuthStore::ProviderInfo> &providers,
                                  QWidget *parent)
    : QDialog(parent), m_providers(providers) {
    setWindowTitle("Add account");
    setMinimumWidth(400);

    auto *layout = new QVBoxLayout(this);

    auto *title = new QLabel("Connect an account", this);
    QFont titleFont = title->font();
    titleFont.setBold(true);
    title->setFont(titleFont);
    layout->addWidget(title);

    auto *form = new QFormLayout;
    m_nameEdit = new QLineEdit(this);
    m_nameEdit->setPlaceholderText("Personal or Work");
    m_nameEdit->setToolTip(
        "This name is stored locally in this app only. Browser sign-in follows.");
    form->addRow("Name:", m_nameEdit);

    m_providerCombo = new QComboBox(this);
    for (const AuthStore::ProviderInfo &provider : m_providers)
        m_providerCombo->addItem(provider.label, provider.key);
    form->addRow("Provider:", m_providerCombo);
    layout->addLayout(form);

    m_hint = new QLabel(
        "The name is local to this app and is never sent to the provider. After you press OK, "
        "your browser opens so you can sign in to that account.",
        this);
    m_hint->setProperty("class", "muted");
    m_hint->setWordWrap(true);
    layout->addWidget(m_hint);

    m_error = new QLabel(this);
    m_error->setProperty("class", "error");
    m_error->setWordWrap(true);
    m_error->setVisible(false);
    layout->addWidget(m_error);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    m_ok = buttons->button(QDialogButtonBox::Ok);
    m_ok->setText("Add & link");
    connect(buttons, &QDialogButtonBox::accepted, this, &AddAccountDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);

    connect(m_nameEdit, &QLineEdit::textChanged, this, &AddAccountDialog::updateOkState);
    connect(m_providerCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            &AddAccountDialog::updateOkState);

    if (m_providers.isEmpty()) {
        m_ok->setEnabled(false);
        m_hint->setText(
            "No OAuth providers are configured. Set a client ID and secret for GitHub, "
            "Bitbucket or GitLab in your .env file, then restart the app.");
        m_error->setText("Cannot add an account: no provider is configured.");
        m_error->setVisible(true);
    }

    updateOkState();
    m_nameEdit->setFocus();
}

QString AddAccountDialog::providerKey() const {
    return m_providerCombo->currentData().toString();
}

void AddAccountDialog::accept() {
    if (m_providers.isEmpty()) {
        m_error->setText("No OAuth provider is configured.");
        m_error->setVisible(true);
        return;
    }
    if (m_nameEdit->text().trimmed().isEmpty()) {
        m_error->setText("Enter a name for this account.");
        m_error->setVisible(true);
        m_nameEdit->setFocus();
        return; // never accept with an empty name
    }
    if (m_providerCombo->currentIndex() < 0) {
        m_error->setText("Choose a provider.");
        m_error->setVisible(true);
        return;
    }
    m_error->setVisible(false);
    QDialog::accept();
}

void AddAccountDialog::updateOkState() {
    if (!m_ok)
        return;
    m_ok->setEnabled(!m_providers.isEmpty() && m_providerCombo->currentIndex() >= 0);
}
