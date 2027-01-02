#include "ExtractJobName.h"

namespace rocks::bake_extract {

StringView ExtractJobName(ExtractJobKind kind) noexcept {
    switch (kind) {
    case ExtractJobKind::Setup:
        return "Setup";
    case ExtractJobKind::ListComponents:
        return "ListComponents";
    case ExtractJobKind::ReadComponent:
        return "ReadComponent";
    case ExtractJobKind::ReadSavedInstances:
        return "ReadSavedInstances";
    case ExtractJobKind::ReadMesh:
        return "ReadMesh";
    case ExtractJobKind::ReadBentMesh:
        return "ReadBentMesh";
    case ExtractJobKind::ReadTexture:
        return "ReadTexture";
    case ExtractJobKind::TranslateMaterial:
        return "TranslateMaterial";
    case ExtractJobKind::CheckMaterialTexture:
        return "CheckMaterialTexture";
    case ExtractJobKind::ReadSurfaceTexture:
        return "ReadSurfaceTexture";
    case ExtractJobKind::AssignAtlasGroups:
        return "AssignAtlasGroups";
    case ExtractJobKind::MakeEntityRef:
        return "MakeEntityRef";
    case ExtractJobKind::CheckCurrent:
        return "CheckCurrent";
    case ExtractJobKind::ClosePackages:
        return "ClosePackages";
    }

    return "Unknown";
}

} // namespace rocks::bake_extract
