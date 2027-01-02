#include <Base/Compiler.h>
#include <Core/Math/MathUtility.h>
#include <World/Editor/EditorSpriteIds.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Environment/BoxReflectionCaptureComponent.generated.h>
#include <World/Environment/BoxReflectionCaptureComponent.h>
#include <World/Environment/ReflectionCaptureComponent.generated.h>
#include <World/Environment/ReflectionSourceType.generated.h>
#include <World/Primitives/ShapeComponent.h>
#include <World/Primitives/ShapeLineList.h>
#include <World/SceneComponent.generated.h>
#include <World/ComponentValueChecks.h>

// 상자 반사 캡처 컴포넌트다(Docs/Design/EngineRuntime 27.6절, D5).
namespace rocks {

Result<void> BoxReflectionCaptureComponent::SetBoxTransitionDistance(float distance) noexcept {
    if (!math::IsFinite(distance)) {
        return component_checks::Invalid();
    }

    return AssignBoxTransitionDistance(distance);
}

double BoxReflectionCaptureComponent::InfluenceBoundingRadius() const noexcept {
    // UE GetInfluenceBoundingRadius(ReflectionCaptureComponent.cpp:1364): 상자 크기가 scale이다.
    return WorldScale3D().Length();
}

void BoxReflectionCaptureComponent::AppendEditorSelectionLines(
    ShapeLineList& lines) const noexcept {
    // 안쪽 상자의 반 크기다(UE :1354). 음수 scale도 크기로 본다. 크기가 0인 축은 나눌 수 없어
    // 0이다.
    const Vec3d size = WorldScale3D().GetAbs();
    const double transition = static_cast<double>(boxTransitionDistance_);
    const auto inner = [transition](double axis) noexcept {
        return axis > 0.0 ? math::Max(0.0, (axis - transition) / axis) : 0.0;
    };
    lines.AddBox(WorldMatrix(), Vec3d(1.0, 1.0, 1.0), ShapeComponent::DefaultShapeColor);
    lines.AddBox(WorldMatrix(), Vec3d(inner(size.x), inner(size.y), inner(size.z)),
                 InnerShapeColor);
}

#if ROCKS_WITH_EDITOR_DATA
AssetId BoxReflectionCaptureComponent::EditorSprite() const noexcept {
    return editor_sprites::BoxReflectionCapture;
}
#endif

} // namespace rocks
