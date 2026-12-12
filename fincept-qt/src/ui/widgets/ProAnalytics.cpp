#include "ui/widgets/ProAnalytics.h"

#include "auth/AuthManager.h"
#include "core/agent/AgentRiskMarkers.h"
#include "core/logging/Logger.h"
#include "network/http/HttpClient.h"
#include "services/billing/PlanAccess.h"
#include "ui/theme/Theme.h"
#include "ui/theme/ThemeManager.h"
#include "ui/widgets/EnterprisePromo.h"
#include "ui/widgets/PlanHint.h"
#include "ui/widgets/ThemeHelpers.h"

#include <QCheckBox>
#include <QCoreApplication>
#include <QEvent>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QPointer>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QStackedWidget>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace fincept::ui {

namespace {

constexpr const char* kProAnalyticsTag = "ProAnalytics";
constexpr const char* kProAnalyticsCategory = "pro_analytics";
constexpr int kProAnalyticsMaxHoldings = 15;

bool pro_analytics_supports_local(pro::Kind kind) {
    return kind == pro::Kind::PortfolioRisk || kind == pro::Kind::TechnicalRating ||
           kind == pro::Kind::MarketPulse;
}

bool valid_history_symbol(const QString& symbol) {
    static const QRegularExpression pattern(QStringLiteral("^[A-Z0-9^][A-Z0-9.^=\\-]{0,31}$"));
    return pattern.match(symbol.trimmed().toUpper()).hasMatch();
}

QString local_report_title(pro::Kind kind) {
    if (kind == pro::Kind::MarketPulse)
        return QCoreApplication::translate("fincept::ui::pro", "Market pulse report");
    return kind == pro::Kind::TechnicalRating
        ? QCoreApplication::translate("fincept::ui::pro", "Technical indicators")
        : pro::title(kind);
}

QString pro_analytics_segment(const QString& symbol) {
    return QString::fromLatin1(QUrl::toPercentEncoding(symbol.trimmed().toUpper()));
}

/// One sheet for the panel, set before any child exists; the central re-style
/// pass keeps it on the active theme and font.
QString pro_analytics_sheet() {
    return QString("QWidget#proAnalytics{background:%1;}"
                   "QLabel#paIntroTitle{color:%2;font-size:" + fonts::px(3) + "px;font-weight:700;background:transparent;}"
                   "QLabel#paIntroText{color:%3;font-size:" + fonts::px(0) + "px;background:transparent;}"
                   "QLabel#paIntroCost{color:%4;font-size:" + fonts::px(-1) + "px;background:transparent;}"
                   "QLabel#paState{color:%3;font-size:" + fonts::px(0) + "px;background:transparent;}"
                   "QLabel#paState[tone=\"error\"]{color:%5;}"
                   "QLabel#paHeadline{color:%2;font-size:" + fonts::px(2) + "px;font-weight:600;background:transparent;}"
                   "QLabel#paHeadline[tone=\"positive\"]{color:%6;}"
                   "QLabel#paHeadline[tone=\"negative\"]{color:%5;}"
                   "QLabel#paMeta{color:%4;font-size:" + fonts::px(-3) + "px;background:transparent;}"
                   "QFrame#paTile{background:%7;border:1px solid %8;}"
                   "QLabel#paTileLabel{color:%4;font-size:" + fonts::px(-3) + "px;font-weight:700;background:transparent;}"
                   "QLabel#paTileValue{color:%2;font-size:" + fonts::px(3) + "px;font-weight:700;background:transparent;}"
                   "QLabel#paTileValue[tone=\"positive\"]{color:%6;}"
                   "QLabel#paTileValue[tone=\"negative\"]{color:%5;}"
                   "QLabel#paTileHint{color:%4;font-size:" + fonts::px(-3) + "px;background:transparent;}"
                   "QLabel#paSection{color:%9;font-size:" + fonts::px(-2) + "px;font-weight:700;background:transparent;}"
                   "QLabel#paNote{color:%4;font-size:" + fonts::px(-2) + "px;background:transparent;}"
                   "QTableWidget#paTable{background:%7;color:%2;border:1px solid %8;gridline-color:%8;font-size:" +
                   fonts::px(-1) + "px;}"
                   "QTableWidget#paTable QHeaderView::section{background:%1;color:%4;border:none;"
                   "border-bottom:1px solid %8;padding:3px 6px;font-size:" + fonts::px(-3) + "px;font-weight:700;}"
                   "QScrollArea#paScroll{background:transparent;border:none;}"
                   "QWidget#paResult{background:transparent;}")
        .arg(colors::BG_BASE(), colors::TEXT_PRIMARY(), colors::TEXT_SECONDARY(), colors::TEXT_TERTIARY(),
             colors::DANGER(), colors::SUCCESS(), colors::BG_SURFACE(), colors::BORDER_DIM(), colors::AMBER());
}

QString pro_analytics_button_sheet() {
    return QString("QPushButton#proAnalyticsBtn{color:%1;background:transparent;border:1px solid %2;padding:2px 8px;"
                   "font-size:" + fonts::px(-2) + "px;font-weight:700;}"
                   "QPushButton#proAnalyticsBtn:hover{background:%3;border-color:%1;}")
        .arg(colors::AMBER(), colors::AMBER_DIM(), colors::ACCENT_BG());
}

/// A control that starts a report run: billed while the plan does not include
/// Pro analytics, so outside agents must treat it as spending credits.
void pro_analytics_mark_spend(QPushButton* btn) {
    if (!btn)
        return;
    const bool billed = !fincept::billing::PlanAccess::instance().included(QLatin1String(kProAnalyticsCategory));
    btn->setProperty(fincept::core::agent::kAgentRiskProperty, billed ? QVariant(QStringLiteral("spend")) : QVariant());
}

/// One report window per kind, process-wide.
QHash<int, QPointer<ProAnalyticsDialog>>& pro_analytics_windows() {
    static QHash<int, QPointer<ProAnalyticsDialog>> windows;
    return windows;
}

} // namespace

