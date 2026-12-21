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
#include <QSignalBlocker>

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
    setMinimumWidth(560);
    QVBoxLayout* v = contentLayout();
    v->setSpacing(8);

    v->addWidget(secondary(tx("Plugins run inside %1 with your rights: only install plugins from sources you trust.")
                               .arg(QString::fromUtf8(build::kProjectName)),
                           this));
    v->addWidget(heading(tx("From a Catalog"), this));
    // The state of the catalogs, and the button for the plugin picked in the list below
    auto* stateRow = new QHBoxLayout;
    m_catalogState = secondary(QString(), this, QStringLiteral("catalogState"));
    stateRow->addWidget(m_catalogState, 1);
    m_installSelected = new QPushButton(tx("Install Selected"), this);
    m_installSelected->setObjectName(QStringLiteral("installSelected"));
    m_installSelected->setProperty("primary", true);
    stateRow->addWidget(m_installSelected, 0, Qt::AlignBottom);
    v->addLayout(stateRow);
    m_plugins = new QListWidget(this);
    m_plugins->setObjectName(QStringLiteral("catalogPlugins"));
    m_plugins->setFixedHeight(180);
    m_plugins->setWordWrap(true);
    m_plugins->setSpacing(2);
    v->addWidget(m_plugins);
    auto pick = [this](QListWidgetItem* item) {
        if (item && (item->flags() & Qt::ItemIsEnabled)) {
            chooseListed(item->data(Qt::UserRole).toInt(), item->data(Qt::UserRole + 1).toInt());
        }
    };
    connect(m_plugins, &QListWidget::currentRowChanged, this, &PluginRepositoryDialog::updateButtons);
    connect(m_plugins, &QListWidget::itemDoubleClicked, this, pick);
    connect(m_installSelected, &QPushButton::clicked, this, [this, pick] { pick(m_plugins->currentItem()); });

    v->addSpacing(6);
    v->addWidget(heading(tx("Catalogs"), this));
    v->addWidget(secondary(tx("A catalog lists plugin versions that its maintainers reviewed. Plugins from a catalog are only updated to versions it lists. The maintainers of %1 review the official catalog; add others as owner/name or as the address of a catalog file.")
                               .arg(QString::fromUtf8(build::kProjectName)),
                           this));
    m_catalogs = new QListWidget(this);
    m_catalogs->setObjectName(QStringLiteral("catalogList"));
    m_catalogs->setFixedHeight(84);
    v->addWidget(m_catalogs);
    fillCatalogList();
    connect(m_catalogs, &QListWidget::itemChanged, this, [this](QListWidgetItem* item) {
        if (item->data(Qt::UserRole).toBool()) { // the official catalog
            const bool on = item->checkState() == Qt::Checked;
            if (on != PluginSources::officialCatalogEnabled()) {
                PluginSources::setOfficialCatalogEnabled(on);
                reloadCatalogs();
            }
        }
    });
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
        const QUrl url = PluginSources::catalogUrl(source);
        if (url.isEmpty()) {
            m_catalogState->setText(tx("“%1” is not a catalog address.").arg(source));
            return;
        }
        QStringList saved = PluginSources::catalogSources();
        if (!saved.contains(source) && url != PluginSources::officialCatalog()) {
            saved << source;
            PluginSources::setCatalogSources(saved);
            fillCatalogList();
        }
        m_newCatalog->clear();
        reloadCatalogs();
    };
    connect(add, &QPushButton::clicked, this, addCatalog);
    connect(m_newCatalog, &QLineEdit::returnPressed, this, addCatalog);
    connect(m_catalogs, &QListWidget::currentItemChanged, this, [remove](QListWidgetItem* item) {
        remove->setEnabled(item && !item->data(Qt::UserRole).toBool());
    });
    remove->setEnabled(false);
    connect(remove, &QPushButton::clicked, this, [this] {
        QListWidgetItem* item = m_catalogs->currentItem();
        if (!item || item->data(Qt::UserRole).toBool()) {
            return; // the official catalog is turned off, not removed
        }
        QStringList saved = PluginSources::catalogSources();
        saved.removeAll(item->text());
        PluginSources::setCatalogSources(saved);
        delete item;
        reloadCatalogs();
    });

    v->addSpacing(6);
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
    v->addWidget(secondary(tx("Installs the newest release of the repository, as the template of the SDK makes it (a .zenplugin file and its .sha256 file). Nobody has reviewed it, and later releases are offered as updates without a review."),
                           this));
    connect(m_field, &QLineEdit::textChanged, this, &PluginRepositoryDialog::updateButtons);
    connect(m_field, &QLineEdit::returnPressed, this, [this] { choose(m_field->text()); });
    connect(m_install, &QPushButton::clicked, this, [this] { choose(m_field->text()); });

    addButton(tx("Cancel"), false, QDialog::Rejected);
    updateButtons();
    reloadCatalogs();
}

