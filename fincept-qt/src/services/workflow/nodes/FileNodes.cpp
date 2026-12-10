#include "services/workflow/nodes/FileNodes.h"

#include "services/workflow/NodeRegistry.h"

#include <QCoreApplication>

namespace fincept::workflow {

// accent_color: node-category identity colours, written for the dark theme;
// the node editor draws them through ui::colors::legible().
void register_file_nodes(NodeRegistry& registry) {
    registry.register_type({
        .type_id = "file.operations",
        .display_name = QCoreApplication::translate("WorkflowNodes", "File Operations"),
        .category = QCoreApplication::translate("WorkflowNodes", "Files"),
        .description = QCoreApplication::translate("WorkflowNodes", "Read, write, or append to files"),
        .icon_text = "F",
        .accent_color = "#525252",
        .version = 1,
        .inputs = {{"input_0", QCoreApplication::translate("WorkflowNodes", "Data In"), PortDirection::Input,
                    ConnectionType::Main}},
        .outputs = {{"output_main", QCoreApplication::translate("WorkflowNodes", "Main"), PortDirection::Output,
                     ConnectionType::Main}},
        .parameters =
            {
                {"operation", QCoreApplication::translate("WorkflowNodes", "Operation"), "select", "read",
                 {"read", "write", "append", "delete", "exists"}, "", true},
                {"path", QCoreApplication::translate("WorkflowNodes", "File Path"), "string", "", {},
                 QCoreApplication::translate("WorkflowNodes", "Path to file"), true},
                {"encoding", QCoreApplication::translate("WorkflowNodes", "Encoding"), "select", "utf-8",
                 {"utf-8", "ascii", "latin-1"}, ""},
            },
        .execute = nullptr,
    });

    registry.register_type({
        .type_id = "file.binary",
        .display_name = QCoreApplication::translate("WorkflowNodes", "Binary File"),
        .category = QCoreApplication::translate("WorkflowNodes", "Files"),
        .description = QCoreApplication::translate("WorkflowNodes", "Read/write binary files"),
        .icon_text = "F",
        .accent_color = "#525252",
        .version = 1,
        .inputs = {{"input_0", QCoreApplication::translate("WorkflowNodes", "Data In"), PortDirection::Input,
                    ConnectionType::Main}},
        .outputs = {{"output_main", QCoreApplication::translate("WorkflowNodes", "Main"), PortDirection::Output,
                     ConnectionType::Main}},
        .parameters =
            {
                {"operation", QCoreApplication::translate("WorkflowNodes", "Operation"), "select", "read",
                 {"read", "write"}, ""},
                {"path", QCoreApplication::translate("WorkflowNodes", "File Path"), "string", "", {}, "", true},
            },
        .execute = nullptr,
    });

    registry.register_type({
        .type_id = "file.convert",
        .display_name = QCoreApplication::translate("WorkflowNodes", "Convert to File"),
        .category = QCoreApplication::translate("WorkflowNodes", "Files"),
        .description = QCoreApplication::translate("WorkflowNodes", "Convert data to a downloadable file format"),
        .icon_text = "F",
        .accent_color = "#525252",
        .version = 1,
        .inputs = {{"input_0", QCoreApplication::translate("WorkflowNodes", "Data In"), PortDirection::Input,
                    ConnectionType::Main}},
        .outputs = {{"output_main", QCoreApplication::translate("WorkflowNodes", "File"), PortDirection::Output,
                     ConnectionType::Main}},
        .parameters =
            {
                // Only JSON and CSV are written (the bridge refuses anything else); xlsx / xml /
                // pdf were offered here and always failed at run time.
                {"format", QCoreApplication::translate("WorkflowNodes", "Format"), "select", "json", {"json", "csv"},
                 ""},
                {"path", QCoreApplication::translate("WorkflowNodes", "Output Path"), "string", "", {}, "", true},
            },
        .execute = nullptr,
    });

    registry.register_type({
        .type_id = "file.compress",
        .display_name = QCoreApplication::translate("WorkflowNodes", "Compress (.qz)"),
        .category = QCoreApplication::translate("WorkflowNodes", "Files"),
        // The file written is Qt's qCompress container (<path>.qz), readable by this node's
        // Decompress only. The Format select (zip / gzip / tar.gz) was never read and is gone.
        .description = QCoreApplication::translate(
            "WorkflowNodes", "Compress a file to <path>.qz (Qt format) or decompress a .qz file"),
        .icon_text = "F",
        .accent_color = "#525252",
        .version = 1,
        .inputs = {{"input_0", QCoreApplication::translate("WorkflowNodes", "Data In"), PortDirection::Input,
                    ConnectionType::Main}},
        .outputs = {{"output_main", QCoreApplication::translate("WorkflowNodes", "Main"), PortDirection::Output,
                     ConnectionType::Main}},
        .parameters =
            {
                {"operation", QCoreApplication::translate("WorkflowNodes", "Operation"), "select", "compress",
                 {"compress", "decompress"}, ""},
                {"path", QCoreApplication::translate("WorkflowNodes", "File Path"), "string", "", {}, "", true},
            },
        .execute = nullptr,
    });
}

} // namespace fincept::workflow