// ── pro:: ────────────────────────────────────────────────────────────────────

namespace pro {

QString title(Kind kind) {
    switch (kind) {
        case Kind::OptionsPositioning:
            return QCoreApplication::translate("fincept::ui::pro", "Options positioning");
        case Kind::TechnicalRating:
            return QCoreApplication::translate("fincept::ui::pro", "Technical rating");
        case Kind::PortfolioRisk:
            return QCoreApplication::translate("fincept::ui::pro", "Portfolio risk");
        case Kind::MarketPulse:
            break;
    }
    return QCoreApplication::translate("fincept::ui::pro", "Market pulse");
}

QString description(Kind kind) {
    switch (kind) {
        case Kind::OptionsPositioning:
            return QCoreApplication::translate(
                "fincept::ui::pro",
                "How the options market is positioned in a symbol: put/call ratios, max pain, the "
                "call and put walls, the expected move, implied volatility and skew, dealer gamma "
                "by strike and unusual activity, for the nearest expirations.");
        case Kind::TechnicalRating:
            return QCoreApplication::translate(
                "fincept::ui::pro",
                "A buy / sell rating from 10 moving averages and 6 oscillators, with the trend "
                "state, performance, 52-week range, volatility, volume and relative strength "
                "against the S&P 500.");
        case Kind::PortfolioRisk:
            return QCoreApplication::translate(
                "fincept::ui::pro",
                "The risk of a set of holdings: volatility, drawdown, value at risk, beta and "
                "alpha against the S&P 500, the correlation matrix, how well the holdings "
                "diversify each other and which one carries the most risk.");
        case Kind::MarketPulse:
            break;
    }
    return QCoreApplication::translate(
        "fincept::ui::pro",
        "The market regime in one view: seven risk-appetite signals, sector breadth and "
        "leadership, and performance of equities, sectors, bonds, commodities, the dollar and "
        "bitcoin from one day to one year.");
}

bool available() {
    return fincept::billing::PlanAccess::instance().price(QLatin1String(kProAnalyticsCategory)) != nullptr;
}

void open(const Request& request, QWidget* origin) {
    auto& slot = pro_analytics_windows()[static_cast<int>(request.kind)];
    if (!slot) {
        slot = new ProAnalyticsDialog(request.kind, origin ? origin->window() : nullptr);
        slot->setAttribute(Qt::WA_DeleteOnClose);
    }
    slot->set_request(request);
    slot->show();
    slot->raise();
    slot->activateWindow();
}

QPushButton* make_button(Kind kind, std::function<Request()> provider, QWidget* parent) {
    auto* btn = new QPushButton(parent);
    btn->setObjectName(QStringLiteral("proAnalyticsBtn"));
    btn->setCursor(Qt::PointingHandCursor);
    btn->setFocusPolicy(Qt::TabFocus);
    btn->setStyleSheet(pro_analytics_button_sheet());
    const bool local_available = pro_analytics_supports_local(kind);
    btn->setText(local_available ? local_report_title(kind).toUpper()
        : QCoreApplication::translate("fincept::ui::pro", "PRO  ") + title(kind).toUpper());
    btn->setAccessibleName(local_available ? local_report_title(kind) :
        QCoreApplication::translate("fincept::ui::pro", "Open the Pro analytics report: %1").arg(title(kind)));
    auto sync = [btn, kind]() {
        const auto& access = fincept::billing::PlanAccess::instance();
        const bool cloud_available = available();
        const bool on = cloud_available || pro_analytics_supports_local(kind);
        if (btn->isHidden() == on) // only on a real change
            btn->setVisible(on);
        if (!on)
            return;
        if (pro_analytics_supports_local(kind)) {
            btn->setToolTip(QCoreApplication::translate("fincept::ui::pro", "Open local or cloud analytics for %1")
                                .arg(local_report_title(kind)));
            return;
        }
        btn->setToolTip(
            access.included(QLatin1String(kProAnalyticsCategory))
                ? QCoreApplication::translate("fincept::ui::pro", "%1 — included with your Pro plan.\n%2")
                      .arg(title(kind), description(kind))
                : QCoreApplication::translate("fincept::ui::pro",
                                              "%1 — a Pro analytics report: included with Pro, %2 on Free.\n%3")
                      .arg(title(kind), access.price(QLatin1String(kProAnalyticsCategory))->free_price,
                           description(kind)));
    };
    QObject::connect(&fincept::billing::PlanAccess::instance(), &fincept::billing::PlanAccess::changed, btn, sync);
    sync();
    QObject::connect(btn, &QPushButton::clicked, btn, [btn, kind, provider = std::move(provider)]() {
        Request request = provider ? provider() : Request{};
        request.kind = kind;
        open(request, btn);
    });
    return btn;
}

} // namespace pro

