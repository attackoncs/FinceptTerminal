#pragma once
// TabBarCatalog — top-nav tab ids + English msgids (hardcoded; display via tr / translate).

#include <QString>
#include <QVector>

namespace fincept::i18n {

struct TabBarEntry {
    QString id;    // stable screen / route key (Latin)
    QString msgid; // English source key for Qt Linguist (context fincept::ui::TabBar)
};

class TabBarCatalog {
  public:
    /// Qt translate context; must match <name> in fincept_*.ts.
    static QString context();

    /// Tabs in display order.
    static const QVector<TabBarEntry>& entries();

    /// Current UI language label for msgid (falls back to msgid if no translator).
    static QString label(const QString& msgid);
};

} // namespace fincept::i18n
