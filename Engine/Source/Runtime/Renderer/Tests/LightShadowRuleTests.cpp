#include <Base/InitializerList.h>
#include <Renderer/LayeredSurfaceTargets.h>
#include <Renderer/LightGrid.h>
#include <Renderer/LightShadowRule.h>
#include <Renderer/StaticShadowCaps.h>
#include <RendererShaders/RendererShaderTypes.h>
#include <TestSupport/Test.h>

// 정적 광원의 그림자 규칙 시험이다(Docs/Design/Renderer 30.6.6절 표).
namespace light_shadow_rule_tests_file {

using namespace rocks;
using render::LightShadowRule;
using render::RenderLightDesc;
using render::RenderLightKind;
using render::RenderLightMobility;
using render::ResolveLightShadowRule;
using render::UnbuiltCasterRule;
using render::UnbuiltShadowSettings;

namespace {

constexpr double LightDistance = 1234.0;
constexpr uint32 LightCascades = 3;

// 동적·정적 그림자를 모두 드리우는 광원이다.
RenderLightDesc MakeLight(RenderLightKind kind, RenderLightMobility mobility) noexcept {
    RenderLightDesc light;
    light.kind = kind;
    light.mobility = mobility;
    light.castShadows = true;
    light.castStaticShadows = true;
    light.dynamicShadowDistance = LightDistance;
    light.dynamicShadowCascades = LightCascades;
    return light;
}

bool UsesOwnDistance(const LightShadowRule& rule) noexcept {
    return rule.distance == LightDistance && rule.cascades == LightCascades;
}

bool UsesPreviewDistance(const LightShadowRule& rule,
                         const UnbuiltShadowSettings& settings) noexcept {
    return rule.distance == static_cast<double>(settings.distance) &&
           rule.cascades == settings.cascades;
}

constexpr RenderLightKind AllKinds[] = {RenderLightKind::Directional, RenderLightKind::Point,
                                        RenderLightKind::Spot, RenderLightKind::Rect};

} // namespace

TEST(LightShadowRule_MovableFollowsDynamicFlag) {
    const UnbuiltShadowSettings settings;
    for (const RenderLightKind kind : AllKinds) {
        RenderLightDesc light = MakeLight(kind, RenderLightMobility::Movable);
        // 구운 값이 남아 있어도 보지 않는다.
        light.precomputedValid = true;
        light.shadowMapChannel = 1;
        const LightShadowRule rule = ResolveLightShadowRule(light, settings, true);
        CHECK(rule.isDynamic && !rule.usesMask && UsesOwnDistance(rule));
        light.castShadows = false;
        CHECK(!ResolveLightShadowRule(light, settings, true).CastsShadows());
    }
}

TEST(LightShadowRule_UnbuiltLightPreviews) {
    UnbuiltShadowSettings settings;
    settings.distance = 5000.0f;
    settings.cascades = 2;
    for (const RenderLightKind kind : AllKinds) {
        for (const RenderLightMobility mobility :
             {RenderLightMobility::Static, RenderLightMobility::Stationary}) {
            RenderLightDesc light = MakeLight(kind, mobility);
            // 미리 보기는 정적 그림자를 보인다. 동적 그림자 표지와는 관계없다.
            light.castShadows = false;
            const LightShadowRule rule = ResolveLightShadowRule(light, settings, true);
            CHECK(rule.isDynamic && !rule.usesMask && UsesPreviewDistance(rule, settings));

            // 정적 그림자를 드리우지 않으면 없다. Stationary directional만 CSM이 남는다.
            light.castStaticShadows = false;
            CHECK(!ResolveLightShadowRule(light, settings, true).CastsShadows());
            light.castShadows = true;
            const bool hasCascades =
                kind == RenderLightKind::Directional && mobility == RenderLightMobility::Stationary;
            CHECK(ResolveLightShadowRule(light, settings, true).isDynamic == hasCascades);
        }
    }
}

TEST(LightShadowRule_PreviewCanBeOffInGame) {
    UnbuiltShadowSettings settings;
    settings.previewInGame = false;
    RenderLightDesc light = MakeLight(RenderLightKind::Spot, RenderLightMobility::Static);
    CHECK(ResolveLightShadowRule(light, settings, true).isDynamic);
    CHECK(ResolveLightShadowRule(light, settings, true).unbuiltCasters == UnbuiltCasterRule::Draw);
    // 게임에서 끄면 local은 움직이는 물체의 그림자만 남긴다(UE SceneCore.cpp:205–234).
    light.inGameScene = true;
    LightShadowRule rule = ResolveLightShadowRule(light, settings, true);
    CHECK(rule.isDynamic && !rule.usesMask);
    CHECK(rule.unbuiltCasters == UnbuiltCasterRule::SkipStatic);
    // 구운 뒤에 더한 정적 물체만 뺀다.
    light.mobility = RenderLightMobility::Stationary;
    light.precomputedValid = true;
    light.shadowMapChannel = 2;
    rule = ResolveLightShadowRule(light, settings, true);
    CHECK(rule.isDynamic && rule.usesMask);
    CHECK(rule.unbuiltCasters == UnbuiltCasterRule::SkipUnbaked);
    light.precomputedValid = false;
    // directional은 단이 없다.
    RenderLightDesc sun = MakeLight(RenderLightKind::Directional, RenderLightMobility::Stationary);
    CHECK(ResolveLightShadowRule(sun, settings, true).isDynamic);
    sun.inGameScene = true;
    CHECK(!ResolveLightShadowRule(sun, settings, true).CastsShadows());
    settings.previewInGame = true;
    CHECK(ResolveLightShadowRule(light, settings, true).isDynamic);
    CHECK(ResolveLightShadowRule(light, settings, true).unbuiltCasters == UnbuiltCasterRule::Draw);
    CHECK(ResolveLightShadowRule(sun, settings, true).isDynamic);

    // Movable 광원은 이 설정과 관계없이 모두 그린다.
    settings.previewInGame = false;
    light.mobility = RenderLightMobility::Movable;
    rule = ResolveLightShadowRule(light, settings, true);
    CHECK(rule.isDynamic && rule.unbuiltCasters == UnbuiltCasterRule::Draw);
}

TEST(LightShadowRule_BakedStaticHasNone) {
    const UnbuiltShadowSettings settings;
    for (const RenderLightKind kind : AllKinds) {
        RenderLightDesc light = MakeLight(kind, RenderLightMobility::Static);
        light.precomputedValid = true;
        CHECK(!ResolveLightShadowRule(light, settings, true).CastsShadows());
    }

    RenderLightDesc sun = MakeLight(RenderLightKind::Directional, RenderLightMobility::Movable);
    sun.directLightingBaked = true;
    CHECK(!ResolveLightShadowRule(sun, settings, true).CastsShadows());
}

TEST(LightShadowRule_StationaryChannelUsesMask) {
    const UnbuiltShadowSettings settings;
    for (const RenderLightKind kind : AllKinds) {
        RenderLightDesc light = MakeLight(kind, RenderLightMobility::Stationary);
        light.precomputedValid = true;
        light.shadowMapChannel = 3;
        LightShadowRule rule = ResolveLightShadowRule(light, settings, true);
        CHECK(rule.usesMask && rule.isDynamic && UsesOwnDistance(rule));

        // 동적 그림자를 끄면 mask만 남는다.
        light.castShadows = false;
        rule = ResolveLightShadowRule(light, settings, true);
        CHECK(rule.usesMask && !rule.isDynamic && rule.CastsShadows());

        // mask를 읽지 못하는 view는 장면 전체 동적 그림자다. 게임에서 미리 보기를 껐어도 그렇다.
        UnbuiltShadowSettings off;
        off.previewInGame = false;
        light.inGameScene = true;
        rule = ResolveLightShadowRule(light, off, false);
        CHECK(!rule.usesMask && rule.isDynamic && UsesPreviewDistance(rule, off));
    }
}

TEST(LightShadowRule_OverflowDrawsWholeScene) {
    const UnbuiltShadowSettings settings;
    for (const RenderLightKind kind : AllKinds) {
        RenderLightDesc light = MakeLight(kind, RenderLightMobility::Stationary);
        light.precomputedValid = true;
        LightShadowRule rule = ResolveLightShadowRule(light, settings, true);
        CHECK(rule.isDynamic && !rule.usesMask && UsesOwnDistance(rule));

        // local은 정적 그림자 표지를, directional은 동적 그림자 표지를 본다(UE).
        const bool isDirectional = kind == RenderLightKind::Directional;
        light.castShadows = false;
        CHECK(ResolveLightShadowRule(light, settings, true).isDynamic == !isDirectional);
        light.castShadows = true;
        light.castStaticShadows = false;
        CHECK(ResolveLightShadowRule(light, settings, true).isDynamic == isDirectional);
    }
}

TEST(LightShadowRule_AppliesToDesc) {
    const UnbuiltShadowSettings settings;
    RenderLightDesc sun = MakeLight(RenderLightKind::Directional, RenderLightMobility::Static);
    sun.castShadows = false;
    const RenderLightDesc applied =
        render::ApplyLightShadowRule(sun, ResolveLightShadowRule(sun, settings, true));
    CHECK(applied.castShadows);
    CHECK(applied.dynamicShadowDistance == static_cast<double>(settings.distance));
    CHECK(applied.dynamicShadowCascades == settings.cascades);
    CHECK(render::ContactShadowEligible(applied));
}

// 채널은 mask를 쓰는 규칙에서만 남는다. 광원 데이터의 채널 표지가 이 값을 그대로 쓴다.
TEST(LightShadowRule_ChannelFollowsMask) {
    const UnbuiltShadowSettings settings;
    for (const RenderLightKind kind : AllKinds) {
        RenderLightDesc light = MakeLight(kind, RenderLightMobility::Stationary);
        light.precomputedValid = true;
        light.shadowMapChannel = 2;
        for (const bool reads : {false, true}) {
            const RenderLightDesc applied =
                render::ApplyLightShadowRule(light, ResolveLightShadowRule(light, settings, reads));
            CHECK(applied.shadowMapChannel == (reads ? 2 : render::RenderNoShadowMapChannel));
        }

        light.precomputedValid = false;
        CHECK(render::ApplyLightShadowRule(light, ResolveLightShadowRule(light, settings, true))
                  .shadowMapChannel == render::RenderNoShadowMapChannel);
    }
}

// Forward+는 정적 조명 셰이더만, Deferred는 GBuffer E까지 있어야 mask를 읽는다.
TEST(LightShadowRule_CapsFollowRenderPath) {
    using render::ReadsStaticShadows;
    using render::RenderPath;
    using render::StaticShadowCaps;
    CHECK(!ReadsStaticShadows(RenderPath::ForwardPlus, StaticShadowCaps{}));
    CHECK(!ReadsStaticShadows(RenderPath::Deferred, StaticShadowCaps{}));
    const StaticShadowCaps forwardOnly{true, false};
    CHECK(ReadsStaticShadows(RenderPath::ForwardPlus, forwardOnly));
    CHECK(!ReadsStaticShadows(RenderPath::Deferred, forwardOnly));
    CHECK(ReadsStaticShadows(RenderPath::Deferred, StaticShadowCaps{true, true}));
}

// 두 저장 모두 색 대상이 여섯이고 대상마다의 쓰기 mask가 있어야 Deferred가 mask를 읽는다.
TEST(LightShadowRule_CapsFollowStorageAndDevice) {
    using render::DeferredStorage;
    using render::ResolveStaticShadowCaps;
    using render::StaticShadowSupport;
    constexpr uint32 EnoughTargets = render::GBufferPassTargetsWithStaticShadow;
    const StaticShadowSupport full{true, EnoughTargets, EnoughTargets, true};
    StaticShadowSupport smallFormat = full;
    smallFormat.formatColorTargets = EnoughTargets - 1;
    StaticShadowSupport smallDevice = full;
    smallDevice.deviceColorTargets = EnoughTargets - 1;
    StaticShadowSupport sharedMask = full;
    sharedMask.independentBlend = false;
    StaticShadowSupport noShaders = full;
    noShaders.staticLighting = false;
    for (const DeferredStorage storage :
         {DeferredStorage::GBuffer, DeferredStorage::LayeredSurface}) {
        CHECK(ResolveStaticShadowCaps(storage, full).deferred);
        for (const StaticShadowSupport& support : {smallFormat, smallDevice, sharedMask}) {
            CHECK(!ResolveStaticShadowCaps(storage, support).deferred);
            CHECK(ResolveStaticShadowCaps(storage, support).forward);
        }

        CHECK(!ResolveStaticShadowCaps(storage, noShaders).deferred);
        CHECK(!ResolveStaticShadowCaps(storage, noShaders).forward);
    }

    CHECK(!ResolveStaticShadowCaps(DeferredStorage::None, full).deferred);
    CHECK(ResolveStaticShadowCaps(DeferredStorage::None, full).forward);
}

} // namespace light_shadow_rule_tests_file