// ── ProAnalyticsPanel ────────────────────────────────────────────────────────

ProAnalyticsPanel::ProAnalyticsPanel(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("proAnalytics"));
    setAttribute(Qt::WA_StyledBackground, true);
    setStyleSheet(pro_analytics_sheet());

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);
    pages_ = new QStackedWidget(this);
    root->addWidget(pages_, 1);

    // Intro: what the report is, what it costs, RUN.
    auto* intro = new QWidget(pages_);
    auto* il = new QVBoxLayout(intro);
    il->setContentsMargins(24, 24, 24, 24);
    il->setSpacing(10);
    intro_title_ = new QLabel(intro);
    intro_title_->setObjectName(QStringLiteral("paIntroTitle"));
    il->addWidget(intro_title_);
    intro_text_ = new QLabel(intro);
    intro_text_->setObjectName(QStringLiteral("paIntroText"));
    intro_text_->setWordWrap(true);
    il->addWidget(intro_text_);
    intro_cost_ = new QLabel(intro);
    intro_cost_->setObjectName(QStringLiteral("paIntroCost"));
    intro_cost_->setWordWrap(true);
    il->addWidget(intro_cost_);
    plan_hint_ = new PlanHintLabel(QLatin1String(kProAnalyticsCategory), intro);
    il->addWidget(plan_hint_);
    auto* irow = new QHBoxLayout;
    irow->setContentsMargins(0, 6, 0, 0);
    run_btn_ = enterprise::make_cta_button(QString(), QString(), enterprise::CtaStyle::Primary, intro);
    run_btn_->setObjectName(QStringLiteral("proAnalyticsRun"));
    connect(run_btn_, &QPushButton::clicked, this, &ProAnalyticsPanel::run);
    irow->addWidget(run_btn_);
    irow->addStretch();
    il->addLayout(irow);
    il->addStretch();
    pages_->addWidget(intro);

    // Loading.
    auto* loading = new QWidget(pages_);
    auto* ll = new QVBoxLayout(loading);
    ll->setContentsMargins(24, 24, 24, 24);
    loading_label_ = new QLabel(loading);
    loading_label_->setObjectName(QStringLiteral("paState"));
    ll->addWidget(loading_label_);
    ll->addStretch();
    pages_->addWidget(loading);

    // Failed.
    auto* failed = new QWidget(pages_);
    auto* fl = new QVBoxLayout(failed);
    fl->setContentsMargins(24, 24, 24, 24);
    fl->setSpacing(10);
    error_label_ = new QLabel(failed);
    error_label_->setObjectName(QStringLiteral("paState"));
    error_label_->setProperty("tone", "error");
    error_label_->setWordWrap(true);
    error_label_->setTextFormat(Qt::PlainText);
    error_label_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    fl->addWidget(error_label_);
    auto* frow = new QHBoxLayout;
    retry_btn_ = enterprise::make_cta_button(QString(), QString(), enterprise::CtaStyle::Outline, failed);
    retry_btn_->setObjectName(QStringLiteral("proAnalyticsRetry"));
    connect(retry_btn_, &QPushButton::clicked, this, &ProAnalyticsPanel::run);
    frow->addWidget(retry_btn_);
    plans_btn_ = enterprise::make_cta_button(QString(), QString(), enterprise::CtaStyle::Primary, failed);
    plans_btn_->setObjectName(QStringLiteral("proAnalyticsPlans"));
    connect(plans_btn_, &QPushButton::clicked, this, [this]() { billing::open_plans(this); });
    frow->addWidget(plans_btn_);
    frow->addStretch();
    fl->addLayout(frow);
    fl->addStretch();
    pages_->addWidget(failed);

    // Result.
    result_scroll_ = new QScrollArea(pages_);
    result_scroll_->setObjectName(QStringLiteral("paScroll"));
    result_scroll_->setWidgetResizable(true);
    result_scroll_->setFrameShape(QFrame::NoFrame);
    pages_->addWidget(result_scroll_);

    // The price line and RUN text follow the plan (a purchase while the window is open).
    connect(&fincept::billing::PlanAccess::instance(), &fincept::billing::PlanAccess::changed, this, [this]() {
        sync_risk_markers();
        if (pages_->currentIndex() == Intro)
            show_intro();
    });
    sync_risk_markers();
    retranslate();
}

