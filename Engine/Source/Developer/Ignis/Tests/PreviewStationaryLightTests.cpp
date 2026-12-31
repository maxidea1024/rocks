// 미리보기 그림자 채널의 시험이다(Docs/Design/Ignis 14.19.4절 IG7g2): 후보의 규칙, 광원 값, 굽기의
// 추출이 주는 채널과 같음(겹친 광원 다섯, 원점에서 먼 광원), 광원 목록을 주는 형태.
#include "IgnisExtractFixture.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Ignis/BakeExtractResult.h>
#include <Ignis/PreviewStationaryLight.h>
#include <IgnisCore/Scene/BakeShadowChannels.h>
#include <StaticLighting/Lightmap/LightmapConstants.h>
#include <TestSupport/Test.h>
#include <World/Lights/DirectionalLight.generated.h>
#include <World/Lights/DirectionalLight.h>
#include <World/Lights/LightComponent.generated.h>
#include <World/Lights/LightComponent.h>
#include <World/Lights/LightComponentBase.generated.h>
#include <World/Lights/LocalLightComponent.generated.h>
#include <World/Lights/LocalLightComponent.h>
#include <World/Lights/PointLight.generated.h>
#include <World/Lights/PointLight.h>
#include <World/Lights/SpotLight.generated.h>
#include <World/Lights/SpotLight.h>
#include <World/World.h>

using namespace rocks;

namespace preview_stationary_light_tests_file {

using namespace rocks::ignis_test;
using namespace rocks::ignis_extract_test;

namespace {

constexpr uint64 PreviewSeed = 0x5052'4556ull;

// 광원 Actor를 놓고 그 컴포넌트를 돌려준다(실패면 null).
template <class T>
ObjectHandle AddLight(Fixture& fixture, uint64 number, const Vec3d& position,
                      ComponentMobility mobility) noexcept {
    SpawnParams params =
        SpawnParams::At(Transform(Quatd::Identity(), position, Vec3d::One()), fixture.scene.level);
    params.entityGuid = Guid{0x1700'0000'0000'0000ull | number, PreviewSeed};
    auto actor = fixture.GetWorld().SpawnActor<T>(params);
    if (!actor) {
        return ObjectHandle{};
    }

    auto component = ignis_test::detail::LightComponentOf(fixture.GetWorld(), actor.Value());
    if (!component || !fixture.Edit<SceneComponent>(component.Value(),
                                                    [mobility](SceneComponent& light) noexcept {
                                                        light.SetMobility(mobility);
                                                    })) {
        return ObjectHandle{};
    }

    return component.Value();
}

const PreviewStationaryLight* Find(const Array<PreviewStationaryLight>& lights,
                                   ObjectHandle component) noexcept {
    for (const PreviewStationaryLight& light : lights) {
        if (light.component == component) {
            return &light;
        }
    }

    return nullptr;
}

// 굽기 추출의 후보와 순서·키·채널이 모두 같은지다.
bool MatchesTheBake(Fixture& fixture, const Array<PreviewStationaryLight>& lights) noexcept {
    BakeExtractResult baked;
    if (!fixture.Extract(baked) || baked.status != BakeExtractStatus::Ok ||
        baked.scene.shadowChannels.Size() != baked.scene.lights.Size()) {
        return false;
    }

    usize next = 0;
    for (usize index = 0; index < baked.scene.lights.Size(); ++index) {
        const BakeLight& light = baked.scene.lights[index];
        if (!IsShadowChannelCandidate(light)) {
            continue;
        }

        if (next == lights.Size() || !(fixture.KeyOf(lights[next].component) == light.key) ||
            lights[next].channel != baked.scene.shadowChannels[index]) {
            return false;
        }

        ++next;
    }

    return next == lights.Size();
}

bool HasOneWithoutChannel(const Array<PreviewStationaryLight>& lights) noexcept {
    uint32 used = 0;
    uint32 missing = 0;
    for (const PreviewStationaryLight& light : lights) {
        if (light.channel == NoShadowMapChannel) {
            ++missing;
        } else {
            used |= 1u << static_cast<uint32>(light.channel);
        }
    }

    return missing == 1 && used == StaticShadowChannelMaskBits;
}

// 두 결과의 광원과 채널이 순서까지 같은지다.
bool AreSame(const Array<PreviewStationaryLight>& left,
             const Array<PreviewStationaryLight>& right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index].component != right[index].component ||
            left[index].channel != right[index].channel ||
            left[index].isCounted != right[index].isCounted) {
            return false;
        }
    }

