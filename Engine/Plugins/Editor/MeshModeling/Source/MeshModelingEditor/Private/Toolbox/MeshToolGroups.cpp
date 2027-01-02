#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MeshToolGroups.h"

#include <Localization/Loc.h>
#include <MeshModelingTools/MeshToolRegistry.h>

namespace rocks::editor {

namespace {

struct KnownGroup {
    StringView id;
    TextLiteral name;
    TextLiteral toolTip;
    ui::VectorImageKey icon;
};

// UE 5.8의 차례, 이름, 도움말이다(ModelingToolsManagerActions.cpp 278–289행).
constexpr KnownGroup KnownGroups[] = {
    {"Skin", Loc("MeshTools.Group.Skin", "Skin"),
     Loc("MeshTools.Group.Skin.ToolTip", "Edit Skin Weights"),
     ui::VectorImageKey::FromPath("MeshModeling/GroupSkin")},
    {"Deform", Loc("MeshTools.Group.Deform", "Deform"),
     Loc("MeshTools.Group.Deform.ToolTip", "Deformations"),
     ui::VectorImageKey::FromPath("MeshModeling/GroupDeform")},
    {"Model", Loc("MeshTools.Group.Model", "Model"),
     Loc("MeshTools.Group.Model.ToolTip", "Shape Modeling"),
     ui::VectorImageKey::FromPath("MeshModeling/GroupModel")},
    {"Mesh", Loc("MeshTools.Group.Mesh", "Mesh"),
     Loc("MeshTools.Group.Mesh.ToolTip", "Mesh Processing"),
     ui::VectorImageKey::FromPath("MeshModeling/GroupMesh")},
    {"Bake", Loc("MeshTools.Group.Bake", "Bake"),
     Loc("MeshTools.Group.Bake.ToolTip", "Bake Textures & Colors"),
     ui::VectorImageKey::FromPath("MeshModeling/GroupBake")},
    {"Misc", Loc("MeshTools.Group.Misc", "Misc"),
     Loc("MeshTools.Group.Misc.ToolTip", "Additional Utility Tools"),
     ui::VectorImageKey::FromPath("MeshModeling/GroupMisc")},
};

Result<void> AddOnce(Array<StringView>& groups, StringView group) noexcept {
    for (const StringView added : groups) {
        if (added == group) {
            return Result<void>::Success();
        }
    }

    return groups.TryPushBack(group);
}

} // namespace

Result<void> CollectMeshToolGroups(const MeshToolRegistry& registry,
                                   Array<StringView>& groups) noexcept {
    groups.Clear();
    Result<void> added = Result<void>::Success();
    for (const KnownGroup& known : KnownGroups) {
        for (usize index = 0; added && index < registry.Count(); ++index) {
            if (registry.At(index).group == known.id) {
                added = AddOnce(groups, known.id);
            }
        }
    }

    for (usize index = 0; added && index < registry.Count(); ++index) {
        added = AddOnce(groups, registry.At(index).group);
    }

    if (!added) {
        groups.Clear();
    }

    return added;
}

MeshToolGroupLook LookOfMeshToolGroup(StringView group) noexcept {
    for (const KnownGroup& known : KnownGroups) {
        if (known.id == group) {
            return {.name = Text(known.name), .toolTip = Text(known.toolTip), .icon = known.icon};
        }
    }

    return {.name = Text::FromValue(group),
            .icon = ui::VectorImageKey::FromPath("MeshModeling/GroupMisc")};
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