void ProAnalyticsPanel::sync_risk_markers() {
    if (local_calculation_) {
        run_btn_->setProperty(fincept::core::agent::kAgentRiskProperty, QVariant());
        retry_btn_->setProperty(fincept::core::agent::kAgentRiskProperty, QVariant());
        return;
    }
    pro_analytics_mark_spend(run_btn_);
    pro_analytics_mark_spend(retry_btn_);
}

void ProAnalyticsPanel::changeEvent(QEvent* event) {
    QWidget::changeEvent(event);
    if (event->type() == QEvent::LanguageChange)
        retranslate();
}

void ProAnalyticsPanel::retranslate() {
    loading_label_->setText(tr("Computing the report on the Fincept server…"));
    retry_btn_->setText(tr("RETRY"));
    retry_btn_->setAccessibleName(tr("Run the report again"));
    plans_btn_->setText(tr("VIEW PLANS"));
    plans_btn_->setAccessibleName(tr("Open Plans and Pricing"));
    run_btn_->setAccessibleName(tr("Run the report"));
    if (pages_->currentIndex() == Intro)
        show_intro();
}

bool ProAnalyticsPanel::request_ready(QString* why) const {
    switch (request_.kind) {
        case pro::Kind::OptionsPositioning:
        case pro::Kind::TechnicalRating:
            if (request_.symbol.trimmed().isEmpty()) {
                if (why)
                    *why = tr("Enter a symbol above, then run the report.");
                return false;
            }
            if (local_calculation_ && !valid_history_symbol(request_.symbol)) {
                if (why)
                    *why = tr("Enter a valid exchange ticker for daily history.");
                return false;
            }
            return true;
        case pro::Kind::PortfolioRisk:
            if (request_.symbols.isEmpty()) {
                if (why)
                    *why = tr("Enter the holdings above (comma-separated symbols), then run the report.");
                return false;
            }
            if (request_.symbols.size() > kProAnalyticsMaxHoldings) {
                if (why)
                    *why = tr("The report covers up to %1 holdings — remove some, then run it.")
                               .arg(kProAnalyticsMaxHoldings);
                return false;
            }
            if (local_calculation_) {
                for (const auto& symbol : request_.symbols) {
                    if (!valid_history_symbol(symbol)) {
                        if (why)
                            *why = tr("Check the holding symbols. Enter exchange tickers separated by commas.");
                        return false;
                    }
                }
                const auto& weights = request_.weights;
                if (!weights.isEmpty() && (weights.size() != request_.symbols.size() ||
                    std::any_of(weights.begin(), weights.end(), [](double w) { return !std::isfinite(w) || w < 0; }) ||
                    std::none_of(weights.begin(), weights.end(), [](double w) { return w > 0; }))) {
                    if (why)
                        *why = tr("Enter one nonnegative weight per holding. At least one weight must be positive.");
                    return false;
                }
            }
            return true;
        case pro::Kind::MarketPulse:
            break;
    }
    return true;
}