    return true;
}

} // namespace

// Static, Movable, 정적 그림자가 없는 광원, 세기가 0인 광원은 빠진다. 숨긴 광원, 검은 광원,
// 반지름이 0인 광원, 광원 함수만 있는 광원은 들어가고 채널을 받는다. 뒤의 셋은 화면에서 세지
// 않는다.
TEST(PreviewStationaryLight_ListsTheCandidatesOfTheBake) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    CornellBoxOptions options;
    options.guidSeed = Seed;
    REQUIRE(fixture.Build(options));
    Array<PreviewStationaryLight> lights(fixture.env.allocator);
    REQUIRE(AssignPreviewShadowChannels(fixture.GetWorld(), lights));
    // 상자의 광원은 Static이다.
    CHECK(lights.IsEmpty());

    constexpr ComponentMobility Stationary = ComponentMobility::Stationary;
    const auto point = [&](uint64 number, ComponentMobility mobility) noexcept {
        return AddLight<PointLight>(
            fixture, number, Vec3d(5000.0 * static_cast<double>(number), 0.0, 0.0), mobility);
    };
    const ObjectHandle plain = point(1, Stationary);
    const ObjectHandle movable = point(2, ComponentMobility::Movable);
    const ObjectHandle shadowless = point(3, Stationary);
    const ObjectHandle dark = point(4, Stationary);
    const ObjectHandle hidden = point(5, Stationary);
    const ObjectHandle black = point(6, Stationary);
    const ObjectHandle spot =
        AddLight<SpotLight>(fixture, 7, Vec3d(-5000.0, 20.0, 300.0), Stationary);
    const ObjectHandle sun = AddLight<DirectionalLight>(fixture, 8, Vec3d(), Stationary);
    // 반지름이 0인 광원과 곧 없어질 광원이다.
    const ObjectHandle pointless = point(9, Stationary);
    const ObjectHandle doomed = point(10, Stationary);
    REQUIRE((!pointless.IsNull() && !doomed.IsNull()));
    REQUIRE(fixture.Edit<LocalLightComponent>(pointless, [](LocalLightComponent& light) noexcept {
        return light.SetAttenuationRadius(0.0f);
    }));
    // 그림자를 끄고 광원 함수만 있는 광원이다. 채널은 받지만 화면에서 세지 않는다.
    const ObjectHandle functionOnly = point(11, Stationary);
    REQUIRE(!functionOnly.IsNull());
    SoftObjectRef<Object> function(fixture.env.allocator);
    REQUIRE(function.TryAssign(asset_test::FixedId(0x6001), ""));
    REQUIRE(fixture.Edit<LightComponent>(functionOnly, [&](LightComponent& light) noexcept {
        return light.SetLightFunctionMaterial(function);
    }));
    REQUIRE(fixture.Edit<LightComponentBase>(functionOnly, [](LightComponentBase& light) noexcept {
        return light.SetCastShadows(false);
    }));
    REQUIRE(fixture.GetWorld().DestroyComponent(doomed));
    REQUIRE((!plain.IsNull() && !movable.IsNull() && !shadowless.IsNull() && !dark.IsNull() &&
             !hidden.IsNull() && !black.IsNull() && !spot.IsNull() && !sun.IsNull()));
    REQUIRE(fixture.Edit<LightComponentBase>(shadowless, [](LightComponentBase& light) noexcept {
        return light.SetCastStaticShadows(false);
    }));
    REQUIRE(fixture.Edit<LightComponentBase>(
        dark, [](LightComponentBase& light) noexcept { return light.SetIntensity(0.0f); }));
    REQUIRE(fixture.Edit<SceneComponent>(
        hidden, [](SceneComponent& light) noexcept { light.SetVisibility(false); }));
    REQUIRE(fixture.Edit<LightComponentBase>(black, [](LightComponentBase& light) noexcept {
        return light.SetLightColor(Color(0, 0, 0));
    }));
    REQUIRE(fixture.Edit<LocalLightComponent>(plain, [](LocalLightComponent& light) noexcept {
        return light.SetAttenuationRadius(750.0f);
    }));

    REQUIRE(AssignPreviewShadowChannels(fixture.GetWorld(), lights));
    CHECK(lights.Size() == 7);
    CHECK(MatchesTheBake(fixture, lights));
    for (const ObjectHandle excluded : {movable, shadowless, dark, doomed}) {
        CHECK(Find(lights, excluded) == nullptr);
    }

    for (const ObjectHandle included : {plain, hidden, black, pointless, functionOnly, spot, sun}) {
        const PreviewStationaryLight* const found = Find(lights, included);
        REQUIRE(found != nullptr);
        CHECK(found->channel != NoShadowMapChannel);
        CHECK(found->isCounted ==
              !(included == black || included == pointless || included == functionOnly));
    }

    const PreviewStationaryLight& plainLight = *Find(lights, plain);
    CHECK((plainLight.type == BakeLightType::Point &&
           plainLight.position == Vec3d(5000.0, 0.0, 0.0) &&
           plainLight.attenuationRadius == 750.0));
    const PreviewStationaryLight& spotLight = *Find(lights, spot);
    CHECK((spotLight.type == BakeLightType::Spot &&
           spotLight.position == Vec3d(-5000.0, 20.0, 300.0)));
    CHECK((spotLight.direction - Vec3d(0.0, 0.0, -1.0)).Length() < 1.0e-6);
    // 기본 바깥 원뿔은 44°다.
    CHECK(math::Abs(spotLight.cosOuterConeAngle - 0.7193398f) < 1.0e-5f);
    const PreviewStationaryLight& sunLight = *Find(lights, sun);
    CHECK((sunLight.type == BakeLightType::Directional && sunLight.attenuationRadius == 0.0));
    CHECK(math::Abs(sunLight.direction.Length() - 1.0) < 1.0e-9);
}

