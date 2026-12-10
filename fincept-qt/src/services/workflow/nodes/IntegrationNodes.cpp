#include "services/workflow/nodes/IntegrationNodes.h"

#include "core/logging/Logger.h"
#include "python/PythonRunner.h"
#include "services/workflow/NodeRegistry.h"

using fincept::python::PythonRunner;

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QUrl>

namespace fincept::workflow {

// accent_color: node-category identity colours, written for the dark theme;
// the node editor draws them through ui::colors::legible().
void register_integration_nodes(NodeRegistry& registry) {
    // ── MCP Tool Call ──────────────────────────────────────────────
    // Single node that routes to any internal Fincept MCP tool.
    // "tool" parameter accepts:
    //   - bare tool name (e.g. "get_quote")        → routed to fincept-terminal server
    //   - "serverId__toolName" OpenAI function form → routed via execute_openai_function
    registry.register_type({
        .type_id = "mcp.tool_call",
        .display_name = QCoreApplication::translate("WorkflowNodes", "MCP Tool"),
        .category = QCoreApplication::translate("WorkflowNodes", "MCP"),
        .description = QCoreApplication::translate("WorkflowNodes", "Call any Fincept internal MCP tool by name"),
        .icon_text = "M",
        .accent_color = "#6366f1",
        .version = 2,
        .inputs = {{"input_0", QCoreApplication::translate("WorkflowNodes", "Arguments"), PortDirection::Input,
                    ConnectionType::Main}},
        .outputs = {{"output_main", QCoreApplication::translate("WorkflowNodes", "Result"), PortDirection::Output,
                     ConnectionType::Main}},
        .parameters =
            {
                {"tool", QCoreApplication::translate("WorkflowNodes", "Tool"), "mcp_tool_select", "", {}, "", true},
            },
        .execute = nullptr, // wired in ServiceBridges::wire_all_bridges
    });

    // ── PDF Generate ───────────────────────────────────────────────
    registry.register_type({
        .type_id = "file.pdf_generate",
        .display_name = QCoreApplication::translate("WorkflowNodes", "PDF Report"),
        .category = QCoreApplication::translate("WorkflowNodes", "Files"),
        .description = QCoreApplication::translate("WorkflowNodes", "Generate PDF report from data"),
        .icon_text = "F",
        .accent_color = "#525252",
        .version = 1,
        .inputs = {{"input_0", QCoreApplication::translate("WorkflowNodes", "Data In"), PortDirection::Input,
                    ConnectionType::Main}},
        .outputs = {{"output_main", QCoreApplication::translate("WorkflowNodes", "Main"), PortDirection::Output,
                     ConnectionType::Main}},
        .parameters =
            {
                {"title", QCoreApplication::translate("WorkflowNodes", "Report Title"), "string", "Report", {}, "",
                 true},
                // "summary" had no branch in the bridge and "Include Charts" was never read;
                // both are gone rather than shown and ignored.
                {"template", QCoreApplication::translate("WorkflowNodes", "Template"), "select", "default",
                 {"default", "financial", "research"}, ""},
                {"path", QCoreApplication::translate("WorkflowNodes", "Output Path"), "string", "output/report.pdf", {},
                 "", true},
            },
        .execute = nullptr,
    });

    // ── Image Chart ────────────────────────────────────────────────
    registry.register_type({
        .type_id = "file.image_chart",
        .display_name = QCoreApplication::translate("WorkflowNodes", "Chart Image"),
        .category = QCoreApplication::translate("WorkflowNodes", "Files"),
        .description = QCoreApplication::translate("WorkflowNodes", "Generate chart as PNG image"),
        .icon_text = "F",
        .accent_color = "#525252",
        .version = 1,
        .inputs = {{"input_0", QCoreApplication::translate("WorkflowNodes", "Data In"), PortDirection::Input,
                    ConnectionType::Main}},
        .outputs = {{"output_main", QCoreApplication::translate("WorkflowNodes", "Main"), PortDirection::Output,
                     ConnectionType::Main}},
        .parameters =
            {
                {"chart_type", QCoreApplication::translate("WorkflowNodes", "Chart Type"), "select", "line",
                 {"line", "bar", "candlestick", "scatter", "pie", "heatmap"}, ""},
                {"title", QCoreApplication::translate("WorkflowNodes", "Title"), "string", "", {},
                 QCoreApplication::translate("WorkflowNodes", "Chart title")},
                {"width", QCoreApplication::translate("WorkflowNodes", "Width"), "number", 800, {},
                 QCoreApplication::translate("WorkflowNodes", "Pixels")},
                {"height", QCoreApplication::translate("WorkflowNodes", "Height"), "number", 600, {},
                 QCoreApplication::translate("WorkflowNodes", "Pixels")},
                {"path", QCoreApplication::translate("WorkflowNodes", "Output Path"), "string", "output/chart.png", {},
                 ""},
            },
        .execute = nullptr,
    });

    // ── Spreadsheet (local xlsx/csv + Google Sheets via Python) ───────
    registry.register_type({
        .type_id = "utility.google_sheets",
        .display_name = QCoreApplication::translate("WorkflowNodes", "Spreadsheet"),
        .category = QCoreApplication::translate("WorkflowNodes", "Utilities"),
        .description = QCoreApplication::translate(
            "WorkflowNodes", "Read/write local .xlsx/.csv or Google Sheets (public/private)"),
        .icon_text = "#",
        .accent_color = "#16a34a",
        .version = 3,
        .inputs = {{"input_0", QCoreApplication::translate("WorkflowNodes", "Data In"), PortDirection::Input,
                    ConnectionType::Main}},
        .outputs = {{"output_main", QCoreApplication::translate("WorkflowNodes", "Main"), PortDirection::Output,
                     ConnectionType::Main}},
        .parameters =
            {
                {"source", QCoreApplication::translate("WorkflowNodes", "Source"), "select", "local",
                 {"local", "google"}, ""},
                {"operation", QCoreApplication::translate("WorkflowNodes", "Operation"), "select", "read",
                 {"read", "write", "append", "clear"}, ""},
                {"file_path", QCoreApplication::translate("WorkflowNodes", "File Path"), "file_managed", "", {},
                 "xlsx,csv"},
                {"spreadsheet_id", QCoreApplication::translate("WorkflowNodes", "Spreadsheet ID"), "string", "", {},
                 QCoreApplication::translate("WorkflowNodes", "Google Sheet ID from URL (source=google)")},
                {"sheet_name", QCoreApplication::translate("WorkflowNodes", "Sheet Name"), "string", "Sheet1", {}, ""},
                {"range", QCoreApplication::translate("WorkflowNodes", "Range"), "string", "A1:Z1000", {},
                 QCoreApplication::translate("WorkflowNodes", "Cell range e.g. A1:D100")},
                {"credentials_path", QCoreApplication::translate("WorkflowNodes", "Credentials JSON"), "file_managed",
                 "", {}, "json"},
            },
        .execute =
            [](const QJsonObject& params, const QVector<QJsonValue>& inputs,
               std::function<void(bool, QJsonValue, QString)> cb) {
                // Build args for spreadsheet.py
                QJsonObject args;
                args["source"] = params.value("source").toString("local");
                args["operation"] = params.value("operation").toString("read");
                args["file_path"] = params.value("file_path").toString();
                args["spreadsheet_id"] = params.value("spreadsheet_id").toString();
                args["sheet_name"] = params.value("sheet_name").toString("Sheet1");
                args["range"] = params.value("range").toString("A1:Z1000");
                args["credentials_path"] = params.value("credentials_path").toString();

                // Attach input data for write/append operations only, and send the JSON on stdin:
                // on the command line a few hundred upstream rows passed Windows' 32,767-character
                // limit and the process never started (read and clear carried the data too).
                const QString operation = args.value("operation").toString();
                if (!inputs.isEmpty() && (operation == QLatin1String("write") || operation == QLatin1String("append")))
                    args["data"] = inputs[0];

                const QByteArray args_json = QJsonDocument(args).toJson(QJsonDocument::Compact);

                PythonRunner::instance().run(
                    "spreadsheet.py", {"--args", "-"},
                    [cb](const fincept::python::PythonResult& res) {
                        if (!res.success) {
                            cb(false, {},
                               res.error.isEmpty()
                                   ? QCoreApplication::translate("WorkflowNodes", "spreadsheet.py failed")
                                   : res.error);
                            return;
                        }
                        QString out = fincept::python::extract_json(res.output).trimmed();
                        auto doc = QJsonDocument::fromJson(out.toUtf8());
                        if (doc.isNull()) {
                            cb(false, {},
                               QCoreApplication::translate("WorkflowNodes", "Invalid JSON from spreadsheet.py: %1")
                                   .arg(res.output.left(200)));
                            return;
                        }
                        if (doc.isObject() && doc.object().contains("error")) {
                            cb(false, {}, doc.object().value("error").toString());
                            return;
                        }
                        cb(true, doc.isObject() ? QJsonValue(doc.object()) : QJsonValue(doc.array()), {});
                    },
                    {}, args_json);
            },
    });

    // ── Generic API Call ───────────────────────────────────────────
    registry.register_type({
        .type_id = "utility.api_call",
        .display_name = QCoreApplication::translate("WorkflowNodes", "API Call"),
        .category = QCoreApplication::translate("WorkflowNodes", "Utilities"),
        .description = QCoreApplication::translate("WorkflowNodes", "REST API call with authentication"),
        .icon_text = "#",
        .accent_color = "#808080",
        .version = 1,
        .inputs = {{"input_0", QCoreApplication::translate("WorkflowNodes", "Data In"), PortDirection::Input,
                    ConnectionType::Main}},
        .outputs = {{"output_main", QCoreApplication::translate("WorkflowNodes", "Main"), PortDirection::Output,
                     ConnectionType::Main}},
        .parameters =
            {
                {"url", QCoreApplication::translate("WorkflowNodes", "URL"), "string", "", {},
                 QCoreApplication::translate("WorkflowNodes", "Full API endpoint URL"), true},
                {"method", QCoreApplication::translate("WorkflowNodes", "Method"), "select", "GET",
                 {"GET", "POST", "PUT", "PATCH", "DELETE"}, ""},
                {"auth_type", QCoreApplication::translate("WorkflowNodes", "Auth Type"), "select", "none",
                 {"none", "bearer", "api_key", "basic", "oauth2"}, ""},
                {"auth_value", QCoreApplication::translate("WorkflowNodes", "Auth Value"), "string", "", {},
                 QCoreApplication::translate("WorkflowNodes", "Token / API key / username:password")},
                {"headers", QCoreApplication::translate("WorkflowNodes", "Headers"), "json", QJsonObject{}, {},
                 QCoreApplication::translate("WorkflowNodes", "Custom headers")},
                {"body", QCoreApplication::translate("WorkflowNodes", "Body"), "json", QJsonObject{}, {},
                 QCoreApplication::translate("WorkflowNodes", "Request body")},
                {"timeout_sec", QCoreApplication::translate("WorkflowNodes", "Timeout (sec)"), "number", 30, {}, ""},
                {"retry_count", QCoreApplication::translate("WorkflowNodes", "Retries"), "number", 0, {},
                 QCoreApplication::translate("WorkflowNodes", "Auto-retry on failure")},
            },
        .execute = nullptr,
    });
}

} // namespace fincept::workflow