QString ProAnalyticsPanel::request_path() const {
    switch (request_.kind) {
        case pro::Kind::OptionsPositioning:
            return QStringLiteral("/data/pro/options/%1/analytics").arg(pro_analytics_segment(request_.symbol));
        case pro::Kind::TechnicalRating:
            return QStringLiteral("/data/pro/technicals/%1/rating").arg(pro_analytics_segment(request_.symbol));
        case pro::Kind::PortfolioRisk: {
            QStringList symbols;
            for (const QString& s : request_.symbols)
                symbols << s.trimmed().toUpper();
            QString path = QStringLiteral("/data/pro/portfolio/risk?symbols=%1")
                               .arg(QString::fromLatin1(QUrl::toPercentEncoding(symbols.join(QLatin1Char(',')))));
            if (request_.weights.size() == request_.symbols.size() && !request_.weights.isEmpty()) {
                QStringList weights;
                for (double w : request_.weights)
                    weights << QString::number(w, 'g', 8);
                path += QStringLiteral("&weights=%1")
                            .arg(QString::fromLatin1(QUrl::toPercentEncoding(weights.join(QLatin1Char(',')))));
            }
            return path;
        }
        case pro::Kind::MarketPulse:
            break;
    }
    return QStringLiteral("/data/pro/market/pulse");
}

void ProAnalyticsPanel::set_request(const pro::Request& request, bool autorun) {
    request_ = request;
    ++generation_; // an answer still on its way belongs to the previous subject
    stop_history_collection();
    // Included with the plan: nothing to pay, so the report runs as the window
    // opens. On Free it costs credits and waits for RUN.
    if (!local_calculation_ && autorun && request_ready(nullptr) &&
        fincept::billing::PlanAccess::instance().included(QLatin1String(kProAnalyticsCategory)))
        run();
    else
        show_intro();
}

void ProAnalyticsPanel::set_local_calculation(bool enabled) {
    if (local_calculation_ == enabled)
        return;
    local_calculation_ = enabled;
    ++generation_;
    stop_history_collection();
    sync_risk_markers();
    show_intro();
}

