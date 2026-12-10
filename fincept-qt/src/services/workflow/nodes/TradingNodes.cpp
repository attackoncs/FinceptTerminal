#include "services/workflow/nodes/TradingNodes.h"

#include "services/workflow/NodeRegistry.h"

#include <QCoreApplication>

namespace fincept::workflow {

// accent_color: node-category identity colours, written for the dark theme;
// the node editor draws them through ui::colors::legible().
void register_trading_nodes(NodeRegistry& registry) {
    registry.register_type({
        .type_id = "trading.place_order",
        .display_name = QCoreApplication::translate("WorkflowNodes", "Place Order"),
        .category = QCoreApplication::translate("WorkflowNodes", "Trading"),
        .description = QCoreApplication::translate("WorkflowNodes", "Submit a buy or sell order"),
        .icon_text = "T",
        .accent_color = "#16a34a",
        .version = 2,
        .inputs = {{"input_0", QCoreApplication::translate("WorkflowNodes", "Data In"), PortDirection::Input,
                    ConnectionType::Main}},
        .outputs = {{"output_main", QCoreApplication::translate("WorkflowNodes", "Main"), PortDirection::Output,
                     ConnectionType::Main}},
        .parameters =
            {
                {"mode",
                 QCoreApplication::translate("WorkflowNodes", "Mode"),
                 "select",
                 "paper",
                 {"paper", "live"},
                 QCoreApplication::translate(
                     "WorkflowNodes", "Paper = simulated. Live = real broker, and only when the workflow is armed LIVE")},
                {"broker",
                 QCoreApplication::translate("WorkflowNodes", "Broker"),
                 "select",
                 "fyers",
                 {"fyers", "zerodha", "alpaca", "ibkr", "upstox", "dhan"},
                 QCoreApplication::translate("WorkflowNodes", "Broker (live mode only)")},
                {"symbol", QCoreApplication::translate("WorkflowNodes", "Symbol"), "string", "", {},
                 QCoreApplication::translate("WorkflowNodes", "Ticker symbol"), true},
                {"exchange", QCoreApplication::translate("WorkflowNodes", "Exchange"), "select", "NSE",
                 {"NSE", "BSE", "NFO", "MCX", "CDS", "NASDAQ", "NYSE"}, ""},
                {"side", QCoreApplication::translate("WorkflowNodes", "Side"), "select", "buy", {"buy", "sell"}, "",
                 true},
                {"product_type",
                 QCoreApplication::translate("WorkflowNodes", "Product Type"),
                 "select",
                 "delivery",
                 {"delivery", "intraday", "margin", "mtf"},
                 QCoreApplication::translate("WorkflowNodes", "Delivery = CNC/Holdings, Intraday = MIS")},
                {"order_type", QCoreApplication::translate("WorkflowNodes", "Order Type"), "select", "market",
                 {"market", "limit", "stop", "stop_limit"}, ""},
                {"quantity", QCoreApplication::translate("WorkflowNodes", "Quantity"), "number", 1, {},
                 QCoreApplication::translate("WorkflowNodes", "Number of shares/contracts"), true},
                {"price", QCoreApplication::translate("WorkflowNodes", "Limit Price"), "number", 0, {},
                 QCoreApplication::translate("WorkflowNodes", "Required for limit / stop_limit orders")},
                // Stop / stop_limit orders had no trigger field: paper always failed and live
                // went to the broker as SL / SL-M with trigger 0.
                {"stop_price", QCoreApplication::translate("WorkflowNodes", "Trigger Price"), "number", 0, {},
                 QCoreApplication::translate("WorkflowNodes", "Required for stop / stop_limit orders")},
                {"validity", QCoreApplication::translate("WorkflowNodes", "Validity"), "select", "DAY", {"DAY", "IOC"},
                 ""},
            },
        .execute = nullptr,
    });

    registry.register_type({
        .type_id = "trading.cancel_order",
        .display_name = QCoreApplication::translate("WorkflowNodes", "Cancel Order"),
        .category = QCoreApplication::translate("WorkflowNodes", "Trading"),
        .description = QCoreApplication::translate("WorkflowNodes", "Cancel an existing order"),
        .icon_text = "T",
        .accent_color = "#16a34a",
        .version = 2,
        .inputs = {{"input_0", QCoreApplication::translate("WorkflowNodes", "Data In"), PortDirection::Input,
                    ConnectionType::Main}},
        .outputs = {{"output_main", QCoreApplication::translate("WorkflowNodes", "Main"), PortDirection::Output,
                     ConnectionType::Main}},
        .parameters =
            {
                {"mode", QCoreApplication::translate("WorkflowNodes", "Mode"), "select", "paper", {"paper", "live"}, ""},
                {"broker", QCoreApplication::translate("WorkflowNodes", "Broker"), "select", "fyers",
                 {"fyers", "zerodha", "alpaca", "ibkr", "upstox", "dhan"}, ""},
                {"order_id", QCoreApplication::translate("WorkflowNodes", "Order ID"), "string", "", {},
                 QCoreApplication::translate("WorkflowNodes", "Order ID to cancel"), true},
            },
        .execute = nullptr,
    });

    registry.register_type({
        .type_id = "trading.modify_order",
        .display_name = QCoreApplication::translate("WorkflowNodes", "Modify Order"),
        .category = QCoreApplication::translate("WorkflowNodes", "Trading"),
        .description = QCoreApplication::translate("WorkflowNodes", "Modify an existing order"),
        .icon_text = "T",
        .accent_color = "#16a34a",
        .version = 2,
        .inputs = {{"input_0", QCoreApplication::translate("WorkflowNodes", "Data In"), PortDirection::Input,
                    ConnectionType::Main}},
        .outputs = {{"output_main", QCoreApplication::translate("WorkflowNodes", "Main"), PortDirection::Output,
                     ConnectionType::Main}},
        .parameters =
            {
                {"mode", QCoreApplication::translate("WorkflowNodes", "Mode"), "select", "paper", {"paper", "live"}, ""},
                {"broker", QCoreApplication::translate("WorkflowNodes", "Broker"), "select", "fyers",
                 {"fyers", "zerodha", "alpaca", "ibkr", "upstox", "dhan"}, ""},
                {"order_id", QCoreApplication::translate("WorkflowNodes", "Order ID"), "string", "", {},
                 QCoreApplication::translate("WorkflowNodes", "Order ID to modify"), true},
                {"quantity", QCoreApplication::translate("WorkflowNodes", "New Quantity"), "number", 0, {}, ""},
                {"price", QCoreApplication::translate("WorkflowNodes", "New Price"), "number", 0, {}, ""},
            },
        .execute = nullptr,
    });

    registry.register_type({
        .type_id = "trading.get_orders",
        .display_name = QCoreApplication::translate("WorkflowNodes", "Get Orders"),
        .category = QCoreApplication::translate("WorkflowNodes", "Trading"),
        .description = QCoreApplication::translate("WorkflowNodes", "Retrieve current orders"),
        .icon_text = "T",
        .accent_color = "#16a34a",
        .version = 2,
        .inputs = {{"input_0", QCoreApplication::translate("WorkflowNodes", "Data In"), PortDirection::Input,
                    ConnectionType::Main}},
        .outputs = {{"output_main", QCoreApplication::translate("WorkflowNodes", "Main"), PortDirection::Output,
                     ConnectionType::Main}},
        .parameters =
            {
                {"mode", QCoreApplication::translate("WorkflowNodes", "Mode"), "select", "paper", {"paper", "live"}, ""},
                {"broker", QCoreApplication::translate("WorkflowNodes", "Broker"), "select", "fyers",
                 {"fyers", "zerodha", "alpaca", "ibkr", "upstox", "dhan"}, ""},
                {"status", QCoreApplication::translate("WorkflowNodes", "Status"), "select", "all",
                 {"all", "open", "filled", "cancelled"}, ""},
            },
        .execute = nullptr,
    });

    registry.register_type({
        .type_id = "trading.get_positions",
        .display_name = QCoreApplication::translate("WorkflowNodes", "Get Positions"),
        .category = QCoreApplication::translate("WorkflowNodes", "Trading"),
        .description = QCoreApplication::translate("WorkflowNodes", "Retrieve open positions"),
        .icon_text = "T",
        .accent_color = "#16a34a",
        .version = 2,
        .inputs = {{"input_0", QCoreApplication::translate("WorkflowNodes", "Data In"), PortDirection::Input,
                    ConnectionType::Main}},
        .outputs = {{"output_main", QCoreApplication::translate("WorkflowNodes", "Main"), PortDirection::Output,
                     ConnectionType::PortfolioData}},
        .parameters =
            {
                {"mode", QCoreApplication::translate("WorkflowNodes", "Mode"), "select", "paper", {"paper", "live"}, ""},
                {"broker", QCoreApplication::translate("WorkflowNodes", "Broker"), "select", "fyers",
                 {"fyers", "zerodha", "alpaca", "ibkr", "upstox", "dhan"}, ""},
            },
        .execute = nullptr,
    });

    registry.register_type({
        .type_id = "trading.get_holdings",
        .display_name = QCoreApplication::translate("WorkflowNodes", "Get Holdings"),
        .category = QCoreApplication::translate("WorkflowNodes", "Trading"),
        .description = QCoreApplication::translate("WorkflowNodes", "Retrieve portfolio holdings (live mode only)"),
        .icon_text = "T",
        .accent_color = "#16a34a",
        .version = 2,
        .inputs = {{"input_0", QCoreApplication::translate("WorkflowNodes", "Data In"), PortDirection::Input,
                    ConnectionType::Main}},
        .outputs = {{"output_main", QCoreApplication::translate("WorkflowNodes", "Main"), PortDirection::Output,
                     ConnectionType::PortfolioData}},
        .parameters =
            {
                {"mode", QCoreApplication::translate("WorkflowNodes", "Mode"), "select", "live", {"paper", "live"}, ""},
                {"broker", QCoreApplication::translate("WorkflowNodes", "Broker"), "select", "fyers",
                 {"fyers", "zerodha", "alpaca", "ibkr", "upstox", "dhan"}, ""},
            },
        .execute = nullptr,
    });

    registry.register_type({
        .type_id = "trading.get_balance",
        .display_name = QCoreApplication::translate("WorkflowNodes", "Get Balance"),
        .category = QCoreApplication::translate("WorkflowNodes", "Trading"),
        .description = QCoreApplication::translate("WorkflowNodes", "Retrieve account balance and buying power"),
        .icon_text = "T",
        .accent_color = "#16a34a",
        .version = 2,
        .inputs = {{"input_0", QCoreApplication::translate("WorkflowNodes", "Data In"), PortDirection::Input,
                    ConnectionType::Main}},
        .outputs = {{"output_main", QCoreApplication::translate("WorkflowNodes", "Main"), PortDirection::Output,
                     ConnectionType::Main}},
        .parameters =
            {
                {"mode", QCoreApplication::translate("WorkflowNodes", "Mode"), "select", "paper", {"paper", "live"}, ""},
                {"broker", QCoreApplication::translate("WorkflowNodes", "Broker"), "select", "fyers",
                 {"fyers", "zerodha", "alpaca", "ibkr", "upstox", "dhan"}, ""},
            },
        .execute = nullptr,
    });

    registry.register_type({
        .type_id = "trading.close_position",
        .display_name = QCoreApplication::translate("WorkflowNodes", "Close Position"),
        .category = QCoreApplication::translate("WorkflowNodes", "Trading"),
        .description =
            QCoreApplication::translate("WorkflowNodes", "Close an open position (opposite side of what is held, never flips it)"),
        .icon_text = "T",
        .accent_color = "#16a34a",
        .version = 2,
        .inputs = {{"input_0", QCoreApplication::translate("WorkflowNodes", "Data In"), PortDirection::Input,
                    ConnectionType::Main}},
        .outputs = {{"output_main", QCoreApplication::translate("WorkflowNodes", "Main"), PortDirection::Output,
                     ConnectionType::Main}},
        .parameters =
            {
                {"mode", QCoreApplication::translate("WorkflowNodes", "Mode"), "select", "paper", {"paper", "live"}, ""},
                {"broker", QCoreApplication::translate("WorkflowNodes", "Broker"), "select", "fyers",
                 {"fyers", "zerodha", "alpaca", "ibkr", "upstox", "dhan"}, ""},
                {"symbol", QCoreApplication::translate("WorkflowNodes", "Symbol"), "string", "", {},
                 QCoreApplication::translate("WorkflowNodes", "Ticker symbol"), true},
                {"exchange", QCoreApplication::translate("WorkflowNodes", "Exchange"), "select", "NSE",
                 {"NSE", "BSE", "NFO", "MCX", "CDS", "NASDAQ", "NYSE"}, ""},
                {"product_type", QCoreApplication::translate("WorkflowNodes", "Product Type"), "select", "delivery",
                 {"delivery", "intraday", "margin", "mtf"}, ""},
                {"quantity", QCoreApplication::translate("WorkflowNodes", "Quantity"), "number", 0, {},
                 QCoreApplication::translate("WorkflowNodes", "0 = whole position; capped at the position size")},
            },
        .execute = nullptr,
    });

    // ── Tier 1 additions ───────────────────────────────────────────

    registry.register_type({
        .type_id = "trading.bracket_order",
        .display_name = QCoreApplication::translate("WorkflowNodes", "Bracket Order"),
        .category = QCoreApplication::translate("WorkflowNodes", "Trading"),
        .description = QCoreApplication::translate("WorkflowNodes", "OCO bracket: entry + stop loss + take profit"),
        .icon_text = "T",
        .accent_color = "#16a34a",
        .version = 2,
        .inputs = {{"input_0", QCoreApplication::translate("WorkflowNodes", "Data In"), PortDirection::Input,
                    ConnectionType::Main}},
        .outputs = {{"output_main", QCoreApplication::translate("WorkflowNodes", "Main"), PortDirection::Output,
                     ConnectionType::Main}},
        .parameters =
            {
                {"mode", QCoreApplication::translate("WorkflowNodes", "Mode"), "select", "paper", {"paper", "live"}, ""},
                {"broker", QCoreApplication::translate("WorkflowNodes", "Broker"), "select", "fyers",
                 {"fyers", "zerodha", "alpaca", "ibkr", "upstox", "dhan"}, ""},
                {"symbol", QCoreApplication::translate("WorkflowNodes", "Symbol"), "string", "", {}, "", true},
                {"exchange", QCoreApplication::translate("WorkflowNodes", "Exchange"), "select", "NSE",
                 {"NSE", "BSE", "NFO", "MCX", "CDS", "NASDAQ", "NYSE"}, ""},
                {"side", QCoreApplication::translate("WorkflowNodes", "Side"), "select", "buy", {"buy", "sell"}, "",
                 true},
                {"quantity", QCoreApplication::translate("WorkflowNodes", "Quantity"), "number", 1, {}, "", true},
                {"entry_price", QCoreApplication::translate("WorkflowNodes", "Entry Price"), "number", 0, {},
                 QCoreApplication::translate("WorkflowNodes", "Limit price")},
                {"stop_loss", QCoreApplication::translate("WorkflowNodes", "Stop Loss"), "number", 0, {},
                 QCoreApplication::translate("WorkflowNodes", "Stop price"), true},
                {"take_profit", QCoreApplication::translate("WorkflowNodes", "Take Profit"), "number", 0, {},
                 QCoreApplication::translate("WorkflowNodes", "Target price"), true},
            },
        .execute = nullptr,
    });

    registry.register_type({
        .type_id = "trading.trailing_stop",
        .display_name = QCoreApplication::translate("WorkflowNodes", "Trailing Stop"),
        .category = QCoreApplication::translate("WorkflowNodes", "Trading"),
        .description = QCoreApplication::translate(
            "WorkflowNodes", "Protective stop placed a trail away from the last price, on the position's side"),
        .icon_text = "T",
        .accent_color = "#16a34a",
        .version = 2,
        .inputs = {{"input_0", QCoreApplication::translate("WorkflowNodes", "Data In"), PortDirection::Input,
                    ConnectionType::Main}},
        .outputs = {{"output_main", QCoreApplication::translate("WorkflowNodes", "Main"), PortDirection::Output,
                     ConnectionType::Main}},
        .parameters =
            {
                {"mode", QCoreApplication::translate("WorkflowNodes", "Mode"), "select", "paper", {"paper", "live"}, ""},
                {"broker", QCoreApplication::translate("WorkflowNodes", "Broker"), "select", "fyers",
                 {"fyers", "zerodha", "alpaca", "ibkr", "upstox", "dhan"}, ""},
                {"symbol", QCoreApplication::translate("WorkflowNodes", "Symbol"), "string", "", {}, "", true},
                {"exchange", QCoreApplication::translate("WorkflowNodes", "Exchange"), "select", "NSE",
                 {"NSE", "BSE", "NFO", "MCX", "CDS", "NASDAQ", "NYSE"}, ""},
                {"product_type", QCoreApplication::translate("WorkflowNodes", "Product Type"), "select", "intraday",
                 {"delivery", "intraday", "margin", "mtf"}, ""},
                {"trail_type", QCoreApplication::translate("WorkflowNodes", "Trail Type"), "select", "percent",
                 {"percent", "fixed"}, ""},
                {"trail_value",
                 QCoreApplication::translate("WorkflowNodes", "Trail Value"),
                 "number",
                 5.0,
                 {},
                 QCoreApplication::translate(
                     "WorkflowNodes",
                     "Distance from the last price: % (percent) or price points (fixed). Static stop — not re-trailed")},
                {"quantity", QCoreApplication::translate("WorkflowNodes", "Quantity"), "number", 0, {},
                 QCoreApplication::translate("WorkflowNodes", "0 = whole position (never more than held)")},
            },
        .execute = nullptr,
    });

    registry.register_type({
        .type_id = "trading.scale_in",
        .display_name = QCoreApplication::translate("WorkflowNodes", "Scale In"),
        .category = QCoreApplication::translate("WorkflowNodes", "Trading"),
        .description = QCoreApplication::translate("WorkflowNodes", "Gradually build position in tranches"),
        .icon_text = "T",
        .accent_color = "#16a34a",
        .version = 2,
        .inputs = {{"input_0", QCoreApplication::translate("WorkflowNodes", "Data In"), PortDirection::Input,
                    ConnectionType::Main}},
        .outputs = {{"output_main", QCoreApplication::translate("WorkflowNodes", "Main"), PortDirection::Output,
                     ConnectionType::Main}},
        .parameters =
            {
                {"mode", QCoreApplication::translate("WorkflowNodes", "Mode"), "select", "paper", {"paper", "live"}, ""},
                {"broker", QCoreApplication::translate("WorkflowNodes", "Broker"), "select", "fyers",
                 {"fyers", "zerodha", "alpaca", "ibkr", "upstox", "dhan"}, ""},
                {"symbol", QCoreApplication::translate("WorkflowNodes", "Symbol"), "string", "", {}, "", true},
                {"exchange", QCoreApplication::translate("WorkflowNodes", "Exchange"), "select", "NSE",
                 {"NSE", "BSE", "NFO", "MCX", "CDS", "NASDAQ", "NYSE"}, ""},
                {"product_type", QCoreApplication::translate("WorkflowNodes", "Product Type"), "select", "delivery",
                 {"delivery", "intraday", "margin", "mtf"}, ""},
                {"side", QCoreApplication::translate("WorkflowNodes", "Side"), "select", "buy", {"buy", "sell"}, ""},
                {"total_quantity", QCoreApplication::translate("WorkflowNodes", "Total Qty"), "number", 100, {}, "",
                 true},
                {"tranches", QCoreApplication::translate("WorkflowNodes", "Tranches"), "number", 4, {},
                 QCoreApplication::translate("WorkflowNodes", "Number of orders")},
                {"interval_sec", QCoreApplication::translate("WorkflowNodes", "Interval (sec)"), "number", 60, {},
                 QCoreApplication::translate("WorkflowNodes", "Seconds between orders")},
            },
        .execute = nullptr,
    });

    // ── Phase 3 §6: OpenAlgo-parity live trading nodes ─────────────
    // Definitions only — execution is wired in ServiceBridges.cpp
    // (wire_trading_bridges) against UnifiedTrading / the active broker.

    // Data: Get Quote — live LTP/bid/ask/volume/OI for a single symbol.
    registry.register_type({
        .type_id = "trading.get_quote",
        .display_name = QCoreApplication::translate("WorkflowNodes", "Get Quote"),
        .category = QCoreApplication::translate("WorkflowNodes", "Trading"),
        .description = QCoreApplication::translate(
            "WorkflowNodes", "Fetch a live broker quote (LTP, bid, ask, volume, OI) for a symbol"),
        .icon_text = "T",
        .accent_color = "#16a34a",
        .version = 1,
        .inputs = {{"input_0", QCoreApplication::translate("WorkflowNodes", "Data In"), PortDirection::Input,
                    ConnectionType::Main}},
        .outputs = {{"output_main", QCoreApplication::translate("WorkflowNodes", "Main"), PortDirection::Output,
                     ConnectionType::MarketData}},
        .parameters =
            {
                {"account_id", QCoreApplication::translate("WorkflowNodes", "Account ID"), "string", "", {},
                 QCoreApplication::translate("WorkflowNodes", "Leave blank to use active account for broker")},
                {"broker", QCoreApplication::translate("WorkflowNodes", "Broker"), "select", "fyers",
                 {"fyers", "zerodha", "alpaca", "ibkr", "upstox", "dhan"}, ""},
                {"symbol", QCoreApplication::translate("WorkflowNodes", "Symbol"), "string", "", {},
                 QCoreApplication::translate("WorkflowNodes", "Ticker symbol"), true},
                {"exchange", QCoreApplication::translate("WorkflowNodes", "Exchange"), "select", "NSE",
                 {"NSE", "BSE", "NFO", "MCX", "CDS", "NASDAQ", "NYSE"}, ""},
            },
        .execute = nullptr,
    });

    // Data: Get Position — quantity/avg_price/pnl for a single symbol.
    registry.register_type({
        .type_id = "trading.get_position",
        .display_name = QCoreApplication::translate("WorkflowNodes", "Get Position"),
        .category = QCoreApplication::translate("WorkflowNodes", "Trading"),
        .description = QCoreApplication::translate(
            "WorkflowNodes", "Fetch the open position (qty, avg price, P&L) for a single symbol"),
        .icon_text = "T",
        .accent_color = "#16a34a",
        .version = 1,
        .inputs = {{"input_0", QCoreApplication::translate("WorkflowNodes", "Data In"), PortDirection::Input,
                    ConnectionType::Main}},
        .outputs = {{"output_main", QCoreApplication::translate("WorkflowNodes", "Main"), PortDirection::Output,
                     ConnectionType::PortfolioData}},
        .parameters =
            {
                {"account_id", QCoreApplication::translate("WorkflowNodes", "Account ID"), "string", "", {},
                 QCoreApplication::translate("WorkflowNodes", "Leave blank to use active account for broker")},
                {"broker", QCoreApplication::translate("WorkflowNodes", "Broker"), "select", "fyers",
                 {"fyers", "zerodha", "alpaca", "ibkr", "upstox", "dhan"}, ""},
                {"symbol", QCoreApplication::translate("WorkflowNodes", "Symbol"), "string", "", {},
                 QCoreApplication::translate("WorkflowNodes", "Ticker symbol"), true},
                {"exchange", QCoreApplication::translate("WorkflowNodes", "Exchange"), "select", "NSE",
                 {"NSE", "BSE", "NFO", "MCX", "CDS", "NASDAQ", "NYSE"}, ""},
                {"product", QCoreApplication::translate("WorkflowNodes", "Product"), "select", "",
                 {"", "MIS", "CNC", "NRML"}, QCoreApplication::translate("WorkflowNodes", "Optional product filter")},
            },
        .execute = nullptr,
    });

    // Order: Smart Order — position-aware order (targets a net position size).
    registry.register_type({
        .type_id = "trading.smart_order",
        .display_name = QCoreApplication::translate("WorkflowNodes", "Smart Order"),
        .category = QCoreApplication::translate("WorkflowNodes", "Trading"),
        .description = QCoreApplication::translate(
            "WorkflowNodes", "Position-aware order — buys/sells the delta needed to reach a target position size"),
        .icon_text = "T",
        .accent_color = "#16a34a",
        .version = 1,
        .inputs = {{"input_0", QCoreApplication::translate("WorkflowNodes", "Data In"), PortDirection::Input,
                    ConnectionType::Main}},
        .outputs = {{"output_main", QCoreApplication::translate("WorkflowNodes", "Main"), PortDirection::Output,
                     ConnectionType::Main}},
        .parameters =
            {
                {"account_id", QCoreApplication::translate("WorkflowNodes", "Account ID"), "string", "", {},
                 QCoreApplication::translate("WorkflowNodes", "Leave blank to use active account for broker")},
                {"broker", QCoreApplication::translate("WorkflowNodes", "Broker"), "select", "fyers",
                 {"fyers", "zerodha", "alpaca", "ibkr", "upstox", "dhan"}, ""},
                {"symbol", QCoreApplication::translate("WorkflowNodes", "Symbol"), "string", "", {},
                 QCoreApplication::translate("WorkflowNodes", "Ticker symbol"), true},
                {"exchange", QCoreApplication::translate("WorkflowNodes", "Exchange"), "select", "NSE",
                 {"NSE", "BSE", "NFO", "MCX", "CDS", "NASDAQ", "NYSE"}, ""},
                {"position_size",
                 QCoreApplication::translate("WorkflowNodes", "Position Size"),
                 "number",
                 0,
                 {},
                 QCoreApplication::translate("WorkflowNodes", "Target net position (+long / -short / 0=flatten)"),
                 true},
                {"order_type", QCoreApplication::translate("WorkflowNodes", "Order Type"), "select", "market",
                 {"market", "limit"}, ""},
                {"price", QCoreApplication::translate("WorkflowNodes", "Limit Price"), "number", 0, {},
                 QCoreApplication::translate("WorkflowNodes", "Price for limit orders")},
                {"product", QCoreApplication::translate("WorkflowNodes", "Product"), "select", "intraday",
                 {"delivery", "intraday", "margin", "mtf"}, ""},
            },
        .execute = nullptr,
    });

    // Order: Cancel All — cancel every open order on the account.
    registry.register_type({
        .type_id = "trading.cancel_all",
        .display_name = QCoreApplication::translate("WorkflowNodes", "Cancel All Orders"),
        .category = QCoreApplication::translate("WorkflowNodes", "Trading"),
        .description = QCoreApplication::translate("WorkflowNodes", "Cancel all open orders on the account"),
        .icon_text = "T",
        .accent_color = "#16a34a",
        .version = 1,
        .inputs = {{"input_0", QCoreApplication::translate("WorkflowNodes", "Data In"), PortDirection::Input,
                    ConnectionType::Main}},
        .outputs = {{"output_main", QCoreApplication::translate("WorkflowNodes", "Main"), PortDirection::Output,
                     ConnectionType::Main}},
        .parameters =
            {
                {"account_id", QCoreApplication::translate("WorkflowNodes", "Account ID"), "string", "", {},
                 QCoreApplication::translate("WorkflowNodes", "Leave blank to use active account for broker")},
                {"broker", QCoreApplication::translate("WorkflowNodes", "Broker"), "select", "fyers",
                 {"fyers", "zerodha", "alpaca", "ibkr", "upstox", "dhan"}, ""},
            },
        .execute = nullptr,
    });

    // Order: Close All — square off every open position on the account.
    registry.register_type({
        .type_id = "trading.close_all",
        .display_name = QCoreApplication::translate("WorkflowNodes", "Close All Positions"),
        .category = QCoreApplication::translate("WorkflowNodes", "Trading"),
        .description = QCoreApplication::translate("WorkflowNodes", "Square off all open positions on the account"),
        .icon_text = "T",
        .accent_color = "#16a34a",
        .version = 1,
        .inputs = {{"input_0", QCoreApplication::translate("WorkflowNodes", "Data In"), PortDirection::Input,
                    ConnectionType::Main}},
        .outputs = {{"output_main", QCoreApplication::translate("WorkflowNodes", "Main"), PortDirection::Output,
                     ConnectionType::Main}},
        .parameters =
            {
                {"account_id", QCoreApplication::translate("WorkflowNodes", "Account ID"), "string", "", {},
                 QCoreApplication::translate("WorkflowNodes", "Leave blank to use active account for broker")},
                {"broker", QCoreApplication::translate("WorkflowNodes", "Broker"), "select", "fyers",
                 {"fyers", "zerodha", "alpaca", "ibkr", "upstox", "dhan"}, ""},
            },
        .execute = nullptr,
    });

    // Alert: Trading Alert — fire a workflow notification (no outputs).
    registry.register_type({
        .type_id = "trading.alert",
        .display_name = QCoreApplication::translate("WorkflowNodes", "Trading Alert"),
        .category = QCoreApplication::translate("WorkflowNodes", "Trading"),
        .description =
            QCoreApplication::translate("WorkflowNodes", "Send a trading alert via the notification system or log"),
        .icon_text = "T",
        .accent_color = "#16a34a",
        .version = 1,
        .inputs = {{"input_0", QCoreApplication::translate("WorkflowNodes", "Data In"), PortDirection::Input,
                    ConnectionType::Main}},
        .outputs = {},
        .parameters =
            {
                {"message", QCoreApplication::translate("WorkflowNodes", "Message"), "string", "", {},
                 QCoreApplication::translate("WorkflowNodes", "Alert message"), true},
                {"channel", QCoreApplication::translate("WorkflowNodes", "Channel"), "select", "notification",
                 {"notification", "log"},
                 QCoreApplication::translate("WorkflowNodes", "Where to deliver the alert")},
            },
        .execute = nullptr,
    });
}

} // namespace fincept::workflow
