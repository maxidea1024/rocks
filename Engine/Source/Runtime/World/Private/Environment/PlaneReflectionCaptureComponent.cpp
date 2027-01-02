#include <Base/Compiler.h>
#include <Core/Math/MathUtility.h>
#include <World/Editor/EditorSpriteIds.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Environment/PlaneReflectionCaptureComponent.generated.h>
#include <World/Environment/PlaneReflectionCaptureComponent.h>
#include <World/Environment/ReflectionCaptureComponent.generated.h>
#include <World/Environment/ReflectionSourceType.generated.h>
#include <World/Primitives/ShapeComponent.h>
#include <World/Primitives/ShapeLineList.h>
#include <World/Primitives/SphereComponent.h>
#include <World/SceneComponent.generated.h>
#include <World/ComponentValueChecks.h>

// 평면 반사 캡처 컴포넌트다(Docs/Design/EngineRuntime 27.6절, D5).
namespace rocks {

Result<void> PlaneReflectionCaptureComponent::SetInfluenceRadiusScale(float scale) noexcept {
    if (!math::IsFinite(scale)) {
        return component_checks::Invalid();
    }

    return AssignInfluenceRadiusScale(scale);
}

double PlaneReflectionCaptureComponent::InfluenceBoundingRadius() const noexcept {
    // UE :1398 — |(scale.y, scale.z)| × 배율.
    const Vec3d scale = WorldScale3D();
    return math::Sqrt(scale.y * scale.y + scale.z * scale.z) *
           static_cast<double>(influenceRadiusScale_);
}

#if ROCKS_WITH_EDITOR_DATA
void PlaneReflectionCaptureComponent::AppendEditorSelectionLines(
    ShapeLineList& lines) const noexcept {
    lines.AddSphere(WorldLocation(), ShapeAxes::FromRotation(WorldQuaternion()),
                    InfluenceBoundingRadius(), SphereComponent::DefaultSphereColor);
    lines.AddBox(WorldMatrix(), Vec3d(1.0, 1.0, 1.0), InnerShapeColor);
}

AssetId PlaneReflectionCaptureComponent::EditorSprite() const noexcept {
    return editor_sprites::PlaneReflectionCapture;
}
#endif

} // namespace rocks