void ProAnalyticsPanel::show_intro() {
    const auto& access = fincept::billing::PlanAccess::instance();
    const fincept::billing::PlanPrice* price = access.price(QLatin1String(kProAnalyticsCategory));
    const bool included = access.included(QLatin1String(kProAnalyticsCategory));
    intro_title_->setText(local_calculation_ ? local_report_title(request_.kind) : pro::title(request_.kind));
    QString why;
    const bool ready = request_ready(&why);
    QString description = pro::description(request_.kind);
    const bool local_pulse = local_calculation_ && request_.kind == pro::Kind::MarketPulse;
    if (local_pulse)
        description = tr("Summarize daily breadth for regional large caps, sectors and global indices, "
                         "with a cross-asset quote snapshot.");
    else if (local_calculation_)
        description = request_.kind == pro::Kind::TechnicalRating
            ? tr("Calculate SMA 20, SMA 50, SMA 200 and Wilder RSI 14 from daily closing prices.")
            : tr("Measure portfolio volatility, drawdown and historical risk using daily closing prices and your weights.");
    intro_text_->setText(ready ? description : description + QLatin1Char('\n') + why);
    plan_hint_->setVisible(!local_calculation_);
    if (local_pulse)
        intro_cost_->setText(tr("Uses your shared quote sources. The local report uses no Fincept credits."));
    else if (local_calculation_)
        intro_cost_->setText(tr("Computed locally using the market history sources in Settings. No Fincept credits used."));
    else if (included)
        intro_cost_->setText(tr("Included with your Pro plan — no credits used."));
    else if (price)
        intro_cost_->setText(tr("A Pro analytics report: %1 on Free, included with Pro. Computed on the Fincept "
                                "server; a failed run is not charged.")
                                 .arg(price->free_price));
    else
        intro_cost_->setText(tr("Computed on the Fincept server."));
    run_btn_->setText(local_calculation_ ? tr("CALCULATE") : tr("RUN REPORT"));
    run_btn_->setEnabled(ready);
    pages_->setCurrentIndex(Intro);
}

void ProAnalyticsPanel::show_error(const QString& message, bool out_of_credits) {
    error_label_->setText(message);
    plans_btn_->setVisible(out_of_credits);
    retry_btn_->setVisible(!out_of_credits);
    pages_->setCurrentIndex(Failed);
}

void ProAnalyticsPanel::run() {
    emit input_sync_requested();
    QString why;
    if (!request_ready(&why)) {
        show_intro();
        return;
    }
    if (local_calculation_ && pro_analytics_supports_local(request_.kind)) {
        stop_history_collection();
        pages_->setCurrentIndex(Loading);
        const auto generation = ++generation_;
        if (request_.kind == pro::Kind::MarketPulse) {
            loading_label_->setText(request_.include_market_history
                ? tr("Loading market pulse quotes and daily history…")
                : tr("Loading market pulse quotes from your data sources…"));
            run_local_market_pulse(generation);
        } else {
            loading_label_->setText(tr("Loading daily closes from your market data sources…"));
            run_local_report(generation);
        }
        return;
    }
    if (!auth::AuthManager::instance().is_authenticated()) {
        show_error(tr("Sign in to Fincept to run this report."), false);
        return;
    }
    const quint64 generation = ++generation_;
    loading_label_->setText(tr("Computing the report on the Fincept server…"));
    pages_->setCurrentIndex(Loading);
    LOG_DEBUG(kProAnalyticsTag, QString("Report requested (kind %1)").arg(static_cast<int>(request_.kind)));
    fincept::HttpClient::instance().get(
        request_path(),
        [this, generation](fincept::Result<QJsonDocument> result) {
            if (generation != generation_)
                return; // superseded by a newer subject or run
            if (result.is_err()) {
                const int status = fincept::HttpClient::status_from_error(result.error());
                QString message = status > 0 ? fincept::HttpClient::message_from_error(result.error()) : QString();
                if (status == 402) {
                    message = fincept::billing::PlanAccess::instance().with_upgrade_note(
                        message.isEmpty() ? tr("Not enough Fincept credits for this report. Nothing was charged.")
                                          : tr("%1 Nothing was charged.").arg(message),
                        QLatin1String(kProAnalyticsCategory));
                } else if (message.isEmpty()) {
                    message = status == 404   ? tr("The server has no data for this request.")
                              : status == 0   ? tr("The report could not be loaded (network or timeout).")
                                              : tr("The report could not be computed (HTTP %1).").arg(status);
                }
                show_error(message, status == 402);
                return;
            }
            const QJsonObject body = result.value().object();
            const QJsonObject data = body.value(QStringLiteral("data")).toObject();
            if (!data.value(QStringLiteral("report")).isObject()) {
                show_error(tr("The server answered without a report."), false);
                return;
            }
            show_report(data, body.value(QStringLiteral("meta")).toObject());
        },
        this);
}

// ── ProAnalyticsDialog ───────────────────────────────────────────────────────

