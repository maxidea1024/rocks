#include "../MeshModelingToolsLog.h"
#include "BindSkinOperation.h"
#include "BindSkinTool.h"

#include <Animation/BoneHierarchy.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/Color.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <DynamicMesh/DynamicMesh.h>
#include <Localization/Loc.h>
#include <MeshModelingTools/MeshToolContext.h>
#include <MeshModelingTools/Tools/BindSkinToolSettings.generated.h>
#include <MeshModelingTools/Tools/BindSkinToolSettings.h>

namespace rocks::editor {

namespace bind_skin_tool_file {

constexpr TextLiteral StartText =
    Loc("MeshTool.BindSkin.Notice", "Creates a rigid binding for the skin weights.");
constexpr TextLiteral TooManyCellsText =
    Loc("MeshTool.BindSkin.TooManyCells",
        "The mesh has too many cells at this voxel resolution. Lower Voxel Resolution.");

// 0의 색상이다(보라). 1은 0도(빨강)다.
constexpr float ZeroWeightHue = 285.0f;
constexpr float WeightColorValue = 0.85f;

LinearColor WeightColor(double weight) noexcept {
    return LinearColor(static_cast<float>(1.0 - weight) * ZeroWeightHue, 1.0f, WeightColorValue)
        .HSVToLinearRGB();
}

MeshBindSettings BindSettings(const BindSkinToolSettings& settings) noexcept {
    return {.type = settings.type == BindSkinToolType::GeodesicVoxel ? MeshBindType::GeodesicVoxel
                                                                     : MeshBindType::DirectDistance,
            .stiffness = settings.stiffness,
            .maxInfluences = static_cast<uint32>(settings.maxInfluences),
            .voxelResolution = static_cast<uint32>(settings.voxelResolution)};
}

Result<BindSkinToolSettings*> ReadSettings(MeshToolContext& context) noexcept {
    auto borrowed = context.ReadSettings<BindSkinToolSettings>();
    return borrowed ? borrowed.Value().Get()
                    : Result<BindSkinToolSettings*>::Failure(borrowed.Error());
}

} // namespace bind_skin_tool_file

using namespace bind_skin_tool_file;

Result<void> BindSkinTool::Start(MeshToolContext& context) noexcept {
    context_ = &context;
    auto settings = ReadSettings(context);
    if (!settings) {
        return Result<void>::Failure(settings.Error());
    }

    // 지난번 값이 채워져 있다. 확인은 켤 때마다 새로 받는다.
    settings.Value()->confirmed = false;
    if (auto started = MeshOperationTool::Start(context); !started) {
        return started;
    }

    // 계산이 끝날 때까지는 원래 가중치다.
    ShowWeights();
    return Result<void>::Success();
}

bool BindSkinTool::CanAccept() const noexcept {
    return confirmed_ && MeshOperationTool::CanAccept();
}

void BindSkinTool::OnSettingsChanged() noexcept {
    auto settings = ReadSettings(*context_);
    if (settings) {
        confirmed_ = settings.Value()->confirmed;
        if (BindSettings(*settings.Value()) == requested_) {
            context_->RequestUpdate();
            return;
        }
    }

    MeshOperationTool::OnSettingsChanged();
}

void BindSkinTool::OnCurrentBoneChanged() noexcept {
    ShowWeights();
}

Result<UniquePtr<MeshOperation>> BindSkinTool::MakeOperation(MeshToolContext& context) noexcept {
    using Made = Result<UniquePtr<MeshOperation>>;
    auto settings = ReadSettings(context);
    if (!settings) {
        return Made::Failure(settings.Error());
    }

    requested_ = BindSettings(*settings.Value());
    Allocator& allocator = context.GetAllocator();
    Array<MeshBindBone> bones(allocator);
    if (auto collected = CollectBones(bones); !collected) {
        return Made::Failure(collected.Error());
    }

    auto made = UniquePtr<BindSkinOperation>::TryMake(allocator, Move(bones), requested_);
    return made ? Made::Success(UniquePtr<MeshOperation>(Move(made.Value())))
                : Made::Failure(made.Error());
}

Text BindSkinTool::Notice() const noexcept {
    return Text(StartText);
}

Text BindSkinTool::FailureNotice(ErrorCode error) const noexcept {
    return error == ErrorCode::CapacityExceeded ? Text(TooManyCellsText)
                                                : MeshOperationTool::FailureNotice(error);
}

void BindSkinTool::OnShownMeshChanged() noexcept {
    ShowWeights();
}

Result<void> BindSkinTool::CollectBones(Array<MeshBindBone>& bones) const noexcept {
    const BoneHierarchy* const hierarchy = context_->Bones();
    if (hierarchy == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const usize count = hierarchy->bones.Size();
    Array<Transform3d> places(bones.GetAllocator());
    if (auto sized = places.TryResize(count); !sized) {
        return sized;
    }

    if (auto sized = bones.TryResize(count); !sized) {
        return sized;
    }

    for (usize bone = 0; bone < count; ++bone) {
        // 부모의 번호가 늘 작다(ValidateBoneHierarchy).
        const int32 parent = hierarchy->bones[bone].parentIndex;
        const Transform3d local = hierarchy->referencePose[bone].ToTransform3d();
        places[bone] =
            parent < 0
                ? local
                : Transform3d::MultiplyDiscardShear(local, places[static_cast<usize>(parent)]);
        bones[bone] = {.position = places[bone].translation, .parent = parent};
    }

    return Result<void>::Success();
}

void BindSkinTool::ShowWeights() noexcept {
    const DynamicMesh& mesh = ShownMesh();
    const Optional<uint32> bone = context_->CurrentBone();
    const MeshSkinLayer* const layer =
        mesh.Attributes().SkinLayer(mesh.Attributes().FindSkinLayer({}));
    Array<LinearColor> colors(context_->GetAllocator());
    auto shown = colors.TryResize(mesh.VertexIdLimit());
    if (shown) {
        const LinearColor none = WeightColor(0.0);
        for (LinearColor& color : colors) {
            color = none;
        }

        for (const uint32 vertex : mesh.Vertices()) {
            if (bone && layer != nullptr) {
                colors[vertex] =
                    WeightColor(static_cast<double>(layer->Get(vertex).WeightOf(*bone)) /
                                MeshBoneWeights::Total);
            }
        }

        shown = context_->ShowVertexColors(colors.View());
    }

    if (!shown) {
        Log::Warning(LogMeshModeling, "The skin weights could not be drawn: {Error}",
                     ErrorCodeName(shown.Error()));
    }
}

} // namespace rocks::editor
