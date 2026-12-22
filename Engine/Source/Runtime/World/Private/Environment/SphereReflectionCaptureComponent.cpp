#include <Base/Compiler.h>
#include <Core/Math/MathUtility.h>
#include <World/Editor/EditorSpriteIds.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Environment/ReflectionCaptureComponent.generated.h>
#include <World/Environment/ReflectionSourceType.generated.h>
#include <World/Environment/SphereReflectionCaptureComponent.generated.h>
#include <World/Environment/SphereReflectionCaptureComponent.h>
#include <World/SceneComponent.generated.h>
#include <World/ComponentValueChecks.h>

// 구 반사 캡처 컴포넌트다(Docs/Design/EngineRuntime 27.6절, D5).
namespace rocks {

Result<void> SphereReflectionCaptureComponent::SetInfluenceRadius(float radius) noexcept {
    if (!math::IsFinite(radius)) {
        return component_checks::Invalid();
    }

    influenceRadius_ = radius;
    MarkRenderStateDirtyIfPresent();
    return Result<void>::Success();
}

#if ROCKS_WITH_EDITOR_DATA
AssetId SphereReflectionCaptureComponent::EditorSprite() const noexcept {
    return editor_sprites::SphereReflectionCapture;
}
#endif

} // namespace rocks