ProAnalyticsDialog::ProAnalyticsDialog(pro::Kind kind, QWidget* parent) : QDialog(parent), kind_(kind) {
    setObjectName(QStringLiteral("proAnalyticsDialog"));
    setWindowTitle(pro_analytics_supports_local(kind) ? local_report_title(kind)
                                                   : tr("Pro analytics — %1").arg(pro::title(kind)));
    setModal(false);
    resize(metrics::width(940), metrics::height(700));
    setStyleSheet(QString("QDialog#proAnalyticsDialog{background:%1;}"
                          "QLabel#padLabel{color:%2;font-size:" + fonts::px(-2) + "px;font-weight:700;"
                          "background:transparent;}"
                          "QDialog#proAnalyticsDialog QLineEdit{background:%3;color:%4;border:1px solid %5;"
                          "padding:3px 6px;font-size:" + fonts::px(0) + "px;}"
                          "QDialog#proAnalyticsDialog QLineEdit:focus{border-color:%6;}"
                          "QFrame#padBar{background:%3;border:none;border-bottom:1px solid %5;}")
                      .arg(colors::BG_BASE(), colors::TEXT_TERTIARY(), colors::BG_SURFACE(), colors::TEXT_PRIMARY(),
                           colors::BORDER_MED(), colors::AMBER()));

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    auto* bar = new QFrame(this);
    bar->setObjectName(QStringLiteral("padBar"));
    auto* bl = new QHBoxLayout(bar);
    bl->setContentsMargins(12, 8, 12, 8);
    bl->setSpacing(8);
    auto add_label = [&](const QString& text) {
        auto* l = new QLabel(text, bar);
        l->setObjectName(QStringLiteral("padLabel"));
        bl->addWidget(l);
    };
    if (kind_ == pro::Kind::OptionsPositioning || kind_ == pro::Kind::TechnicalRating) {
        add_label(tr("SYMBOL"));
        symbol_edit_ = new QLineEdit(bar);
        symbol_edit_->setObjectName(QStringLiteral("proAnalyticsSymbol"));
        symbol_edit_->setPlaceholderText(kind_ == pro::Kind::OptionsPositioning ? tr("US stock, ETF or index root — SPY")
                                                                                 : tr("Any symbol — MSFT"));
        symbol_edit_->setMaximumWidth(metrics::width(260));
        symbol_edit_->setAccessibleName(tr("Symbol for the report"));
        bl->addWidget(symbol_edit_);
    } else if (kind_ == pro::Kind::PortfolioRisk) {
        add_label(tr("HOLDINGS"));
        symbol_edit_ = new QLineEdit(bar);
        symbol_edit_->setObjectName(QStringLiteral("proAnalyticsHoldings"));
        symbol_edit_->setPlaceholderText(tr("Comma-separated symbols, up to %1 — AAPL, MSFT, KO").arg(kProAnalyticsMaxHoldings));
        symbol_edit_->setAccessibleName(tr("Holdings for the report, comma-separated"));
        bl->addWidget(symbol_edit_, 3);
        add_label(tr("WEIGHTS"));
        weights_edit_ = new QLineEdit(bar);
        weights_edit_->setObjectName(QStringLiteral("proAnalyticsWeights"));
        weights_edit_->setPlaceholderText(tr("Optional, same order — 50, 30, 20 (blank = equal)"));
        weights_edit_->setAccessibleName(tr("Weights of the holdings, comma-separated, optional"));
        bl->addWidget(weights_edit_, 2);
    } else {
        add_label(tr("MARKET PULSE — ALL ASSET CLASSES"));
    }
    if (pro_analytics_supports_local(kind_)) {
        local_calculation_ = new QCheckBox(tr("Local calculation"), bar);
        local_calculation_->setChecked(true);
        bl->addWidget(local_calculation_);
    }
    if (kind_ == pro::Kind::MarketPulse) {
        market_history_ = new QCheckBox(tr("Include historical changes"), bar);
        market_history_->setToolTip(tr("Load shared daily history for the cross-asset snapshot, regional benchmark and "
                                       "sectors to calculate 1-week, 1-month, year-to-date and 1-year changes."));
        bl->addWidget(market_history_);
    }
    auto* refresh = enterprise::make_cta_button(tr("RUN / REFRESH"), QString(), enterprise::CtaStyle::Outline, bar);
    refresh->setObjectName(QStringLiteral("proAnalyticsRefresh"));
    refresh->setAccessibleName(tr("Run or refresh the report for the inputs above"));
    refresh_btn_ = refresh;
    const auto sync_refresh = [this]() {
        if (local_calculation_ && local_calculation_->isChecked())
            refresh_btn_->setProperty(fincept::core::agent::kAgentRiskProperty, QVariant());
        else
            pro_analytics_mark_spend(refresh_btn_);
    };
    sync_refresh();
    connect(&fincept::billing::PlanAccess::instance(), &fincept::billing::PlanAccess::changed, this, sync_refresh);
    bl->addWidget(refresh);
    bl->addStretch(1);
    root->addWidget(bar);

    panel_ = new ProAnalyticsPanel(this);
    root->addWidget(panel_, 1);
    connect(refresh, &QPushButton::clicked, panel_, &ProAnalyticsPanel::run);
    connect(panel_, &ProAnalyticsPanel::input_sync_requested, this, &ProAnalyticsDialog::apply_inputs);
    if (local_calculation_) {
        panel_->set_local_calculation(true);
        connect(local_calculation_, &QCheckBox::toggled, this, [this, sync_refresh](bool enabled) {
            panel_->set_local_calculation(enabled);
            if (market_history_)
                market_history_->setVisible(enabled);
            apply_inputs();
            sync_refresh();
        });
    }
    if (market_history_)
        connect(market_history_, &QCheckBox::toggled, this, &ProAnalyticsDialog::apply_inputs);

    if (symbol_edit_)
        connect(symbol_edit_, &QLineEdit::returnPressed, refresh, &QPushButton::click);
    if (weights_edit_)
        connect(weights_edit_, &QLineEdit::returnPressed, refresh, &QPushButton::click);
}