void PluginRepositoryDialog::fillCatalogList() {
    const QSignalBlocker blocker(m_catalogs);
    m_catalogs->clear();
    auto* official = new QListWidgetItem(tx("Zenolith Plugins (official, reviewed)"), m_catalogs);
    official->setData(Qt::UserRole, true);
    official->setFlags((official->flags() | Qt::ItemIsUserCheckable) & ~Qt::ItemIsEditable);
    official->setCheckState(PluginSources::officialCatalogEnabled() ? Qt::Checked : Qt::Unchecked);
    official->setToolTip(PluginSources::officialCatalog().toString());
    for (const QString& source : PluginSources::catalogSources()) {
        auto* item = new QListWidgetItem(source, m_catalogs);
        item->setData(Qt::UserRole, false);
    }
}

void PluginRepositoryDialog::reloadCatalogs() {
    m_plugins->clear();
    m_loaded.clear();
    const bool none = PluginSources::catalogSources().isEmpty() && !PluginSources::officialCatalogEnabled();
    m_catalogState->setText(none ? tx("No catalog is turned on.") : tx("Reading the catalogs…"));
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
        self->m_loaded = std::move(catalogs);
        QStringList errors;
        int usable = 0;
        for (size_t c = 0; c < self->m_loaded.size(); ++c) {
            const Catalog& catalog = self->m_loaded[c];
            if (!catalog.error.isEmpty()) {
                errors << tx("%1: %2").arg(catalog.official ? catalog.name : catalog.source, catalog.error);
                continue;
            }
            for (size_t p = 0; p < catalog.plugins.size(); ++p) {
                const CatalogPlugin& plugin = catalog.plugins[p];
                const CatalogVersion* version = plugin.newestUsable();
                QStringList details;
                if (!plugin.author.isEmpty()) {
                    details << plugin.author;
                }
                if (!plugin.license.isEmpty()) {
                    details << plugin.license;
                }
                details << (plugin.closedSource ? tx("source code not public") : tx("open source"));
                details << (catalog.official ? tx("official catalog") : catalog.name);
                QString text = version ? QStringLiteral("%1 %2").arg(plugin.name, version->version) : plugin.name;
                text += u'\n' + details.join(QStringLiteral(" · "));
                if (!plugin.description.isEmpty()) {
                    text += u'\n' + plugin.description;
                }
                if (!version) {
                    text += u'\n' + tx("No version of it runs on this computer or this version of %1.")
                                        .arg(QString::fromUtf8(build::kProjectName));
                }
                auto* item = new QListWidgetItem(text, self->m_plugins);
                item->setData(Qt::UserRole, int(c));
                item->setData(Qt::UserRole + 1, int(p));
                item->setToolTip(plugin.description);
                if (!version) {
                    item->setFlags(item->flags() & ~Qt::ItemIsEnabled);
                } else {
                    ++usable;
                }
            }
        }
        if (!errors.isEmpty()) {
            self->m_catalogState->setText(errors.join(u'\n'));
        } else if (self->m_plugins->count() == 0) {
            self->m_catalogState->setText(tx("The catalogs list no plugins yet."));
        } else {
            self->m_catalogState->setText(tx("Plugins in the catalogs: %1").arg(usable));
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
    m_choice.reset();
    accept();
}

void PluginRepositoryDialog::chooseListed(int catalog, int plugin) {
    if (catalog < 0 || size_t(catalog) >= m_loaded.size() || plugin < 0 ||
        size_t(plugin) >= m_loaded[size_t(catalog)].plugins.size()) {
        return;
    }
    const Catalog& c = m_loaded[size_t(catalog)];
    const CatalogPlugin& p = c.plugins[size_t(plugin)];
    const CatalogVersion* version = p.newestUsable();
    if (!version) {
        return;
    }
    m_repository.clear();
    m_choice = CatalogChoice{c.url, c.name, c.official, p, *version};
    accept();
}

void PluginRepositoryDialog::updateButtons() {
    m_install->setEnabled(!parseRepository(m_field->text()).isEmpty());
    const QListWidgetItem* item = m_plugins->currentItem();
    m_installSelected->setEnabled(item && (item->flags() & Qt::ItemIsEnabled));
}

} // namespace zen::ui
