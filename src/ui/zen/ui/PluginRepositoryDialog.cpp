// SPDX-License-Identifier: GPL-3.0-or-later
#include <zen/ui/PluginRepositoryDialog.h>

#include <zen/ui/BuildInfo.h>
#include <zen/ui/PluginSources.h>
#include <zen/ui/Theme.h>
#include <zen/ui/Translate.h>

#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPointer>
#include <QPushButton>

namespace zen::ui {

namespace {

QLabel* secondary(const QString& text, QWidget* parent, const QString& objectName = {}) {
    auto* label = new QLabel(text, parent);
    label->setObjectName(objectName);
    label->setWordWrap(true);
    label->setProperty("role", "secondary");
    return label;
}

QLabel* heading(const QString& text, QWidget* parent) {
    auto* label = new QLabel(text, parent);
    label->setFont(Theme::font(tokens::font::sizeBody, tokens::font::weightSemibold));
    return label;
}

} // namespace

PluginRepositoryDialog::PluginRepositoryDialog(PluginSources& sources, QWidget* parent)
    : ModernDialog(tx("Install from Repository"), parent), m_sources(sources) {
    setObjectName(QStringLiteral("pluginRepositoryDialog"));
    setMinimumWidth(520);
    QVBoxLayout* v = contentLayout();
    v->setSpacing(8);

    v->addWidget(secondary(tx("Plugins run inside %1 with your rights: only install plugins from sources you trust.")
                               .arg(QString::fromUtf8(build::kProjectName)),
                           this));
    v->addWidget(heading(tx("GitHub Repository"), this));
    auto* row = new QHBoxLayout;
    m_field = new QLineEdit(this);
    m_field->setObjectName(QStringLiteral("repositoryField"));
    m_field->setPlaceholderText(QStringLiteral("owner/name"));
    m_field->setClearButtonEnabled(true);
    row->addWidget(m_field, 1);
    m_install = new QPushButton(tx("Install"), this);
    m_install->setObjectName(QStringLiteral("installRepository"));
    row->addWidget(m_install);
    v->addLayout(row);
    v->addWidget(secondary(tx("The newest release of the repository is installed. It has to carry a .zenplugin file and its .sha256 file, as the template of the SDK makes them."),
                           this));
    connect(m_field, &QLineEdit::textChanged, this, &PluginRepositoryDialog::updateButtons);
    connect(m_field, &QLineEdit::returnPressed, this, [this] { choose(m_field->text()); });
    connect(m_install, &QPushButton::clicked, this, [this] { choose(m_field->text()); });

    v->addSpacing(6);
    v->addWidget(heading(tx("From a Catalog"), this));
    // The state of the catalogs, and the button for the plugin picked in the list below
    auto* stateRow = new QHBoxLayout;
    m_catalogState = secondary(QString(), this, QStringLiteral("catalogState"));
    stateRow->addWidget(m_catalogState, 1);
    m_installSelected = new QPushButton(tx("Install Selected"), this);
    m_installSelected->setObjectName(QStringLiteral("installSelected"));
    stateRow->addWidget(m_installSelected, 0, Qt::AlignBottom);
    v->addLayout(stateRow);
    m_plugins = new QListWidget(this);
    m_plugins->setObjectName(QStringLiteral("catalogPlugins"));
    m_plugins->setFixedHeight(160);
    m_plugins->setWordWrap(true);
    m_plugins->setSpacing(2);
    v->addWidget(m_plugins);
    connect(m_plugins, &QListWidget::currentRowChanged, this, &PluginRepositoryDialog::updateButtons);
    connect(m_plugins, &QListWidget::itemDoubleClicked, this,
            [this](QListWidgetItem* item) { choose(item->data(Qt::UserRole).toString()); });
    connect(m_installSelected, &QPushButton::clicked, this, [this] {
        if (QListWidgetItem* item = m_plugins->currentItem()) {
            choose(item->data(Qt::UserRole).toString());
        }
    });

    v->addSpacing(6);
    v->addWidget(heading(tx("Catalogs"), this));
    v->addWidget(secondary(tx("A catalog lists plugin repositories. Add one as owner/name (its catalog.json) or as the address of a catalog file."),
                           this));
    m_catalogs = new QListWidget(this);
    m_catalogs->setObjectName(QStringLiteral("catalogList"));
    m_catalogs->setFixedHeight(72);
    m_catalogs->addItems(PluginSources::catalogSources());
    v->addWidget(m_catalogs);
    auto* catalogRow = new QHBoxLayout;
    m_newCatalog = new QLineEdit(this);
    m_newCatalog->setObjectName(QStringLiteral("catalogField"));
    m_newCatalog->setPlaceholderText(tx("owner/name or https://…/catalog.json"));
    catalogRow->addWidget(m_newCatalog, 1);
    auto* add = new QPushButton(tx("Add"), this);
    add->setObjectName(QStringLiteral("addCatalog"));
    catalogRow->addWidget(add);
    auto* remove = new QPushButton(tx("Remove"), this);
    remove->setObjectName(QStringLiteral("removeCatalog"));
    catalogRow->addWidget(remove);
    v->addLayout(catalogRow);
    auto addCatalog = [this] {
        const QString source = m_newCatalog->text().trimmed();
        if (PluginSources::catalogUrl(source).isEmpty()) {
            m_catalogState->setText(tx("“%1” is not a catalog address.").arg(source));
            return;
        }
        QStringList saved = PluginSources::catalogSources();
        if (!saved.contains(source)) {
            saved << source;
            PluginSources::setCatalogSources(saved);
            m_catalogs->addItem(source);
        }
        m_newCatalog->clear();
        reloadCatalogs();
    };
    connect(add, &QPushButton::clicked, this, addCatalog);
    connect(m_newCatalog, &QLineEdit::returnPressed, this, addCatalog);
    connect(remove, &QPushButton::clicked, this, [this] {
        QListWidgetItem* item = m_catalogs->currentItem();
        if (!item) {
            return;
        }
        QStringList saved = PluginSources::catalogSources();
        saved.removeAll(item->text());
        PluginSources::setCatalogSources(saved);
        delete item;
        reloadCatalogs();
    });

    addButton(tx("Cancel"), false, QDialog::Rejected);
    updateButtons();
    reloadCatalogs();
}

void PluginRepositoryDialog::reloadCatalogs() {
    m_plugins->clear();
    const bool none = PluginSources::catalogSources().isEmpty();
    m_catalogState->setText(none ? tx("No catalogs are added yet.") : tx("Reading the catalogs…"));
    m_plugins->setVisible(!none);
    m_installSelected->setVisible(!none);
    updateButtons();
    fitContent();
    if (none) {
        return;
    }
    const int load = ++m_loads;
    QPointer<PluginRepositoryDialog> self(this);
    m_sources.loadCatalogs([self, load](std::vector<Catalog> catalogs) {
        if (!self || load != self->m_loads) {
            return; // closed, or read again meanwhile
        }
        QStringList errors;
        for (const Catalog& catalog : catalogs) {
            if (!catalog.error.isEmpty()) {
                errors << tx("%1: %2").arg(catalog.source, catalog.error);
                continue;
            }
            for (const CatalogPlugin& plugin : catalog.plugins) {
                QStringList details{plugin.repository};
                if (!plugin.author.isEmpty()) {
                    details << plugin.author;
                }
                if (!plugin.license.isEmpty()) {
                    details << plugin.license;
                }
                details << catalog.name;
                QString text = plugin.name + u'\n' + details.join(QStringLiteral(" · "));
                if (!plugin.description.isEmpty()) {
                    text += u'\n' + plugin.description;
                }
                auto* item = new QListWidgetItem(text, self->m_plugins);
                item->setData(Qt::UserRole, plugin.repository);
                item->setToolTip(plugin.description);
            }
        }
        if (!errors.isEmpty()) {
            self->m_catalogState->setText(errors.join(u'\n'));
        } else if (self->m_plugins->count() == 0) {
            self->m_catalogState->setText(tx("The catalogs list no plugins."));
        } else {
            self->m_catalogState->setText(tx("Plugins in the catalogs: %1").arg(self->m_plugins->count()));
        }
        self->updateButtons();
        self->fitContent();
    });
}

void PluginRepositoryDialog::fitContent() {
    // Messages of the catalogs can take more lines than before: grow instead of squeezing.
    layout()->activate();
    const int wanted = sizeHint().height();
    if (height() < wanted) {
        resize(width(), wanted);
    }
}

void PluginRepositoryDialog::choose(const QString& repository) {
    const QString repo = parseRepository(repository);
    if (repo.isEmpty()) {
        return;
    }
    m_repository = repo;
    accept();
}

void PluginRepositoryDialog::updateButtons() {
    m_install->setEnabled(!parseRepository(m_field->text()).isEmpty());
    m_installSelected->setEnabled(m_plugins->currentItem() != nullptr);
}

} // namespace zen::ui
