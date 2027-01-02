#include <Base/Compiler.h>
#include <Core/Math/MathUtility.h>
#include <World/Editor/EditorSpriteIds.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Environment/ReflectionCaptureComponent.generated.h>
#include <World/Environment/ReflectionSourceType.generated.h>
#include <World/Environment/SphereReflectionCaptureComponent.generated.h>
#include <World/Environment/SphereReflectionCaptureComponent.h>
#include <World/Primitives/ShapeComponent.h>
#include <World/Primitives/ShapeLineList.h>
#include <World/Primitives/SphereComponent.h>
#include <World/SceneComponent.generated.h>
#include <World/ComponentValueChecks.h>

// 구 반사 캡처 컴포넌트다(Docs/Design/EngineRuntime 27.6절, D5).
namespace rocks {

Result<void> SphereReflectionCaptureComponent::SetInfluenceRadius(float radius) noexcept {
    if (!math::IsFinite(radius)) {
        return component_checks::Invalid();
    }

    return AssignInfluenceRadius(radius);
}

void SphereReflectionCaptureComponent::AppendEditorSelectionLines(
    ShapeLineList& lines) const noexcept {
    // 영향 반지름은 scale을 따르지 않으므로 선에도 곱하지 않는다. UE는 미리보기 구를 자식으로 붙여
    // scale을 곱하지만, 그러면 실제 영향 범위와 어긋난다.
    const ShapeAxes axes = ShapeAxes::FromRotation(WorldQuaternion());
    lines.AddSphere(WorldLocation(), axes, InfluenceBoundingRadius(),
                    SphereComponent::DefaultSphereColor);
    lines.AddSphere(WorldLocation(), axes,
                    static_cast<double>(SphereComponent::DefaultSphereRadius), InnerShapeColor);
}

#if ROCKS_WITH_EDITOR_DATA
AssetId SphereReflectionCaptureComponent::EditorSprite() const noexcept {
    return editor_sprites::SphereReflectionCapture;
}
#endif

} // namespace rocks
