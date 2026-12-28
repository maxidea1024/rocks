// 편집 메시 컴포넌트의 그리기다(Docs/Design/DynamicMesh 6.4절).
#include "DynamicMeshDrawing.h"
#include "DynamicMeshLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <DynamicMeshFramework/DynamicMeshComponent.generated.h>
#include <DynamicMeshFramework/DynamicMeshComponent.h>
#include <Material/EngineMaterialIds.h>
#include <World/World.h>

namespace rocks {
namespace {

// UE UBaseDynamicMeshComponent의 WireframeColor다(선형).
constexpr LinearColor DynamicWireframeColor{0.0f, 0.5f, 1.0f, 1.0f};

} // namespace

SharedPtr<SceneMesh> DynamicMeshComponent::RuntimeMesh() const noexcept {
    return drawing_ ? drawing_->Mesh() : nullptr;
}

Color DynamicMeshComponent::WireframeColorForSceneProxy() const noexcept {
    return DynamicWireframeColor.ToSRGB();
}

SceneMaterialRef DynamicMeshComponent::SectionMaterial(uint32 section) const noexcept {
    if (colorOverride_ != DynamicMeshColorMode::None) {
        return EngineVertexColorMaterialId;
    }

    if (!drawing_ || section >= drawing_->Sections().Size()) {
        return {};
    }

    const detail::DynamicMeshDrawSection& drawn = drawing_->Sections()[section];
    if (drawn.isSecondary && !secondaryRenderMaterial_.IsNull()) {
        return secondaryRenderMaterial_;
    }

    return overrideRenderMaterial_.IsNull() ? RenderMaterial(drawn.material)
                                            : SceneMaterialRef(overrideRenderMaterial_);
}

bool DynamicMeshComponent::WantsSystemState(SystemStateKind kind) const noexcept {
    return kind == SystemStateKind::Render || RuntimeCollisionMeshComponent::WantsSystemState(kind);
}

Result<void> DynamicMeshComponent::CreateSystemState(SystemStateKind kind) noexcept {
    return kind == SystemStateKind::Render ? CreateRenderState()
                                           : RuntimeCollisionMeshComponent::CreateSystemState(kind);
}

void DynamicMeshComponent::DestroySystemState(SystemStateKind kind) noexcept {
    if (kind == SystemStateKind::Render) {
        DestroyRenderPrimitive();
    } else {
        RuntimeCollisionMeshComponent::DestroySystemState(kind);
    }
}

Result<void> DynamicMeshComponent::CreateRenderState() noexcept {
    if (!WantsRenderPrimitive()) {
        // 장면이 없거나 숨었다. 다시 그릴 때 지금 값으로 만든다.
        drawing_.Reset();
    } else if (!drawing_ || drawStale_) {
        BuildDrawing();
    }

    return CreateRenderPrimitive(drawing_ && drawing_->Mesh());
}

void DynamicMeshComponent::BuildDrawing() noexcept {
    drawStale_ = false;
    if (auto refreshed = RefreshDrawMesh(); refreshed) {
        drawFailed_ = false;
        ShowSecondarySections();
        return;
    } else if (!drawFailed_) {
        drawFailed_ = true;
        LogContextScope context("World", GetWorld().Name());
        Log::Error(LogDynamicMesh,
                   "Dynamic mesh component #{Slot} is not drawn: its render mesh could not be "
                   "built ({Error}). Changing its mesh tries again",
                   Handle().slot, ErrorCodeName(refreshed.Error()));
    }
}

Result<void> DynamicMeshComponent::RefreshDrawMesh() noexcept {
    if (!drawing_) {
        Allocator& allocator = blocks_.GetAllocator();
        auto made = UniquePtr<detail::DynamicMeshDrawing>::TryMake(allocator, allocator);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        drawing_ = Move(made.Value());
    }

    SyncDrawOptions();
    const DynamicMesh& mesh = GetMesh();
    if (meshStale_) {
        // 읽을 메모리가 없었다. 빈 메시로 그려 끝난 것으로 치지 않는다.
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    preparingDrawing_ = true;
    const auto refreshed = drawing_->Refresh(mesh, drawOptions_);
    preparingDrawing_ = false;
    return refreshed ? Result<void>::Success() : Result<void>::Failure(refreshed.Error());
}

void DynamicMeshComponent::RebuildDrawing() noexcept {
    // 새 메시를 만들 때까지 앞 메시를 둔다. 장면이 둘을 한 번에 바꾼다.
    drawStale_ = true;
    MarkRenderStateDirtyIfPresent();
}

void DynamicMeshComponent::UpdateDrawing() noexcept {
    if (drawFailed_) {
        RebuildDrawing();
        return;
    }

    // 그리지 않거나 다시 만들기로 했으면 그때 지금 값을 읽는다.
    if (!drawing_ || drawStale_) {
        return;
    }

    SyncDrawOptions();
    const DynamicMesh& mesh = GetMesh();
    preparingDrawing_ = true;
    const auto updated = drawing_->TryUpdate(mesh, drawOptions_);
    preparingDrawing_ = false;
    // 실패했으면 통째로 만들어 본다. 그것도 안 되면 그때 알린다.
    if (!updated || !updated.Value()) {
        RebuildDrawing();
    }
}

void DynamicMeshComponent::SyncDrawOptions() noexcept {
    drawOptions_.tangents = tangents_;
    drawOptions_.colorMode = colorOverride_;
    drawOptions_.colorSpace = vertexColorSpace_;
    drawOptions_.constantColor = constantColor_;
    drawOptions_.flatShading = flatShading_;
}

void DynamicMeshComponent::ShowSecondarySections() noexcept {
    if (!drawing_ || !drawing_->Mesh()) {
        return;
    }

    const Span<const detail::DynamicMeshDrawSection> sections = drawing_->Sections();
    for (usize index = 0; index < sections.Size(); ++index) {
        // 번호가 구간 수 안이므로 실패하지 않는다.
        (void)drawing_->Mesh()->SetSectionVisible(
            static_cast<uint32>(index), !sections[index].isSecondary || secondaryVisible_);
    }
}

void DynamicMeshComponent::SetTangents(DynamicMeshTangentMode mode) noexcept {
    ChangeField(&DynamicMeshComponent::AssignTangents, mode);
}

void DynamicMeshComponent::SetFlatShading(bool enabled) noexcept {
    ChangeField(&DynamicMeshComponent::AssignFlatShading, enabled);
}

void DynamicMeshComponent::SetTwoSided(bool enabled) noexcept {
    ChangeField(&DynamicMeshComponent::AssignTwoSided, enabled);
}

void DynamicMeshComponent::OnTwoSidedAssigned() noexcept {
    // 정점은 그대로이고 장면이 컬링만 바꾼다.
    MarkRenderStateDirtyIfPresent();
}

void DynamicMeshComponent::SetColorOverride(DynamicMeshColorMode mode) noexcept {
    ChangeField(&DynamicMeshComponent::AssignColorOverride, mode);
}

void DynamicMeshComponent::SetConstantColor(Color color) noexcept {
    ChangeField(&DynamicMeshComponent::AssignConstantColor, color);
}

void DynamicMeshComponent::SetVertexColorSpace(DynamicMeshVertexColorSpace space) noexcept {
    ChangeField(&DynamicMeshComponent::AssignVertexColorSpace, space);
}

void DynamicMeshComponent::SetRenderMaterialValue(AssetId& target, AssetId material) noexcept {
    if (target != material) {
        target = material;
        MarkRenderStateDirtyIfPresent();
    }
}

void DynamicMeshComponent::SetOverrideRenderMaterial(AssetId material) noexcept {
    SetRenderMaterialValue(overrideRenderMaterial_, material);
}

void DynamicMeshComponent::SetSecondaryRenderMaterial(AssetId material) noexcept {
    SetRenderMaterialValue(secondaryRenderMaterial_, material);
}

bool DynamicMeshComponent::CanChangeDrawFunctions() const noexcept {
    if (preparingDrawing_) {
        Log::Error(LogDynamicMesh,
                   "Dynamic mesh component #{Slot} ignored a change of its drawing functions: one "
                   "of them made it while it was running",
                   Handle().slot);
    }

    return !preparingDrawing_;
}

void DynamicMeshComponent::SetSecondaryTriangles(TriangleFilter&& filter) noexcept {
    if (!CanChangeDrawFunctions()) {
        return;
    }

    drawOptions_.isSecondary = Move(filter);
    UpdateDrawing();
}

void DynamicMeshComponent::SetSecondaryVisible(bool visible) noexcept {
    if (secondaryVisible_ != visible) {
        secondaryVisible_ = visible;
        ShowSecondarySections();
    }
}

void DynamicMeshComponent::SetTriangleColors(TriangleColor&& color) noexcept {
    if (!CanChangeDrawFunctions()) {
        return;
    }

    drawOptions_.triangleColor = Move(color);
    UpdateDrawing();
}

void DynamicMeshComponent::SetVertexColorRemap(VertexColorRemap&& remap) noexcept {
    if (!CanChangeDrawFunctions()) {
        return;
    }

    drawOptions_.remapColor = Move(remap);
    UpdateDrawing();
}

void DynamicMeshComponent::RefreshDrawing() noexcept {
    if (CanChangeDrawFunctions()) {
        UpdateDrawing();
    }
}

} // namespace rocks
