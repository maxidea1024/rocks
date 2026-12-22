#include <Base/Compiler.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Object/EditObjects.h>
#include <Object/PropertyPath.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Level.generated.h>
#include <World/Lights/DirectionalLightComponent.generated.h>
#include <World/Lights/DirectionalLightComponent.h>
#include <World/Lights/LightComponent.generated.h>
#include <World/Lights/LightComponentBase.generated.h>
#include <World/Lights/LightUnits.generated.h>
#include <World/Lights/LocalLightComponent.generated.h>
#include <World/Lights/PointLightComponent.generated.h>
#include <World/Lights/PointLightComponent.h>
#include <World/Lights/RectLightComponent.generated.h>
#include <World/Lights/RectLightComponent.h>
#include <World/Lights/RenderLightScene.h>
#include <World/Lights/SkyLightComponent.generated.h>
#include <World/Lights/SkyLightComponent.h>
#include <World/Lights/SpotLightComponent.generated.h>
#include <World/Lights/SpotLightComponent.h>
#include <World/SceneComponent.generated.h>
#include <World/Tests/ComponentEditRig.h>
#include <World/Tests/ComponentEditTestSupport.h>
#include <World/World.h>

// 광원 필드 편집 시험이다(Docs/Design/EngineRuntime 24.2.9절 — CR8, ERD183): 필드마다 setter, 편집·
// undo의 값과 렌더 광원 갱신, Static 광원, 범위 맞춤, 함께 바뀌는 필드, 편집할 수 없는 단위.
#if ROCKS_WITH_EDITOR_DATA
using namespace rocks;
namespace world_light_edit_tests_file {

using namespace component_edit_test_support;

TEST(LightEdit_EveryEditFieldHasASetter) {
    ComponentEditRig rig;
    REQUIRE(rig.ready);
    CHECK(BrokenEditFields<DirectionalLightComponent>(rig) == 0);
    CHECK(BrokenEditFields<PointLightComponent>(rig) == 0);
    CHECK(BrokenEditFields<SpotLightComponent>(rig) == 0);
    CHECK(BrokenEditFields<RectLightComponent>(rig) == 0);
    CHECK(BrokenEditFields<SkyLightComponent>(rig) == 0);
}

// 편집과 undo는 값과 렌더 광원을 함께 바꾼다. 세기 0은 광원을 빼고, 같은 값은 쓰지 않는다.
TEST(LightEdit_WritesAndUpdatesTheRenderLight) {
    ComponentEditRig rig;
    REQUIRE(rig.ready && rig.Add<PointLightComponent>() && rig.Frame());
    REQUIRE(rig.scene.added == 1);
    const auto intensity = [](const PointLightComponent& light) noexcept {
        return light.Intensity();
    };
    const float initial = rig.Of<PointLightComponent>(intensity);
    EditRecorder recorder(rig);
    uint32 dirty = rig.scene.dirty;
    REQUIRE(rig.Edit("intensity", 12.0f));
    CHECK(recorder.ready && recorder.count == 1);
    CHECK(rig.Of<PointLightComponent>(intensity) == 12.0f);
    CHECK(rig.scene.dirty == dirty + 1);

    // 같은 값이다.
    dirty = rig.scene.dirty;
    CHECK(!rig.Edit("intensity", 12.0f));
    CHECK(rig.scene.dirty == dirty);
    REQUIRE(recorder.Undo());
    CHECK(rig.Of<PointLightComponent>(intensity) == initial);
    CHECK(rig.scene.dirty == dirty + 1);

    REQUIRE(rig.Edit("intensity", 0.0f) && rig.Frame());
    CHECK(rig.scene.added == 1 && rig.scene.removed == 1);
    REQUIRE(recorder.Undo() && rig.Frame());
    CHECK(rig.Of<PointLightComponent>(intensity) == initial);
    CHECK(rig.scene.added == 2 && rig.scene.removed == 1);
}

// 실행 중 API가 거부하는 Static 광원에도 편집은 쓴다.
TEST(LightEdit_StaticLightAcceptsEdits) {
    ComponentEditRig rig(WorldKind::Game);
    REQUIRE(rig.ready && rig.world->BeginPlay() && rig.Add<PointLightComponent>());
    const bool refused = rig.Of<PointLightComponent>([](PointLightComponent& light) noexcept {
        light.SetMobility(ComponentMobility::Static);
        return !light.SetIntensity(3.0f);
    });
    CHECK(refused);
    REQUIRE(rig.Edit("intensity", 3.0f));
    CHECK(rig.Of<PointLightComponent>(
              [](const PointLightComponent& light) noexcept { return light.Intensity(); }) == 3.0f);
}

TEST(LightEdit_ClampsToTheUnrealRange) {
    {
        ComponentEditRig rig;
        REQUIRE(rig.ready && rig.Add<PointLightComponent>());
        using Light = PointLightComponent;
        CHECK(Settles<Light>(rig, "intensity", -1.0f, 0.0f,
                             [](const Light& light) noexcept { return light.Intensity(); }));
        CHECK(Settles<Light>(rig, "specularScale", 2.0f, 1.0f,
                             [](const Light& light) noexcept { return light.SpecularScale(); }));
        CHECK(Settles<Light>(rig, "sourceRadius", -5.0f, 0.0f,
                             [](const Light& light) noexcept { return light.SourceRadius(); }));
        CHECK(Settles<Light>(
            rig, "lightFalloffExponent", 0.0f, Light::MinLightFalloffExponent,
            [](const Light& light) noexcept { return light.LightFalloffExponent(); }));
        CHECK(Settles<Light>(
            rig, "inverseExposureBlend", 3.0f, 1.0f,
            [](const Light& light) noexcept { return light.InverseExposureBlend(); }));
        CHECK(Settles<Light>(
            rig, "lightFunctionFadeDistance", -1.0f, Light::MinLightFunctionFadeDistance,
            [](const Light& light) noexcept { return light.LightFunctionFadeDistance(); }));
        CHECK(
            Settles<Light>(rig, "disabledBrightness", -1.0f, 0.0f,
                           [](const Light& light) noexcept { return light.DisabledBrightness(); }));
        // 축척은 성분마다 맞추고 나머지 성분은 그대로다.
        CHECK(Settles<Light>(
            rig, "lightFunctionScale.y", 0.0, Light::MinLightFunctionScale,
            [](const Light& light) noexcept { return light.LightFunctionScale().y; }));
        CHECK(rig.Of<Light>([](const Light& light) noexcept {
            return light.LightFunctionScale().x;
        }) == Light::DefaultLightFunctionScale);
        CHECK(Settles<Light>(rig, "lightBakeSettings.indirectLightingSaturation", -1.0f, 0.0f,
                             [](const Light& light) noexcept {
                                 return light.LightBakeSettings().indirectLightingSaturation;
                             }));
        // EV는 음수가 뜻이 있는 값이다.
        REQUIRE(rig.EditEnum("intensityUnits", LightUnits::EV));
        CHECK(Settles<Light>(rig, "intensity", -2.0f, -2.0f,
                             [](const Light& light) noexcept { return light.Intensity(); }));
    }

    {
        ComponentEditRig rig;
        REQUIRE(rig.ready && rig.Add<RectLightComponent>());
        CHECK(Settles<RectLightComponent>(
            rig, "sourceWidth", 0.0f, RectLightComponent::MinSourceSize,
            [](const RectLightComponent& light) noexcept { return light.SourceWidth(); }));
        CHECK(Settles<RectLightComponent>(
            rig, "barnDoorAngle", 120.0f, RectLightComponent::MaxBarnDoorAngle,
            [](const RectLightComponent& light) noexcept { return light.BarnDoorAngle(); }));
        CHECK(Settles<RectLightComponent>(
            rig, "barnDoorLength", 0.0f, RectLightComponent::MinBarnDoorLength,
            [](const RectLightComponent& light) noexcept { return light.BarnDoorLength(); }));
        CHECK(Settles<RectLightComponent>(rig, "lightFunctionConeAngle", 120.0f,
                                          RectLightComponent::MaxLightFunctionConeAngle,
                                          [](const RectLightComponent& light) noexcept {
                                              return light.LightFunctionConeAngle();
                                          }));
    }

    {
        ComponentEditRig rig;
        REQUIRE(rig.ready && rig.Add<DirectionalLightComponent>());
        CHECK(Settles<DirectionalLightComponent>(
            rig, "dynamicShadowCascades", 99, DirectionalLightComponent::MaxShadowCascades,
            [](const DirectionalLightComponent& light) noexcept {
                return light.DynamicShadowCascades();
            }));
        CHECK(
            Settles<DirectionalLightComponent>(rig, "lightSourceAngle", -1.0f, 0.0f,
                                               [](const DirectionalLightComponent& light) noexcept {
                                                   return light.LightSourceAngle();
                                               }));
    }

    {
        ComponentEditRig rig;
        REQUIRE(rig.ready && rig.Add<SkyLightComponent>());
        CHECK(Settles<SkyLightComponent>(
            rig, "cubemapResolution", 100, 128,
            [](const SkyLightComponent& light) noexcept { return light.CubemapResolution(); }));
    }
}

// 편집이 함께 바꾸는 필드는 동반 필드로 알려 undo가 같이 되돌린다.
TEST(LightEdit_LinkedFieldsUndoTogether) {
    ComponentEditRig rig;
    REQUIRE(rig.ready && rig.Add<SpotLightComponent>());
    using Light = SpotLightComponent;
    const auto inner = [](const Light& light) noexcept { return light.InnerConeAngle(); };
    const auto outer = [](const Light& light) noexcept { return light.OuterConeAngle(); };
    const auto intensity = [](const Light& light) noexcept { return light.Intensity(); };
    const auto units = [](const Light& light) noexcept { return light.IntensityUnits(); };
    const float firstInner = rig.Of<Light>(inner);
    const float firstOuter = rig.Of<Light>(outer);
    EditRecorder recorder(rig);
    REQUIRE(rig.Edit("innerConeAngle", 60.0f));
    CHECK(recorder.ready && recorder.count == 2);
    CHECK(rig.Of<Light>(inner) == 60.0f && rig.Of<Light>(outer) == 60.0f);
    REQUIRE(rig.Edit("outerConeAngle", 20.0f));
    CHECK(rig.Of<Light>(inner) == 20.0f && rig.Of<Light>(outer) == 20.0f);
    REQUIRE(recorder.Undo());
    CHECK(rig.Of<Light>(inner) == 60.0f && rig.Of<Light>(outer) == 60.0f);
    // 같은 기록의 재적용은 redo다.
    REQUIRE(recorder.Undo());
    CHECK(rig.Of<Light>(inner) == 20.0f && rig.Of<Light>(outer) == 20.0f);
    REQUIRE(rig.Edit("innerConeAngle", firstInner) && rig.Edit("outerConeAngle", firstOuter));

    // EV의 음수 세기는 다른 단위에서 0이 된다.
    REQUIRE(rig.EditEnum("intensityUnits", LightUnits::EV) && rig.Edit("intensity", -3.0f));
    REQUIRE(rig.EditEnum("intensityUnits", LightUnits::Candelas));
    CHECK(recorder.ready && recorder.count == 2);
    CHECK(rig.Of<Light>(intensity) == 0.0f);
    REQUIRE(recorder.Undo());
    CHECK(rig.Of<Light>(intensity) == -3.0f && rig.Of<Light>(units) == LightUnits::EV);

    REQUIRE(rig.Edit("useInverseSquaredFalloff", false));
    CHECK(recorder.ready && recorder.count == 3);
    CHECK(rig.Of<Light>(intensity) == 0.0f && rig.Of<Light>(units) == LightUnits::Unitless);
    REQUIRE(recorder.Undo());
    CHECK(rig.Of<Light>(intensity) == -3.0f && rig.Of<Light>(units) == LightUnits::EV);
}

TEST(LightEdit_UnitsNeedInverseSquaredFalloff) {
    ComponentEditRig rig;
    REQUIRE(rig.ready && rig.Add<PointLightComponent>());
    CHECK(rig.CanEdit("intensityUnits"));
    REQUIRE(rig.Edit("useInverseSquaredFalloff", false));
    CHECK(!rig.CanEdit("intensityUnits"));
    CHECK(!rig.EditEnum("intensityUnits", LightUnits::Candelas));
}

} // namespace world_light_edit_tests_file
#endif
