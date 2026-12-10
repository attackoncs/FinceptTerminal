#include "core/layout/LayoutTemplates.h"

#include "core/identity/Uuid.h"

#include <QCoreApplication>
#include <QDateTime>

namespace fincept::layout {

QList<LayoutTemplates::Persona> LayoutTemplates::personas() {
    return {
        {QStringLiteral("equity_trader"), QCoreApplication::translate("LayoutTemplates", "Equity Trader"),
         QCoreApplication::translate("LayoutTemplates",
                                     "Stock trading with watchlist, ticker chart, and order book.")},
        {QStringLiteral("crypto_trader"), QCoreApplication::translate("LayoutTemplates", "Crypto Trader"),
         QCoreApplication::translate("LayoutTemplates",
                                     "Live order book and chart for spot and perpetual markets.")},
        {QStringLiteral("portfolio_manager"), QCoreApplication::translate("LayoutTemplates", "Portfolio Manager"),
         QCoreApplication::translate("LayoutTemplates",
                                     "Holdings, allocation, risk and performance dashboard.")},
        {QStringLiteral("research_analyst"), QCoreApplication::translate("LayoutTemplates", "Research Analyst"),
         QCoreApplication::translate("LayoutTemplates",
                                     "Equity research with fundamentals, news, and financials.")},
        {QStringLiteral("macro_economist"), QCoreApplication::translate("LayoutTemplates", "Macro Economist"),
         QCoreApplication::translate("LayoutTemplates", "DBnomics series, economic calendar, world maps.")},
    };
}

Workspace LayoutTemplates::make(const QString& persona_id) {
    Workspace w;
    w.id = LayoutId::generate();
    w.kind = QStringLiteral("builtin");
    w.created_at_unix = QDateTime::currentSecsSinceEpoch();
    w.updated_at_unix = w.created_at_unix;

    // Build a single frame with one representative panel for the persona.
    FrameLayout fl;
    fl.window_id = WindowId::generate();
    fl.name = QCoreApplication::translate("LayoutTemplates", "Main");

    PanelState p;
    p.instance_id = PanelInstanceId::generate();

    if (persona_id == QStringLiteral("equity_trader")) {
        w.name = QCoreApplication::translate("LayoutTemplates", "Equity Trader");
        p.type_id = QStringLiteral("equity_trading");
        p.title = QCoreApplication::translate("LayoutTemplates", "Equity Trading");
    } else if (persona_id == QStringLiteral("crypto_trader")) {
        w.name = QCoreApplication::translate("LayoutTemplates", "Crypto Trader");
        p.type_id = QStringLiteral("crypto_trading");
        p.title = QCoreApplication::translate("LayoutTemplates", "Crypto Trading");
    } else if (persona_id == QStringLiteral("portfolio_manager")) {
        w.name = QCoreApplication::translate("LayoutTemplates", "Portfolio Manager");
        p.type_id = QStringLiteral("portfolio");
        p.title = QCoreApplication::translate("LayoutTemplates", "Portfolio");
    } else if (persona_id == QStringLiteral("research_analyst")) {
        w.name = QCoreApplication::translate("LayoutTemplates", "Research Analyst");
        p.type_id = QStringLiteral("equity_research");
        p.title = QCoreApplication::translate("LayoutTemplates", "Equity Research");
    } else if (persona_id == QStringLiteral("macro_economist")) {
        w.name = QCoreApplication::translate("LayoutTemplates", "Macro Economist");
        p.type_id = QStringLiteral("economics");
        p.title = QCoreApplication::translate("LayoutTemplates", "Economics");
    } else {
        // Unknown persona — fall through to a blank dashboard frame so the
        // user always gets a usable window.
        w.name = QCoreApplication::translate("LayoutTemplates", "New Layout");
        w.kind = QStringLiteral("user");
        p.type_id = QStringLiteral("dashboard");
        p.title = QCoreApplication::translate("LayoutTemplates", "Dashboard");
    }

    fl.panels.append(p);
    fl.active_panel = p.instance_id;
    w.frames.append(fl);
    return w;
}

} // namespace fincept::layout
