#include <PlantGraphExport/PlantLeafIssue.h>

namespace rocks::plant {

StringView PlantLeafIssueMessage(PlantLeafIssue issue) noexcept {
    switch (issue) {
    case PlantLeafIssue::None:
        break;
    case PlantLeafIssue::Unreadable:
        return "the mesh cannot be opened";
    case PlantLeafIssue::ContainsTarget:
        return "the mesh contains the mesh that is being exported";
    case PlantLeafIssue::NestedTooDeeply:
        return "the assemblies of the mesh are nested too deeply";
    case PlantLeafIssue::AssemblyCannotExpand:
        return "the mesh is an assembly; turn on Create Assembly to use it";
    case PlantLeafIssue::DisplacedCannotExpand:
        return "the mesh uses displacement; turn on Create Assembly to use it";
    }

    return "";
}

} // namespace rocks::plant