// 겹친 광원 다섯이면 하나가 남는다. 어느 것이 남는지까지 굽기와 같다. 장면에서 아주 먼 곳에 간신히
// 닿는 다섯도 그렇다(광원 위치의 float 오차가 판정을 바꾸지 않는다).
TEST(PreviewStationaryLight_ChannelsMatchTheBake) {
    for (const double distance : {0.0, 3.0e7}) {
        Fixture fixture;
        REQUIRE(fixture.ready);
        CornellBoxOptions options;
        options.guidSeed = Seed;
        REQUIRE(fixture.Build(options));
        for (uint64 number = 0; number < 5; ++number) {
            // 정오각형 위에 놓으면 이웃이 아닌 짝이 가장 멀다. 그 거리는
            // 1902.11 cm다.
            const double turn = math::DegreesToRadians(72.0 * static_cast<double>(number));
            const Vec3d position(distance + 1000.0 * math::Cos(turn),
                                 distance + 1000.0 * math::Sin(turn), 0.0);
            const ObjectHandle light =
                AddLight<PointLight>(fixture, number, position, ComponentMobility::Stationary);
            REQUIRE(!light.IsNull());
            REQUIRE(
                fixture.Edit<LocalLightComponent>(light, [](LocalLightComponent& value) noexcept {
                    return value.SetAttenuationRadius(951.1f);
                }));
        }

        Array<PreviewStationaryLight> lights(fixture.env.allocator);
        REQUIRE(AssignPreviewShadowChannels(fixture.GetWorld(), lights));
        REQUIRE(lights.Size() == 5);
        CHECK(HasOneWithoutChannel(lights));
        CHECK(MatchesTheBake(fixture, lights));

        // 조금 줄이면 이웃이 아닌 짝이 떨어져 모두 채널을 받는다.
        for (const PreviewStationaryLight& light : lights) {
            REQUIRE(fixture.Edit<LocalLightComponent>(light.component,
                                                      [](LocalLightComponent& value) noexcept {
                                                          return value.SetAttenuationRadius(951.0f);
                                                      }));
        }

        REQUIRE(AssignPreviewShadowChannels(fixture.GetWorld(), lights));
        REQUIRE(lights.Size() == 5);
        for (const PreviewStationaryLight& light : lights) {
            CHECK(light.channel != NoShadowMapChannel);
        }

        CHECK(MatchesTheBake(fixture, lights));
    }
}

