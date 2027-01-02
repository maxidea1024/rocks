#include "BindSkinTool.h"
#include "EditSkinWeightsTool.h"
#include "OffsetTool.h"
#include "SmoothTool.h"

#include <Animation/BoneHierarchy.h>
#include <Core/Delegate.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <MeshModelingTools/MeshToolDesc.h>
#include <MeshModelingTools/MeshToolHost.h>
#include <MeshModelingTools/MeshToolRegistry.h>
#include <MeshModelingTools/Tools/BindSkinToolSettings.generated.h>
#include <MeshModelingTools/Tools/BindSkinToolSettings.h>
#include <MeshModelingTools/Tools/EditSkinWeightsToolSettings.generated.h>
#include <MeshModelingTools/Tools/EditSkinWeightsToolSettings.h>
#include <MeshModelingTools/Tools/OffsetToolSettings.generated.h>
#include <MeshModelingTools/Tools/OffsetToolSettings.h>
#include <MeshModelingTools/Tools/SmoothToolSettings.generated.h>
#include <MeshModelingTools/Tools/SmoothToolSettings.h>
#include <MeshModelingTools/Tools/StandardMeshTools.h>

namespace rocks::editor {

namespace standard_mesh_tools_file {

using MakeTool = Delegate<Result<UniquePtr<MeshTool>>(Allocator&)>;

constexpr StringView SkinGroup = "Skin";
constexpr StringView DeformGroup = "Deform";

// 묶음 안의 차례다(UE SkeletalMeshModelingToolsEditorModeToolkit.cpp).
constexpr int32 BindSkinOrder = 200;
constexpr int32 EditSkinWeightsOrder = 300;
constexpr int32 SmoothOrder = 100;
constexpr int32 OffsetOrder = 200;

template <class Tool>
Result<UniquePtr<MeshTool>> Make(Allocator& allocator) noexcept {
    auto made = UniquePtr<Tool>::TryMake(allocator, allocator);
    return made ? Result<UniquePtr<MeshTool>>::Success(UniquePtr<MeshTool>(Move(made.Value())))
                : Result<UniquePtr<MeshTool>>::Failure(made.Error());
}

bool HasBones(const MeshToolHost& host) noexcept {
    const BoneHierarchy* const bones = host.Bones();
    return bones != nullptr && !bones->bones.IsEmpty();
}

} // namespace standard_mesh_tools_file

using namespace standard_mesh_tools_file;

Result<void> StandardMeshTools::Register(MeshToolRegistry& registry,
                                         const ModuleLease& lease) noexcept {
    if (smooth_.IsActive()) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto smooth = registry.Register(
        {.id = "Smooth",
         .displayName = Text(Loc("MeshTool.Smooth.Name", "Smooth")),
         .toolTip = Text(Loc("MeshTool.Smooth.ToolTip", "Smooth the surface of the mesh.")),
         .icon = ui::VectorImageKey::FromPath("MeshModeling/Smooth"),
         .group = DeformGroup,
         .order = SmoothOrder,
         .settings = TypeIdOf<SmoothToolSettings>(),
         .make = MakeTool::CreateStatic(&Make<SmoothTool>),
         .lease = lease});
    if (!smooth) {
        return Result<void>::Failure(smooth.Error());
    }

    auto offset =
        registry.Register({.id = "Offset",
                           .displayName = Text(Loc("MeshTool.Offset.Name", "Offset")),
                           .toolTip = Text(Loc("MeshTool.Offset.ToolTip",
                                               "Move the surface of the mesh along its normals.")),
                           .icon = ui::VectorImageKey::FromPath("MeshModeling/Offset"),
                           .group = DeformGroup,
                           .order = OffsetOrder,
                           .settings = TypeIdOf<OffsetToolSettings>(),
                           .make = MakeTool::CreateStatic(&Make<OffsetTool>),
                           .lease = lease});
    if (!offset) {
        return Result<void>::Failure(offset.Error());
    }

    auto bindSkin = registry.Register(
        {.id = "BindSkin",
         .displayName = Text(Loc("MeshTool.BindSkin.Name", "Bind Skin")),
         .toolTip = Text(Loc("MeshTool.BindSkin.ToolTip",
                             "Create default weights by binding the skin to bones.")),
         .icon = ui::VectorImageKey::FromPath("MeshModeling/BindSkin"),
         .group = SkinGroup,
         .order = BindSkinOrder,
         .settings = TypeIdOf<BindSkinToolSettings>(),
         .canStart = Delegate<bool(const MeshToolHost&)>::CreateStatic(&HasBones),
         .make = MakeTool::CreateStatic(&Make<BindSkinTool>),
         .lease = lease});
    if (!bindSkin) {
        return Result<void>::Failure(bindSkin.Error());
    }

    auto editSkinWeights = registry.Register(
        {.id = "EditSkinWeights",
         .displayName = Text(Loc("MeshTool.EditSkinWeights.Name", "Edit Skin Weights")),
         .toolTip =
             Text(Loc("MeshTool.EditSkinWeights.ToolTip", "Tune the per-vertex skin weights.")),
         .icon = ui::VectorImageKey::FromPath("MeshModeling/EditSkinWeights"),
         .group = SkinGroup,
         .order = EditSkinWeightsOrder,
         .settings = TypeIdOf<EditSkinWeightsToolSettings>(),
         .canStart = Delegate<bool(const MeshToolHost&)>::CreateStatic(&HasBones),
         .make = MakeTool::CreateStatic(&Make<EditSkinWeightsTool>),
         .lease = lease});
    if (!editSkinWeights) {
        return Result<void>::Failure(editSkinWeights.Error());
    }

    smooth_ = Move(smooth.Value());
    offset_ = Move(offset.Value());
    bindSkin_ = Move(bindSkin.Value());
    editSkinWeights_ = Move(editSkinWeights.Value());
    return Result<void>::Success();
}

void StandardMeshTools::Release() noexcept {
    editSkinWeights_.Reset();
    bindSkin_.Reset();
    offset_.Reset();
    smooth_.Reset();
}

} // namespace rocks::editor