void ProAnalyticsDialog::set_request(const pro::Request& request) {
    pro::Request r = request;
    r.kind = kind_;
    if (symbol_edit_) {
        if (kind_ == pro::Kind::PortfolioRisk)
            symbol_edit_->setText(r.symbols.join(QStringLiteral(", ")));
        else
            symbol_edit_->setText(r.symbol.trimmed().toUpper());
    }
    if (weights_edit_) {
        QStringList weights;
        if (r.weights.size() == r.symbols.size())
            for (double w : r.weights)
                weights << QString::number(w, 'g', 6);
        weights_edit_->setText(weights.join(QStringLiteral(", ")));
    }
    if (market_history_)
        r.include_market_history = market_history_->isChecked();
    panel_->set_request(r);
}

void ProAnalyticsDialog::apply_inputs() {
    pro::Request r = panel_->request();
    r.kind = kind_;
    if (kind_ == pro::Kind::PortfolioRisk) {
        r.symbols.clear();
        r.weights.clear();
        for (const QString& part : symbol_edit_->text().split(QLatin1Char(','), Qt::SkipEmptyParts)) {
            const QString s = part.trimmed().toUpper();
            if (!s.isEmpty() && !r.symbols.contains(s))
                r.symbols << s;
        }
        bool ok = true;
        QVector<double> weights;
        const auto entered_weights = weights_edit_->text().trimmed();
        const auto split_mode = panel_->local_calculation() ? Qt::KeepEmptyParts : Qt::SkipEmptyParts;
        const auto parts = entered_weights.isEmpty() ? QStringList{} : entered_weights.split(QLatin1Char(','), split_mode);
        for (const QString& part : parts) {
            bool one = false;
            const double w = part.trimmed().toDouble(&one);
            ok = ok && one && w >= 0;
            weights << w;
        }
        if (ok && weights.size() == r.symbols.size())
            r.weights = weights; // otherwise equal weights (the server normalises)
        else if (panel_->local_calculation() && !entered_weights.isEmpty())
            r.weights = {std::numeric_limits<double>::quiet_NaN()};
    } else if (symbol_edit_) {
        r.symbol = symbol_edit_->text().trimmed().toUpper();
    }
    if (market_history_)
        r.include_market_history = market_history_->isChecked();
    panel_->set_request(r, /*autorun=*/false); // RUN / REFRESH runs it right after
}

} // namespace fincept::ui
