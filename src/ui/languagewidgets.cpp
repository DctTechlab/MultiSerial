#include "language.h"
#include "../portpanel.h"
#include <QAbstractButton>
#include <QAction>
#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QTableWidget>
#include <QTabWidget>

namespace {
// Exact caption lookup is limited to UI-owned fields. Device descriptions,
// terminal documents, editable combo contents and table cells are user data.
void translateWidget(QWidget *w) {
    const auto name = w->objectName();
    w->setAccessibleName(ms::translatedCaption(w->accessibleName()));
    w->setAccessibleDescription(ms::translatedCaption(w->accessibleDescription()));
    w->setWhatsThis(ms::translatedCaption(w->whatsThis()));
    const bool deviceText = name == "sessionTitle" || name == "sessionDeviceDescription"
        || name == "sessionSerialDescription" || name == "portDeviceDescription"
        || name == "portSelector" || name == "focusContext";
    if (!deviceText) w->setToolTip(ms::translatedCaption(w->toolTip()));
    if (auto *button = qobject_cast<QAbstractButton *>(w)) {
        button->setText(ms::translatedCaption(button->text()));
        if (button->property("_label").isValid())
            button->setProperty("_label", ms::translatedCaption(button->property("_label").toString()));
    } else if (auto *label = qobject_cast<QLabel *>(w)) {
        if (!deviceText && !label->text().isEmpty()) label->setText(ms::translatedCaption(label->text()));
    } else if (auto *edit = qobject_cast<QLineEdit *>(w)) {
        edit->setPlaceholderText(ms::translatedCaption(edit->placeholderText()));
    } else if (auto *combo = qobject_cast<QComboBox *>(w)) {
        if (!combo->isEditable()) {
            const QSignalBlocker block(combo);
            for (int i = 0; i < combo->count(); ++i) {
                combo->setItemText(i, ms::translatedCaption(combo->itemText(i)));
                const auto tip = combo->itemData(i, Qt::ToolTipRole).toString();
                if (!tip.isEmpty()) combo->setItemData(i, ms::translatedCaption(tip), Qt::ToolTipRole);
            }
        }
    } else if (auto *tabs = qobject_cast<QTabWidget *>(w)) {
        for (int i = 0; i < tabs->count(); ++i) tabs->setTabText(i, ms::translatedCaption(tabs->tabText(i)));
    } else if (auto *table = qobject_cast<QTableWidget *>(w)) {
        for (int i = 0; i < table->columnCount(); ++i) {
            if (auto *item = table->horizontalHeaderItem(i)) {
                item->setText(ms::translatedCaption(item->text()));
                item->setToolTip(ms::translatedCaption(item->toolTip()));
            }
        }
    } else if (auto *spin = qobject_cast<QSpinBox *>(w)) {
        spin->setSuffix(ms::translatedCaption(spin->suffix()));
    }
}
}

void ms::translateUi(QWidget *root) {
    translateWidget(root);
    for (auto *action : root->actions()) {
        if (action->property("uiCaption").toBool())
            action->setText(translatedCaption(action->text()));
    }
    const auto children = root->findChildren<QWidget *>(QString(), Qt::FindDirectChildrenOnly);
    for (auto *child : children) {
        // A channel handles its own LanguageChange, including its live state.
        if (!qobject_cast<PortPanel *>(child)) translateUi(child);
    }
}
