#pragma once
// Data Sources Screen — shared types for connector configs, connections, and UI state.

#include <QCoreApplication>
#include <QString>
#include <QStringList>
#include <QVector>

namespace fincept::screens::datasources {

// ── Field types for dynamic forms ──────────────────────────────────────────

enum class FieldType { Text, Password, Number, Url, Select, Textarea, Checkbox, File };

struct SelectOption {
    QString label;
    QString value;
};

struct FieldDef {
    QString name;
    QString label;
    FieldType type = FieldType::Text;
    QString placeholder;
    bool required = false;
    QString default_value;
    QVector<SelectOption> options; // for Select type
};

// ── Connector config (static definition of a data source type) ─────────────

enum class Category {
    Database,
    Api,
    File,
    Streaming,
    Cloud,
    TimeSeries,
    MarketData,
    SearchAnalytics,
    DataWarehouse,
    AlternativeData,
    OpenBanking
};

inline QString category_str(Category c) {
    switch (c) {
        case Category::Database:
            return "database";
        case Category::Api:
            return "api";
        case Category::File:
            return "file";
        case Category::Streaming:
            return "streaming";
        case Category::Cloud:
            return "cloud";
        case Category::TimeSeries:
            return "timeseries";
        case Category::MarketData:
            return "market-data";
        case Category::SearchAnalytics:
            return "search";
        case Category::DataWarehouse:
            return "warehouse";
        case Category::AlternativeData:
            return "alt-data";
        case Category::OpenBanking:
            return "open-banking";
    }
    return "database";
}

inline QString category_label(Category c) {
    switch (c) {
        case Category::Database:
            return QCoreApplication::translate("DataSourceTypes", "Databases");
        case Category::Api:
            return QCoreApplication::translate("DataSourceTypes", "APIs");
        case Category::File:
            return QCoreApplication::translate("DataSourceTypes", "File Sources");
        case Category::Streaming:
            return QCoreApplication::translate("DataSourceTypes", "Streaming");
        case Category::Cloud:
            return QCoreApplication::translate("DataSourceTypes", "Cloud Storage");
        case Category::TimeSeries:
            return QCoreApplication::translate("DataSourceTypes", "Time Series");
        case Category::MarketData:
            return QCoreApplication::translate("DataSourceTypes", "Market Data");
        case Category::SearchAnalytics:
            return QCoreApplication::translate("DataSourceTypes", "Search & Analytics");
        case Category::DataWarehouse:
            return QCoreApplication::translate("DataSourceTypes", "Data Warehouses");
        case Category::AlternativeData:
            return QCoreApplication::translate("DataSourceTypes", "Alternative Data");
        case Category::OpenBanking:
            return QCoreApplication::translate("DataSourceTypes", "Open Banking");
    }
    return QCoreApplication::translate("DataSourceTypes", "Other");
}

struct ConnectorConfig {
    QString id;
    QString name;
    QString type;
    Category category;
    QString icon;  // emoji
    QString color; // vendor brand colour (hex, as it reads on the dark theme) — always drawn through ui::colors::legible()
    QString description;
    bool testable = true;
    bool requires_auth = false;
    QVector<FieldDef> fields;
};

// ── Connection status ──────────────────────────────────────────────────────

enum class ConnStatus { Connected, Disconnected, Error, Testing };

} // namespace fincept::screens::datasources