// 광원 목록을 주면 World를 훑은 결과와 같다. 목록의 순서와 상관없고, 두 번 든 광원은 한 번만 센다.
// 죽은 handle과 광원이 아닌 것, 곧 없어질 컴포넌트·Actor·Level의 광원은 뺀다.
TEST(PreviewStationaryLight_ListedLightsMatchTheWorld) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    CornellBoxOptions options;
    options.guidSeed = Seed;
    REQUIRE(fixture.Build(options));
    World& world = fixture.GetWorld();
    Array<ObjectHandle> listed(fixture.env.allocator);
    // 모두 겹치는 여섯이다. 번호와 거꾸로 넣고 하나씩 두 번 넣는다.
    constexpr uint64 LightCount = 6;
    for (uint64 number = LightCount; number > 0; --number) {
        const ObjectHandle light =
            AddLight<PointLight>(fixture, number, Vec3d(10.0 * static_cast<double>(number), 0, 0),
                                 ComponentMobility::Stationary);
        REQUIRE(!light.IsNull());
        REQUIRE(listed.TryPushBack(light));
        REQUIRE(listed.TryPushBack(light));
    }

    REQUIRE(listed.TryPushBack(ObjectHandle{}));
    REQUIRE(listed.TryPushBack(world.LevelWorldSettings(world.MainLevel())));
    Array<PreviewStationaryLight> all(fixture.env.allocator);
    Array<PreviewStationaryLight> some(fixture.env.allocator);
    REQUIRE(AssignPreviewShadowChannels(world, all));
    REQUIRE(AssignPreviewShadowChannels(world, listed.View(), some));
    CHECK(all.Size() == LightCount && AreSame(all, some));

    // 컴포넌트 하나와 Actor 하나를 없앤다. 넷이 남아 모두 채널을 받는다.
    REQUIRE(world.DestroyComponent(listed[0]));
    REQUIRE(world.DestroyActor(world.GetOwningActor(listed[2])));
    REQUIRE(AssignPreviewShadowChannels(world, all));
    REQUIRE(AssignPreviewShadowChannels(world, listed.View(), some));
    CHECK(all.Size() == LightCount - 2 && AreSame(all, some));
    for (const PreviewStationaryLight& light : some) {
        CHECK(light.channel != NoShadowMapChannel);
    }

    // 실제로 없어진 뒤의 낡은 handle도 건너뛴다.
    REQUIRE(world.Settle());
    REQUIRE(AssignPreviewShadowChannels(world, listed.View(), some));
    CHECK(AreSame(all, some));

#if ROCKS_WITH_EDITOR_DATA
    // 끌어 놓기의 미리보기 Actor는 굽지 않으므로 두 형태 모두 뺀다.
    SpawnParams dropped = SpawnParams::At(
        Transform(Quatd::Identity(), Vec3d(15.0, 0.0, 0.0), Vec3d::One()), fixture.scene.level);
    dropped.editorPreview = true;
    auto preview = world.SpawnActor<PointLight>(dropped);
    REQUIRE(preview);
    auto previewLight = ignis_test::detail::LightComponentOf(world, preview.Value());
    REQUIRE(previewLight);
    REQUIRE(fixture.Edit<SceneComponent>(previewLight.Value(), [](SceneComponent& light) noexcept {
        light.SetMobility(ComponentMobility::Stationary);
    }));
    REQUIRE(listed.TryPushBack(previewLight.Value()));
    REQUIRE(AssignPreviewShadowChannels(world, all));
    REQUIRE(AssignPreviewShadowChannels(world, listed.View(), some));
    CHECK(all.Size() == LightCount - 2 && AreSame(all, some));
#endif

    // 파괴를 요청한 Level의 광원은 하나도 없다.
    REQUIRE(world.DestroyLevel(fixture.scene.level));
    REQUIRE(AssignPreviewShadowChannels(world, all));
    REQUIRE(AssignPreviewShadowChannels(world, listed.View(), some));
    CHECK(all.IsEmpty() && some.IsEmpty());
}

} // namespace preview_stationary_light_tests_file
