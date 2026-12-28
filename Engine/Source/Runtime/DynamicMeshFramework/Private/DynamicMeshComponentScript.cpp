// 편집 메시 컴포넌트의 Sparks 함수다(Docs/Design/DynamicMesh 6.6절).
#include <Base/NumericLimits.h>
#include <Core/Math/Color.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>

#include <DynamicMesh/MeshPrimitives.h>
#include <DynamicMeshFramework/DynamicMeshComponent.generated.h>
#include <DynamicMeshFramework/DynamicMeshComponent.h>

namespace rocks {

Result<void> DynamicMeshComponent::ResetMesh() noexcept {
    return EditMesh([](DynamicMesh& mesh) noexcept {
        // 다 만든 뒤에 바꿔 넣어, 실패하면 메시가 그대로다.
        DynamicMesh empty(mesh.GetAllocator());
        auto enabled = EnableStandardLayers(empty);
        if (enabled) {
            mesh = Move(empty);
        }

        return enabled;
    });
}

Result<void> DynamicMeshComponent::ResetMeshToCube() noexcept {
    return EditMesh([](DynamicMesh& mesh) noexcept { return BuildCubeMesh(mesh); });
}

bool DynamicMeshComponent::IsMeshEmpty() const noexcept {
    return GetMesh().TriangleCount() == 0;
}

int32 DynamicMeshComponent::MeshTriangleCount() const noexcept {
    return static_cast<int32>(
        math::Min(GetMesh().TriangleCount(), static_cast<uint32>(NumericLimits<int32>::Max())));
}

Result<void> DynamicMeshComponent::ScriptConfigureMaterials(
    const Array<SoftObjectRef<MaterialBase>>& materials) noexcept {
    return ConfigureMaterials(materials.View());
}

void DynamicMeshComponent::ScriptSetOverrideRenderMaterial(
    const SoftObjectRef<MaterialBase>& material) noexcept {
    SetOverrideRenderMaterial(material.asset);
}

LinearColor DynamicMeshComponent::ScriptConstantColor() const noexcept {
    return constantColor_.ReinterpretAsLinear();
}

void DynamicMeshComponent::ScriptSetConstantColor(const LinearColor& color) noexcept {
    SetConstantColor(color.QuantizeRound());
}

void DynamicMeshComponent::ScriptSetSecondaryRenderMaterial(
    const SoftObjectRef<MaterialBase>& material) noexcept {
    SetSecondaryRenderMaterial(material.asset);
}

} // namespace rocks
