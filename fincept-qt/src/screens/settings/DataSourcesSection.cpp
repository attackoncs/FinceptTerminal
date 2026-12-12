// DataSourcesSection.cpp — connection list, stats, and bulk actions panel.

#include "screens/settings/DataSourcesSection.h"

#include "core/events/EventBus.h"
#include "core/logging/Logger.h"
#include "python/PythonRunner.h"
#include "screens/crypto_trading/CryptoChartSource.h"
#include "screens/settings/SettingsRowHelpers.h"
#include "screens/settings/SettingsStyles.h"
#include "services/equity/EquityResearchService.h"
#include "services/markets/MarketDataService.h"
#include "services/markets/SharedMarketCoverage.h"
#include "datahub/DataHub.h"
#include "storage/repositories/DataSourceRepository.h"
#include "storage/repositories/SettingsRepository.h"
#include "trading/ExchangeDaemonPool.h"
#include "ui/theme/Theme.h"
#include "ui/widgets/EmptyState.h"
#include "ui/widgets/Requirements.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QJsonDocument>
#include <QLineEdit>
#include <QLabel>
#include <QMap>
#include <QMessageBox>
#include <QPushButton>
#include <QPointer>
#include <QRegularExpression>
#include <QScrollArea>
#include <QSet>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QString>
#include <QUrl>
#include <QVBoxLayout>
#include <QVector>

#include <algorithm>

