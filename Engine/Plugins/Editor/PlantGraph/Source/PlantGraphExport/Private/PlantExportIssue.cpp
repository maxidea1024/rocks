#include <PlantGraphExport/PlantExportIssue.h>

namespace rocks::plant {

StringView PlantExportIssueMessage(PlantExportIssue issue) noexcept {
    switch (issue) {
    case PlantExportIssue::None:
        return {};
    case PlantExportIssue::InvalidPath:
        return "The folder or the name is not a valid asset path";
    case PlantExportIssue::WrongType:
        return "An asset of another type has this path";
    case PlantExportIssue::PathTaken:
        return "Another asset uses this path, or had it before it was moved";
    case PlantExportIssue::Imported:
        return "The asset was imported from a file, so the next reimport would undo the export";
    case PlantExportIssue::UnsavedEdits:
        return "The asset has unsaved edits; save or discard them first";
    case PlantExportIssue::NotOurs:
        return "The asset was not made by this plant graph";
    case PlantExportIssue::UsedByAnother:
        return "Another plant graph makes this mesh; give this one another name or folder";
    case PlantExportIssue::NotWritable:
        return "The asset cannot be written";
    case PlantExportIssue::NoFreeName:
        return "No free name was found";
    }

    return {};
}

} // namespace rocks::plant
