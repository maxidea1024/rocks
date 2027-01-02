#include <World/Primitives/PrimitiveComponent.h>
#include <World/World.h>
#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>
#include <WorldIntegration/Rendering/WantsRenderScenePrimitive.h>

namespace rocks {

bool WantsRenderScenePrimitive(const PrimitiveComponent& component) noexcept {
    // 숨은 컴포넌트는 장면에 넣지 않는다 — 숨은 그림자 caster(castHiddenShadow)는 그림자만 그리게
    // 넣는다(UE ShouldComponentAddToScene, Renderer 26.7절). 숨어도 간접 조명에 기여하는 컴포넌트는
    // 아무것도 그리지 않게 넣어 거리장 장면만 채운다(Renderer 37.5b절).
    const bool hiddenCaster =
        component.CastsHiddenShadow() && component.CastsShadow() && component.CastsDynamicShadow();
    const bool hiddenContributor = component.AffectsIndirectLightingWhileHidden() &&
                                   component.AffectsDynamicIndirectLighting();
    // 대기 중인 것은 숨으면 그림자도 간접 조명도 없다(Hlod 6.3절).
    const bool hiddenUse = !component.IsRenderStandby() && (hiddenCaster || hiddenContributor);
    if (!component.IsVisible() && !hiddenUse) {
        return false;
    }

    // 연결이 나중에 붙으면 장면이 모든 Render 상태를 다시 만들게 한다.
    const auto* scene = component.GetWorld().GetSubsystem<RenderSceneSubsystem>();
    return scene != nullptr && scene->Connection() != nullptr;
}

} // namespace rocks