namespace fincept::screens {

namespace {

void test_quote_source(QWidget* panel, QPushButton* button, services::equity::MarketDataProvider provider, bool shared,
                       const QString& example = QStringLiteral("AAPL")) {
    using services::equity::MarketDataProvider;
    bool accepted = false;
    const auto symbol = QInputDialog::getText(panel, DataSourcesSection::tr("Test quote source"), DataSourcesSection::tr("Symbol"),
                                              QLineEdit::Normal, example, &accepted).trimmed().toUpper();
    if (!accepted)
        return;
    static const QRegularExpression valid_symbol(QStringLiteral("^[A-Z0-9.^=/-]{1,32}$"));
    if (!valid_symbol.match(symbol).hasMatch()) {
        QMessageBox::warning(panel, DataSourcesSection::tr("Test quote source"), DataSourcesSection::tr("Enter a valid symbol."));
        return;
    }
    const auto* source = services::equity::equity_market_data_source(provider);
    if (services::equity::is_crypto_spot_source(provider)) {
        button->setEnabled(false);
        const auto name = QString::fromLatin1(source->name);
        services::MarketDataService::instance().probe_crypto_quote(provider, symbol,
            [owner = QPointer<QWidget>(panel), control = QPointer<QPushButton>(button), name, symbol](
                const QJsonObject& row, const QString& error) {
                if (!owner || !control)
                    return;
                control->setEnabled(true);
                const double price = row.value("price").toDouble();
                if (price > 0)
                    QMessageBox::information(owner, DataSourcesSection::tr("Test quote source"),
                        DataSourcesSection::tr("%1 returned %2 at %3.")
                            .arg(name, symbol, QString::number(price, 'g', 10)));
                else
                    QMessageBox::warning(owner, DataSourcesSection::tr("Test quote source"),
                        error.isEmpty() ? DataSourcesSection::tr("%1 could not return a quote for %2.").arg(name, symbol)
                                        : error);
            });
        return;
    }
    QString script = QStringLiteral("equity_market_data.py");
    QStringList args{"quote", symbol};
    if (provider == MarketDataProvider::Yahoo) {
        script = QStringLiteral("yfinance_data.py");
    } else if (provider == MarketDataProvider::Frankfurter) {
        script = QStringLiteral("frankfurter_market_data.py");
    } else if (provider == MarketDataProvider::FredDaily) {
        script = QStringLiteral("fred_market_data.py");
    } else if (provider == MarketDataProvider::Massive) {
        script = QStringLiteral("polygon_io_data.py");
        args[0].prepend(shared ? QStringLiteral("shared_") : QStringLiteral("research_"));
    } else {
        args.prepend(QString::fromLatin1(source->id));
        if (shared)
            args.prepend(QStringLiteral("--shared"));
    }
    button->setEnabled(false);
    const QString name = QString::fromLatin1(source->name);
    python::PythonRunner::instance().run(script, args,
        [owner = QPointer<QWidget>(panel), control = QPointer<QPushButton>(button), name, symbol](python::PythonResult result) {
            if (!owner || !control)
                return;
            control->setEnabled(true);
            const auto row = QJsonDocument::fromJson(python::extract_json(result.output).toUtf8()).object();
            const auto price = row.value("price");
            if (result.success && price.isDouble() && price.toDouble() > 0) {
                QMessageBox::information(owner, DataSourcesSection::tr("Test quote source"),
                    DataSourcesSection::tr("%1 returned %2 at %3.").arg(name, symbol, QString::number(price.toDouble(), 'g', 10)));
                return;
            }
            const auto reason = row.value("error").toString().trimmed();
            QMessageBox::warning(owner, DataSourcesSection::tr("Test quote source"),
                reason.isEmpty() ? DataSourcesSection::tr("%1 could not return a quote for %2.").arg(name, symbol)
                                 : DataSourcesSection::tr("%1: %2").arg(name, reason.left(280)));
        });
}

QString ds_transport_badge(const QString& type) {
    if (type == "websocket")
        return "WS";
    if (type == "rest_api")
        return "REST";
    if (type == "sql")
        return "SQL";
    return type.left(4).toUpper();
}

// Bulk actions used to ignore every per-row failure and report success in the log.
void ds_warn_failures(QWidget* parent, int failed) {
    if (failed > 0)
        QMessageBox::warning(parent, DataSourcesSection::tr("Data Sources"),
                             DataSourcesSection::tr("%1 connection(s) could not be updated — see the log.")
                                 .arg(failed));
}

// Local copy — keeps StorageSection's helper private to that translation unit.
QFrame* make_panel(const QString& title) {
    auto* panel = new QFrame;
    panel->setStyleSheet(
        QString("QFrame{background:%1;border:1px solid %2;}").arg(ui::colors::BG_SURFACE(), ui::colors::BORDER_DIM()));

    auto* pvl = new QVBoxLayout(panel);
    pvl->setContentsMargins(0, 0, 0, 0);
    pvl->setSpacing(0);

    auto* hdr = new QWidget(nullptr);
    hdr->setMinimumHeight(34);
    hdr->setStyleSheet(
        QString("background:%1;border-bottom:1px solid %2;").arg(ui::colors::BG_RAISED(), ui::colors::BORDER_DIM()));
    auto* hhl = new QHBoxLayout(hdr);
    hhl->setContentsMargins(12, 0, 12, 0);
    auto* lbl = new QLabel(title);
    lbl->setStyleSheet(
        QString("color:%1;font-weight:700;letter-spacing:0.5px;background:transparent;").arg(ui::colors::AMBER()));
    hhl->addWidget(lbl);
    hhl->addStretch();
    pvl->addWidget(hdr);

    return panel;
}

} // namespace

DataSourcesSection::DataSourcesSection(QWidget* parent) : QWidget(parent) {
    host_layout_ = new QVBoxLayout(this);
    host_layout_->setContentsMargins(0, 0, 0, 0);
    host_layout_->setSpacing(0);
    // Content is built on first show (showEvent), not here: SettingsScreen
    // constructs every section up front, and this one reads the data-source table.
}

void DataSourcesSection::showEvent(QShowEvent* e) {
    QWidget::showEvent(e);
    rebuild();
}

void DataSourcesSection::rebuild() {
    if (content_) {
        host_layout_->removeWidget(content_);
        content_->deleteLater();
    }
    content_ = build_content();
    host_layout_->addWidget(content_);
}

void DataSourcesSection::changeEvent(QEvent* event) {
    if (event->type() == QEvent::LanguageChange && content_)
        rebuild(); // re-runs every tr() lookup in build_content()
    QWidget::changeEvent(event);
}

QWidget* DataSourcesSection::build_content() {
    using namespace settings_styles;

    auto* scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setStyleSheet(QString("QScrollArea{border:none;background:transparent;}"
                                  "QScrollBar:vertical{width:6px;background:transparent;}"
                                  "QScrollBar::handle:vertical{background:%1;border-radius:3px;}"
                                  "QScrollBar::add-line:vertical,QScrollBar::sub-line:vertical{height:0;}")
                              .arg(ui::colors::BORDER_MED()));

    auto* page = new QWidget(this);
    auto* vl = new QVBoxLayout(page);
    vl->setContentsMargins(14, 14, 14, 14);
    vl->setSpacing(10);

    // Title + Open Full Screen button
    auto* title_row = new QWidget(this);
    title_row->setStyleSheet("background:transparent;");
    auto* trl = new QHBoxLayout(title_row);
    trl->setContentsMargins(0, 0, 0, 0);
    auto* t = new QLabel(tr("DATA SOURCES"));
    t->setStyleSheet(section_title_ss());
    trl->addWidget(t);
    trl->addStretch();

    auto* open_full = new QPushButton(tr("OPEN FULL SCREEN"));
    open_full->setMinimumHeight(24);
    open_full->setCursor(Qt::PointingHandCursor);
    open_full->setStyleSheet(
        QString(
            "QPushButton{background:%4;color:%1;border:1px solid %2;font-weight:700;padding:0 10px;}"
            "QPushButton:hover{background:%1;color:%3;}")
            .arg(ui::colors::AMBER(), ui::colors::AMBER_DIM(), ui::colors::TEXT_ON_ACCENT(), ui::colors::ACCENT_BG()));
    connect(open_full, &QPushButton::clicked, this,
            []() { EventBus::instance().publish("nav.switch_screen", {{"screen_id", "data_sources"}}); });
    trl->addWidget(open_full);
    vl->addWidget(title_row);

    auto* info = new QLabel(tr("Quick management of configured connections. "
                               "For full browsing, adding, testing, and import/export use the full screen."));
    info->setWordWrap(true);
    info->setStyleSheet(QString("color:%1;background:transparent;").arg(ui::colors::TEXT_SECONDARY()));
    vl->addWidget(info);
    vl->addSpacing(4);

    for (const bool shared : {true, false}) {
        using EquityService = services::equity::EquityResearchService;
        using MarketService = services::MarketDataService;
        using services::equity::kEquityMarketDataSources;
        using services::equity::MarketDataKind;
        using services::equity::MarketDataProvider;
        auto& service = EquityService::instance();
        auto* panel = make_panel(shared ? tr("DASHBOARD AND MARKETS") : tr("EQUITY RESEARCH"));
        auto* layout = qobject_cast<QVBoxLayout*>(panel->layout());
        auto* rows = new QGridLayout;
        rows->setContentsMargins(12, 8, 12, 6);

        const auto add_provider_row = [&](int row, const QString& title, MarketDataKind kind) {
            constexpr int credential_role = Qt::UserRole + 1;
            auto* label = new QLabel(title, panel);
            auto* provider = new QComboBox(panel);
            auto* key_button = new QPushButton(tr("Configure API Key"), panel);
            label->setBuddy(provider);
            provider->setAccessibleName(title);
            key_button->setAccessibleName(tr("Configure API key for %1").arg(title));

            for (const auto& source : kEquityMarketDataSources) {
                if (!source.supports(kind))
                    continue;
                QString name = QString::fromLatin1(source.name);
                QString detail;
                if (kind == MarketDataKind::Quote) {
                    switch (source.provider) {
                    case MarketDataProvider::Massive:
                        name = tr("%1 (paid snapshot)").arg(name);
                        detail = tr("Quotes require a plan with stock snapshot access.");
                        if (shared)
                            detail += QLatin1Char(' ') + tr("Major US index snapshots require an Indices plan.");
                        break;
                    case MarketDataProvider::AlphaVantage:
                    case MarketDataProvider::Eodhd:
                    case MarketDataProvider::Marketstack:
                    case MarketDataProvider::Tiingo:
                        name = tr("%1 (end of day)").arg(name);
                        detail = tr("Shows the latest available daily close.");
                        break;
                    case MarketDataProvider::Intrinio:
                        name = tr("%1 (paid end of day)").arg(name);
                        detail = tr("Shows the latest daily close available with your Intrinio subscription.");
                        break;
                    case MarketDataProvider::Finage:
                        name = tr("%1 (trial or subscription)").arg(name);
                        detail = tr("Stock quotes depend on your Finage plan.");
                        break;
                    case MarketDataProvider::Longbridge:
                        detail = tr("Requires a Longbridge App Key, App Secret, Access Token and active quote permissions.");
                        break;
                    case MarketDataProvider::Futu:
                        detail = tr("Requires a running, signed-in Futu OpenD on this computer and active quote permissions.");
                        break;
                    default:
                        break;
                    }
                } else if (kind == MarketDataKind::History) {
                    detail = source.intraday ? tr("Daily and intraday bars depend on your plan.")
                                             : tr("Daily bars only.");
                    switch (source.provider) {
                    case MarketDataProvider::AlphaVantage:
                        detail += QLatin1Char(' ') + tr("Returns up to the latest 100 daily bars.");
                        break;
                    case MarketDataProvider::Eodhd:
                    case MarketDataProvider::Marketstack:
                        detail += QLatin1Char(' ') +
                                  tr("The Max chart loads the latest year. Longer CSV ranges require an eligible plan.");
                        break;
                    case MarketDataProvider::Tiingo:
                        detail += QLatin1Char(' ') + tr("CSV retention requires a plan that permits local storage.");
                        break;
                    case MarketDataProvider::Intrinio:
                    case MarketDataProvider::Finage:
                        detail += QLatin1Char(' ') + tr("A trial or subscription with historical access is required.");
                        break;
                    default:
                        break;
                    }
                } else if (source.provider == MarketDataProvider::Finnhub ||
                           source.provider == MarketDataProvider::Tiingo) {
                    detail = tr("Basic company information.");
                }
                const int index = provider->count();
                provider->addItem(name, static_cast<int>(source.provider));
                provider->setItemData(index, detail, Qt::ToolTipRole);
                if (source.credential)
                    provider->setItemData(index, QString::fromLatin1(source.credential), credential_role);
            }

            auto update_controls = [provider, key_button](int index) {
                const auto credential = provider->itemData(index, credential_role).toString();
                const auto detail = provider->itemData(index, Qt::ToolTipRole).toString();
                const auto selected = static_cast<MarketDataProvider>(provider->itemData(index).toInt());
                const bool futu = selected == MarketDataProvider::Futu;
                provider->setToolTip(detail);
                provider->setAccessibleDescription(detail);
                key_button->setText(futu ? tr("OpenD setup") : tr("Configure API Key"));
                key_button->setEnabled(futu || !credential.isEmpty());
            };
            auto sync_provider = [provider, kind, shared, update_controls]() {
                const auto selected = shared ? MarketService::configured_source(kind)
                                             : EquityService::instance().market_data_provider(kind);
                const QSignalBlocker blocker(provider);
                provider->setCurrentIndex(provider->findData(static_cast<int>(selected)));
                update_controls(provider->currentIndex());
            };
            sync_provider();
            if (!shared)
                connect(&service, &EquityService::market_data_provider_changed, panel, sync_provider);
            connect(provider, &QComboBox::currentIndexChanged, panel,
                    [panel, provider, kind, shared, sync_provider](int index) {
                        if (index < 0)
                            return;
                        const auto selected = static_cast<MarketDataProvider>(provider->itemData(index).toInt());
                        const auto saved = shared ? MarketService::instance().set_configured_source(kind, selected)
                                                  : EquityService::instance().set_market_data_provider(kind, selected);
                        if (saved.is_err()) {
                            sync_provider();
                            QMessageBox::warning(panel, tr("Data Sources"), tr("Could not save the data provider."));
                        }
                    });
            connect(key_button, &QPushButton::clicked, panel, [panel, provider]() {
                const auto selected = static_cast<MarketDataProvider>(provider->currentData().toInt());
                if (selected == MarketDataProvider::Futu) {
                    QMessageBox::information(panel, tr("Futu OpenD"),
                        tr("Start the official Futu OpenD and sign in. Set its local port in the Futu OpenD section below."));
                    return;
                }
                ui::open_setup_link(
                    {QStringLiteral("settings"), QStringLiteral("credentials"),
                     selected == MarketDataProvider::Longbridge ? QStringLiteral("Longbridge")
                                                                : provider->currentData(credential_role).toString()},
                    panel);
            });
            rows->addWidget(label, row, 0);
            rows->addWidget(provider, row, 1);
            rows->addWidget(key_button, row, 2);
            if (kind == MarketDataKind::Quote) {
                auto* test = new QPushButton(tr("Test quote"), panel);
                connect(test, &QPushButton::clicked, panel, [panel, provider, test, shared] {
                    test_quote_source(panel, test, static_cast<MarketDataProvider>(provider->currentData().toInt()), shared);
                });
                rows->addWidget(test, row, 3);
            }
        };

        add_provider_row(0, tr("Quotes"), MarketDataKind::Quote);
        if (shared) {
            using services::SharedMarketAsset;
            add_provider_row(1, tr("Company profiles"), MarketDataKind::Profile);
            add_provider_row(2, tr("Charts and historical prices"), MarketDataKind::History);
            const auto add_asset_row = [&](int row, const QString& title, SharedMarketAsset asset, const QString& example) {
                auto* label = new QLabel(title, panel);
                auto* combo = new QComboBox(panel);
                auto* key = new QPushButton(tr("Configure API Key"), panel);
                auto* test = new QPushButton(tr("Test quote"), panel);
                label->setBuddy(combo);
                combo->addItem(tr("Follow shared sources"), -1);
                combo->addItem(QStringLiteral("Yahoo Finance"), static_cast<int>(MarketDataProvider::Yahoo));
                if (asset == SharedMarketAsset::Crypto) {
                    combo->addItem(QStringLiteral("Kraken"), static_cast<int>(MarketDataProvider::Kraken));
                    combo->addItem(QStringLiteral("Coinbase"), static_cast<int>(MarketDataProvider::Coinbase));
                } else {
                    combo->addItem(tr("EOD Historical Data (daily close)"), static_cast<int>(MarketDataProvider::Eodhd));
                }
                if (asset == SharedMarketAsset::Forex) {
                    combo->addItem(QStringLiteral("Twelve Data"), static_cast<int>(MarketDataProvider::TwelveData));
                    combo->addItem(tr("Frankfurter (daily reference rates, no key)"), static_cast<int>(MarketDataProvider::Frankfurter));
                }
                if (asset == SharedMarketAsset::Index) {
                    combo->addItem(QStringLiteral("Massive (Polygon.io)"), static_cast<int>(MarketDataProvider::Massive));
                    combo->addItem(tr("FRED (daily indices and 10-year yield, no key)"),
                                   static_cast<int>(MarketDataProvider::FredDaily));
                }
                const auto sync = [combo, key, test, asset] {
                    const auto value = MarketService::configured_asset_source(asset);
                    const QSignalBlocker blocker(combo);
                    combo->setCurrentIndex(value ? combo->findData(static_cast<int>(*value)) : 0);
                    key->setEnabled(value && services::equity::equity_market_data_source(*value)->credential);
                    test->setEnabled(value.has_value());
                };
                sync();
                connect(combo, &QComboBox::currentIndexChanged, panel, [panel, combo, sync, asset](int index) {
                    if (index < 0)
                        return;
                    const auto value = combo->itemData(index).toInt();
                    const auto choice = value < 0 ? std::optional<MarketDataProvider>{}
                                                  : std::optional{static_cast<MarketDataProvider>(value)};
                    if (MarketService::instance().set_configured_asset_source(asset, choice).is_err())
                        QMessageBox::warning(panel, tr("Data Sources"), tr("Could not save the data provider."));
                    sync();
                });
                connect(key, &QPushButton::clicked, panel, [panel, asset] {
                    const auto selected = MarketService::configured_asset_source(asset);
                    if (selected) {
                        const auto* feed = services::equity::equity_market_data_source(*selected);
                        if (feed && feed->credential)
                            ui::open_setup_link({"settings", "credentials", QString::fromLatin1(feed->credential)}, panel);
                    }
                });
                connect(test, &QPushButton::clicked, panel, [panel, test, asset, example] {
                    const auto selected = MarketService::configured_asset_source(asset);
                    if (selected)
                        test_quote_source(panel, test, *selected, true, example);
                });
                rows->addWidget(label, row, 0);
                rows->addWidget(combo, row, 1);
                rows->addWidget(key, row, 2);
                rows->addWidget(test, row, 3);
            };
            add_asset_row(3, tr("Forex quotes and history"), SharedMarketAsset::Forex, QStringLiteral("EURUSD=X"));
            add_asset_row(4, tr("Commodity futures quotes and history"), SharedMarketAsset::Commodity, QStringLiteral("GC=F"));
            add_asset_row(5, tr("Index quotes and history"), SharedMarketAsset::Index, QStringLiteral("^GSPC"));
            add_asset_row(6, tr("Crypto spot quotes and history"), SharedMarketAsset::Crypto, QStringLiteral("BTC-USD"));
            auto* fallback = new QCheckBox(tr("Use Yahoo Finance for symbols or intervals outside the selected feed's coverage"), panel);
            fallback->setChecked(MarketService::yahoo_for_uncovered_markets());
            rows->addWidget(fallback, 7, 0, 1, 4);
            connect(fallback, &QCheckBox::toggled, panel, [panel, fallback](bool enabled) {
                if (MarketService::instance().set_yahoo_for_uncovered_markets(enabled).is_err()) {
                    const QSignalBlocker blocker(fallback);
                    fallback->setChecked(!enabled);
                    QMessageBox::warning(panel, tr("Data Sources"), tr("Could not save the fallback setting."));
                }
            });
        } else {
            add_provider_row(1, tr("Company profiles"), MarketDataKind::Profile);
            add_provider_row(2, tr("Charts and CSV history"), MarketDataKind::History);
        }
        rows->setColumnStretch(4, 1);
        layout->addLayout(rows);

        auto* note = new QLabel(shared
            ? tr("Also used by the shared feed in Equity Trading. Backtests use the selected historical data source. "
                 "Alternative feeds mainly cover US stocks and ETFs. "
                 "Twelve Data supports currency pairs, and Massive supports selected US indices. "
                 "Longbridge and Futu also support eligible Hong Kong and mainland China listings. "
                 "Other indices, futures and foreign listings may require Yahoo Finance. "
                 "For market indices, FX and commodity futures, the selected history feed can supply missing quotes. "
                 "A compatible quote feed can also supply chart intervals unavailable from the selected history feed.")
            : tr("Available markets, history and request limits depend on the provider and plan. "
                 "Yahoo Finance works without an API key."), panel);
        note->setWordWrap(true);
        note->setContentsMargins(12, 0, 12, 8);
        layout->addWidget(note);
        if (shared) {
            auto* equity_trading = new QPushButton(tr("Stock Trading Data Source"), panel);
            connect(equity_trading, &QPushButton::clicked, panel, [panel] {
                ui::open_setup_link({QStringLiteral("equity_trading"), QStringLiteral("market_data"), {}}, panel);
            });
            layout->addWidget(equity_trading, 0, Qt::AlignLeft);
        }
        vl->addWidget(panel);
    }

    {
        auto* panel = make_panel(tr("Futu OpenD"));
        auto* layout = qobject_cast<QVBoxLayout*>(panel->layout());
        auto* row = new QHBoxLayout;
        row->setContentsMargins(12, 6, 12, 6);
        auto* label = new QLabel(tr("Local OpenD port (127.0.0.1)"), panel);
        auto* port = new QSpinBox(panel);
        port->setRange(1, 65535);
        const auto configured = SettingsRepository::instance().get("futu_opend_port", "11111");
        bool valid = false;
        const int value = configured.is_ok() ? configured.value().toInt(&valid) : 11111;
        port->setValue(valid && value >= 1 && value <= 65535 ? value : 11111);
        label->setBuddy(port);
        auto* save = new QPushButton(tr("Save"), panel);
        row->addWidget(label);
        row->addWidget(port);
        row->addWidget(save);
        row->addStretch();
        layout->addLayout(row);
        connect(save, &QPushButton::clicked, panel, [panel, port] {
            if (SettingsRepository::instance().set("futu_opend_port", QString::number(port->value()), "data_sources").is_err())
                QMessageBox::warning(panel, tr("Futu OpenD"), tr("Could not save the OpenD port."));
            else
                datahub::DataHub::instance().clear_backoff(QStringLiteral("market:*"));
        });
        vl->addWidget(panel);
    }

    {
        auto* panel = make_panel(tr("CRYPTO TRADING"));
        auto* layout = qobject_cast<QVBoxLayout*>(panel->layout());
        const auto add_exchange_row = [panel, layout](const QString& title, const QString& follow_label,
                                                           const QString& default_exchange, const QString& error,
                                                           auto read_exchange, auto save_exchange) {
            auto* row = new QHBoxLayout;
            row->setContentsMargins(12, 6, 12, 6);
            auto* label = new QLabel(title, panel);
            auto* source = new QComboBox(panel);
            label->setBuddy(source);
            if (!follow_label.isEmpty())
                source->addItem(follow_label, QString{});
            for (const auto& exchange : CryptoChartSource::sources())
                source->addItem(exchange.toUpper(), exchange);
            const auto selection_index = [source, read_exchange, default_exchange]() {
                const auto selected = read_exchange();
                const int index = selected.is_ok() ? source->findData(selected.value()) : -1;
                return index >= 0 ? index : source->findData(default_exchange);
            };
            source->setCurrentIndex(selection_index());
            row->addWidget(label);
            row->addWidget(source, 1);
            layout->addLayout(row);
            connect(source, &QComboBox::currentIndexChanged, panel,
                    [panel, source, selection_index, save_exchange, error](int index) {
                        if (index < 0 || save_exchange(source->itemData(index).toString()).is_ok())
                            return;
                        const QSignalBlocker blocker(source);
                        source->setCurrentIndex(selection_index());
                        QMessageBox::warning(panel, tr("Data Sources"), error);
                    });
        };
        add_exchange_row(tr("Trading exchange (quotes and order book)"), {}, CryptoChartSource::kDefaultTradingExchange,
                         tr("Could not save the trading exchange."), CryptoChartSource::configured_trading_exchange,
                         CryptoChartSource::set_trading_exchange);
        add_exchange_row(tr("Chart data exchange"), tr("Follow trading exchange"), {},
                         tr("Could not save the chart data exchange."), CryptoChartSource::configured,
                         CryptoChartSource::set_source);

        auto* proxy_row = new QHBoxLayout;
        proxy_row->setContentsMargins(12, 6, 12, 6);
        auto* proxy_label = new QLabel(tr("Public market data proxy"), panel);
        auto* proxy = new QLineEdit(panel);
        auto* save_proxy = new QPushButton(tr("Save"), panel);
        const auto saved_proxy = SettingsRepository::instance().get(trading::ExchangeDaemonPool::kPublicProxySetting);
        if (saved_proxy.is_ok())
            proxy->setText(saved_proxy.value());
        proxy->setPlaceholderText(tr("HTTP proxy URL (optional)"));
        proxy_label->setBuddy(proxy);
        proxy_row->addWidget(proxy_label);
        proxy_row->addWidget(proxy, 1);
        proxy_row->addWidget(save_proxy);
        layout->addLayout(proxy_row);
        connect(save_proxy, &QPushButton::clicked, panel, [panel, proxy]() {
            const QString value = proxy->text().trimmed();
            const QUrl url(value, QUrl::StrictMode);
            if (!value.isEmpty() && (!url.isValid() || url.scheme() != QStringLiteral("http") ||
                                     url.host().isEmpty() || !url.userInfo().isEmpty() ||
                                     (!url.path().isEmpty() && url.path() != QStringLiteral("/")) ||
                                     url.hasQuery() || url.hasFragment())) {
                QMessageBox::warning(panel, tr("Data Sources"), tr("Enter an HTTP proxy URL without credentials."));
                return;
            }
            const auto saved = SettingsRepository::instance().set(
                trading::ExchangeDaemonPool::kPublicProxySetting, value, QStringLiteral("data_sources"));
            if (saved.is_ok())
                QMessageBox::information(panel, tr("Data Sources"), tr("Restart Fincept to apply the crypto proxy."));
            else
                QMessageBox::warning(panel, tr("Data Sources"), tr("Could not save the crypto proxy."));
        });
        vl->addWidget(panel);
    }

    // Stats strip
    auto result = DataSourceRepository::instance().list_all();
    auto connections = result.is_ok() ? result.value() : QVector<DataSource>{};

    int total = connections.size();
    int active = 0;
    QSet<QString> providers;
    QMap<QString, int> cat_counts;
    for (const auto& ds : connections) {
        if (ds.enabled)
            ++active;
        providers.insert(ds.provider);
        QString cat = ds.category.isEmpty() ? "other" : ds.category;
        cat_counts[cat]++;
    }

    {
        auto* stat_row = new QWidget(this);
        stat_row->setStyleSheet("background:transparent;");
        auto* shl = new QHBoxLayout(stat_row);
        shl->setContentsMargins(0, 0, 0, 0);
        shl->setSpacing(8);

        auto make_stat = [&](const QString& label, int value, const QString& color) {
            auto* box = new QFrame;
            box->setStyleSheet(QString("QFrame{background:%1;border:1px solid %2;}")
                                   .arg(ui::colors::BG_RAISED(), ui::colors::BORDER_DIM()));
            auto* bx = new QVBoxLayout(box);
            bx->setContentsMargins(10, 8, 10, 10);
            bx->setSpacing(2);
            bx->setAlignment(Qt::AlignCenter);

            auto* val = new QLabel(QString::number(value));
            val->setAlignment(Qt::AlignCenter);
            val->setStyleSheet(QString("color:%1;font-size:" + fincept::ui::fonts::px(4) + "px;font-weight:700;background:transparent;").arg(color));
            bx->addWidget(val);

            auto* ll = new QLabel(label);
            ll->setAlignment(Qt::AlignCenter);
            ll->setStyleSheet(
                QString("color:%1;font-weight:700;background:transparent;").arg(ui::colors::TEXT_SECONDARY()));
            bx->addWidget(ll);

            shl->addWidget(box, 1);
        };

        make_stat(tr("TOTAL"), total, ui::colors::CYAN());
        make_stat(tr("ACTIVE"), active, ui::colors::POSITIVE());
        make_stat(tr("INACTIVE"), total - active, ui::colors::TEXT_SECONDARY());
        make_stat(tr("PROVIDERS"), providers.size(), ui::colors::AMBER());
        vl->addWidget(stat_row);
    }

    vl->addSpacing(6);

    // Connections table
    if (connections.isEmpty()) {
        // Genuinely nothing here: the shared designed state, with the action that fills it.
        auto* empty_panel = make_panel(tr("CONNECTIONS"));
        auto* es = new ui::EmptyState(empty_panel);
        es->set_compact(true);
        es->set_content(QStringLiteral("⇄"), tr("No data sources connected yet"),
                        tr("Connect databases, brokers, market-data APIs and files; they are listed here with their "
                           "status and can be switched on and off in bulk."),
                        tr("BROWSE CONNECTORS"));
        connect(es, &ui::EmptyState::primary_clicked, this,
                []() { EventBus::instance().publish("nav.switch_screen", {{"screen_id", "data_sources"}}); });
        static_cast<QVBoxLayout*>(empty_panel->layout())->addWidget(es);
        vl->addWidget(empty_panel);
    } else {
        QMap<QString, QVector<DataSource>> grouped;
        for (const auto& ds : connections) {
            QString cat = ds.category.isEmpty() ? "other" : ds.category;
            grouped[cat].append(ds);
        }

        auto* panel = make_panel(tr("CONNECTIONS"));
        auto* body = new QWidget(this);
        body->setStyleSheet("background:transparent;");
        auto* bvl = new QVBoxLayout(body);
        bvl->setContentsMargins(0, 0, 0, 0);
        bvl->setSpacing(0);

        // Table header
        // Column widths are for the default font size and grow with the user's.
        const auto col_w = [](int w) {
            return qMax(w, w * ui::fonts::font_px(0) / ui::ThemeManager::kDefaultFontPx);
        };

        auto* th = new QWidget(this);
        th->setMinimumHeight(26);
        th->setStyleSheet(QString("background:%1;border-bottom:1px solid %2;")
                              .arg(ui::colors::BG_RAISED(), ui::colors::BORDER_DIM()));
        auto* thl = new QHBoxLayout(th);
        thl->setContentsMargins(12, 0, 12, 0);
        thl->setSpacing(6);

        auto add_th = [&](const QString& text, int width = 0) {
            auto* lbl = new QLabel(text);
            lbl->setStyleSheet(
                QString("color:%1;font-weight:700;background:transparent;").arg(ui::colors::TEXT_SECONDARY()));
            if (width > 0) {
                lbl->setFixedWidth(col_w(width));
                lbl->setAlignment(Qt::AlignCenter);
            }
            thl->addWidget(lbl, width > 0 ? 0 : 1);
        };
        add_th(tr("SOURCE"));
        add_th(tr("TYPE"), 44);
        add_th(tr("CATEGORY"), 80);
        add_th(tr("ON"), 30);
        add_th(tr("DEL"), 30);
        bvl->addWidget(th);

        int row_idx = 0;
        for (auto it = grouped.constBegin(); it != grouped.constEnd(); ++it) {
            auto* grp = new QWidget(this);
            grp->setMinimumHeight(24);
            grp->setStyleSheet(QString("background:%1;border-bottom:1px solid %2;")
                                   .arg(ui::colors::BG_RAISED(), ui::colors::BORDER_DIM()));
            auto* ghl = new QHBoxLayout(grp);
            ghl->setContentsMargins(12, 0, 12, 0);
            auto* glbl = new QLabel(it.key().toUpper() + QString("  (%1)").arg(it.value().size()));
            glbl->setStyleSheet(QString("color:%1;font-weight:700;letter-spacing:0.5px;background:transparent;")
                                    .arg(ui::colors::AMBER_DIM()));
            ghl->addWidget(glbl);
            bvl->addWidget(grp);

            for (const auto& ds : it.value()) {
                auto* row = new QWidget(this);
                row->setMinimumHeight(26);
                row->setStyleSheet(
                    QString("background:%1;border-bottom:1px solid %2;")
                        .arg((row_idx % 2) ? ui::colors::ROW_ALT() : ui::colors::BG_BASE(), ui::colors::BORDER_DIM()));

                auto* rhl = new QHBoxLayout(row);
                rhl->setContentsMargins(12, 0, 12, 0);
                rhl->setSpacing(6);

                QString name = ds.display_name.isEmpty() ? ds.alias : ds.display_name;
                auto* name_lbl = new QLabel(name);
                name_lbl->setStyleSheet(
                    QString("color:%1;background:transparent;")
                        .arg(ds.enabled ? ui::colors::TEXT_PRIMARY() : ui::colors::TEXT_TERTIARY()));
                rhl->addWidget(name_lbl, 1);

                auto* badge = new QLabel(ds_transport_badge(ds.type));
                badge->setFixedWidth(col_w(44));
                badge->setAlignment(Qt::AlignCenter);
                badge->setStyleSheet(
                    QString("color:%1;font-weight:700;background:%2;border:1px solid %3;")
                        .arg(ui::colors::TEXT_SECONDARY(), ui::colors::BG_RAISED(), ui::colors::BORDER_DIM()));
                rhl->addWidget(badge);

                auto* cat_lbl = new QLabel(ds.category.isEmpty() ? "—" : ds.category);
                cat_lbl->setFixedWidth(col_w(80));
                cat_lbl->setAlignment(Qt::AlignCenter);
                cat_lbl->setStyleSheet(QString("color:%1;background:transparent;").arg(ui::colors::TEXT_TERTIARY()));
                rhl->addWidget(cat_lbl);

                auto* toggle = new QCheckBox;
                toggle->setChecked(ds.enabled);
                toggle->setFixedWidth(col_w(30));
                toggle->setStyleSheet(check_ss());
                QString source_id = ds.id;
                connect(toggle, &QCheckBox::toggled, this, [source_id, name_lbl, toggle](bool checked) {
                    const auto saved = DataSourceRepository::instance().set_enabled(source_id, checked);
                    if (saved.is_err()) {
                        // Don't leave the checkbox claiming a state that was not stored.
                        LOG_ERROR("DataSources", "Could not update " + source_id + ": " +
                                                     QString::fromStdString(saved.error()));
                        const QSignalBlocker revert(toggle);
                        toggle->setChecked(!checked);
                        return;
                    }
                    name_lbl->setStyleSheet(
                        QString("color:%1;background:transparent;")
                            .arg(checked ? ui::colors::TEXT_PRIMARY() : ui::colors::TEXT_TERTIARY()));
                    LOG_INFO("DataSources", (checked ? "Enabled: " : "Disabled: ") + source_id);
                });
                rhl->addWidget(toggle);

                auto* del_btn = new QPushButton("X");
                del_btn->setFixedSize(col_w(30) - 8, qMax(18, ui::fonts::font_px(0) + 4));
                del_btn->setCursor(Qt::PointingHandCursor);
                del_btn->setStyleSheet(
                    QString("QPushButton{background:transparent;color:%1;border:none;font-weight:700;}"
                            "QPushButton:hover{color:%2;}")
                        .arg(ui::colors::ICON_DIM(), ui::colors::NEGATIVE()));
                connect(del_btn, &QPushButton::clicked, this, [this, source_id, name]() {
                    auto answer =
                        QMessageBox::warning(this, tr("Delete Connection"),
                                             tr("Delete connection \"%1\"?\n\nThis cannot be undone.").arg(name),
                                             QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel);
                    if (answer != QMessageBox::Yes)
                        return;

                    const auto removed = DataSourceRepository::instance().remove(source_id);
                    if (removed.is_err()) {
                        // The row used to be hidden whether or not the delete worked.
                        LOG_ERROR("DataSources", "Could not delete " + source_id + ": " +
                                                     QString::fromStdString(removed.error()));
                        QMessageBox::critical(this, tr("Delete Connection"),
                                              tr("Could not delete \"%1\":\n%2")
                                                  .arg(name, QString::fromStdString(removed.error())));
                        return;
                    }
                    LOG_INFO("DataSources", "Deleted: " + source_id);
                    // Rebuild instead of hiding the row so the stat strip and the
                    // per-category counts reflect the deletion too.
                    rebuild();
                });
                rhl->addWidget(del_btn);

                bvl->addWidget(row);
                ++row_idx;
            }
        }

        static_cast<QVBoxLayout*>(panel->layout())->addWidget(body);
        vl->addWidget(panel);
    }

    vl->addSpacing(10);

    // Bulk actions
    {
        auto* panel = make_panel(tr("BULK ACTIONS"));
        auto* body = new QWidget(this);
        body->setStyleSheet("background:transparent;");
        auto* bvl = new QVBoxLayout(body);
        bvl->setContentsMargins(10, 8, 10, 8);
        bvl->setSpacing(6);

        auto* btn_row = new QWidget(this);
        btn_row->setStyleSheet("background:transparent;");
        auto* brhl = new QHBoxLayout(btn_row);
        brhl->setContentsMargins(0, 0, 0, 0);
        brhl->setSpacing(8);

        auto* enable_all = new QPushButton(tr("ENABLE ALL"));
        enable_all->setMinimumHeight(24);
        enable_all->setStyleSheet(QString("QPushButton{background:%3;color:%1;border:1px solid "
                                          "%1;font-weight:700;padding:0 10px;}"
                                          "QPushButton:hover{background:%1;color:%2;}")
                                      .arg(ui::colors::POSITIVE(), ui::colors::TEXT_ON_ACCENT(), ui::colors::POSITIVE_BG()));
        connect(enable_all, &QPushButton::clicked, this, [this]() {
            auto r = DataSourceRepository::instance().list_all();
            if (!r.is_ok())
                return;
            int failed = 0;
            for (const auto& ds : r.value()) {
                if (DataSourceRepository::instance().set_enabled(ds.id, true).is_err())
                    ++failed;
            }
            LOG_INFO("DataSources", "All sources enabled");
            rebuild();
            ds_warn_failures(this, failed);
        });
        brhl->addWidget(enable_all);

        auto* disable_all = new QPushButton(tr("DISABLE ALL"));
        disable_all->setMinimumHeight(24);
        disable_all->setStyleSheet(
            QString("QPushButton{background:%4;color:%1;border:1px solid %3;font-weight:700;padding:0 "
                    "10px;}"
                    "QPushButton:hover{background:%1;color:%2;}")
                .arg(ui::colors::NEGATIVE(), ui::colors::TEXT_ON_ACCENT(), ui::colors::NEGATIVE_DIM(),
                     ui::colors::NEGATIVE_BG()));
        connect(disable_all, &QPushButton::clicked, this, [this]() {
            auto answer = QMessageBox::warning(this, tr("Disable All"), tr("Disable all data source connections?"),
                                               QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel);
            if (answer != QMessageBox::Yes)
                return;
            auto r = DataSourceRepository::instance().list_all();
            if (!r.is_ok())
                return;
            int failed = 0;
            for (const auto& ds : r.value()) {
                if (DataSourceRepository::instance().set_enabled(ds.id, false).is_err())
                    ++failed;
            }
            LOG_INFO("DataSources", "All sources disabled");
            rebuild();
            ds_warn_failures(this, failed);
        });
        brhl->addWidget(disable_all);

        auto* delete_all = new QPushButton(tr("DELETE ALL"));
        delete_all->setProperty("fincept_agent_risk", "delete"); // agents: deletes every data source
        delete_all->setMinimumHeight(24);
        delete_all->setStyleSheet(
            QString("QPushButton{background:%1;color:%2;border:2px solid %2;font-weight:700;padding:0 10px;}"
                    "QPushButton:hover{background:%2;color:%3;}")
                .arg(ui::colors::BG_RAISED(), ui::colors::NEGATIVE(), ui::colors::TEXT_ON_ACCENT()));
        connect(delete_all, &QPushButton::clicked, this, [this]() {
            auto answer = QMessageBox::critical(
                this, tr("Delete All Connections"),
                tr("Permanently delete ALL data source connections?\n\n"
                   "This cannot be undone. You can re-add them from the full Data Sources screen."),
                QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel);
            if (answer != QMessageBox::Yes)
                return;

            auto r = DataSourceRepository::instance().list_all();
            if (!r.is_ok())
                return;
            int failed = 0;
            for (const auto& ds : r.value()) {
                if (DataSourceRepository::instance().remove(ds.id).is_err())
                    ++failed;
            }
            LOG_INFO("DataSources", "All connections deleted");
            rebuild();
            ds_warn_failures(this, failed);
        });
        brhl->addWidget(delete_all);

        brhl->addStretch();
        bvl->addWidget(btn_row);

        auto* note = new QLabel(tr("For adding new connections, testing connectivity, and import/export, "
                                   "use the full Data Sources screen."));
        note->setWordWrap(true);
        note->setStyleSheet(QString("color:%1;background:transparent;").arg(ui::colors::TEXT_DIM()));
        bvl->addWidget(note);

        static_cast<QVBoxLayout*>(panel->layout())->addWidget(body);
        vl->addWidget(panel);
    }

    vl->addStretch();
    scroll->setWidget(page);
    return scroll;
}

} // namespace fincept::screens
