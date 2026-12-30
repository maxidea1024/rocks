#include <Renderer/LightShadowRule.h>

namespace rocks::render {

LightShadowRule ResolveLightShadowRule(const RenderLightDesc& light,
                                       const UnbuiltShadowSettings& settings,
                                       bool masksAvailable) noexcept {
    LightShadowRule rule;
    rule.distance = light.dynamicShadowDistance;
    rule.cascades = light.dynamicShadowCascades;
    // 직접광이 라이트맵에 모두 있으면 그림자도 거기에 있다.
    if (light.directLightingBaked) {
        return rule;
    }

    if (light.mobility == RenderLightMobility::Movable) {
        rule.isDynamic = light.castShadows;
        return rule;
    }

    const bool isDirectional = light.kind == RenderLightKind::Directional;
    // UE는 Static이 아닌 directional이면 castStaticShadows와 관계없이 CSM을 만든다.
    const bool hasCascades =
        isDirectional && light.mobility == RenderLightMobility::Stationary && light.castShadows;
    const auto useWholeScene = [&]() noexcept {
        rule.isDynamic = light.castStaticShadows || hasCascades;
        rule.distance = static_cast<double>(settings.distance);
        rule.cascades = settings.cascades;
    };
    const bool previews = settings.previewInGame || !light.inGameScene;
    if (!light.precomputedValid) {
        if (previews) {
            useWholeScene();
        } else if (!isDirectional) {
            // directional은 단 수가 0이다(UE DirectionalLightComponent.cpp:684–695). local은
            // 움직이는 물체의 그림자만 남는다.
            rule.isDynamic = light.castStaticShadows;
            rule.unbuiltCasters = UnbuiltCasterRule::SkipStatic;
        }

        return rule;
    }

    if (light.mobility == RenderLightMobility::Static) {
        return rule;
    }

    if (!previews) {
        rule.unbuiltCasters = UnbuiltCasterRule::SkipUnbaked;
    }

    if (light.castStaticShadows && light.shadowMapChannel >= 0) {
        if (!masksAvailable) {
            useWholeScene();
            return rule;
        }

        rule.usesMask = true;
        rule.isDynamic = light.castShadows;
        return rule;
    }

    // 채널을 받지 못한 광원이다. directional의 CSM은 광원의 거리를 그대로 쓴다.
    rule.isDynamic = isDirectional ? hasCascades : light.castStaticShadows;
    return rule;
}

RenderLightDesc ApplyLightShadowRule(const RenderLightDesc& light,
                                     const LightShadowRule& rule) noexcept {
    RenderLightDesc applied = light;
    applied.castShadows = rule.CastsShadows();
    applied.dynamicShadowDistance = rule.distance;
    applied.dynamicShadowCascades = rule.cascades;
    if (!rule.usesMask) {
        applied.shadowMapChannel = RenderNoShadowMapChannel;
    }

    return applied;
}

} // namespace rocks::render
