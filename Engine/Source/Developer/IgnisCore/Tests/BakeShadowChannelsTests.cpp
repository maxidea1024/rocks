// 정적 그림자 채널 배정 시험(Docs/Design/Ignis 14.11.2·14.11.12절 IG6a): 겹치지 않는 광원은 모두 0,
// 겹치는 광원은 서로 다른 채널, 다섯째는 채널 없음, directional 우선과 겹침 수 순서, 원뿔이 빗나간
// 구, 후보가 아닌 광원.
#include <Core/Memory/SystemAllocator.h>
#include <IgnisCore/Scene/BakeShadowChannels.h>
#include <StaticLighting/Lightmap/LightmapConstants.h>
#include <TestSupport/Test.h>

#include "BakeTraceTestScene.h"

namespace rocks::ignis::test::bake_shadow_channels_tests_file {

namespace {

constexpr float Radius = 100.0f;

BakeLight& AddStationary(BakeTraceTestScene& scene, BakeLightType type,
                         const Vec3& position) noexcept {
    BakeLight& light = scene.AddLight(type);
    light.mobility = BakeLightMobility::Stationary;
    light.position = position;
    light.attenuationRadius = Radius;
    return light;
}

// 배정이 기대한 채널과 같은지다.
bool Assigns(BakeTraceTestScene& scene, Span<const int32> expected) noexcept {
    SystemAllocator allocator;
    auto channels = AssignShadowChannels(scene.Scene(), allocator);
    if (!channels || channels.Value().Size() != expected.Size()) {
        return false;
    }

    for (usize index = 0; index < expected.Size(); ++index) {
        if (channels.Value()[index] != expected[index]) {
            return false;
        }
    }

    return true;
}

} // namespace

// 떨어진 광원은 모두 0이다. 접한 구(거리 = 반지름 합)는 겹친다.
TEST(BakeShadowChannels_SeparateLightsShareChannel) {
    SystemAllocator allocator;
    BakeTraceTestScene scene(allocator);
    (void)AddStationary(scene, BakeLightType::Point, Vec3(0.0f, 0.0f, 0.0f));
    (void)AddStationary(scene, BakeLightType::Point, Vec3(201.0f, 0.0f, 0.0f));
    (void)AddStationary(scene, BakeLightType::Rect, Vec3(0.0f, 500.0f, 0.0f));
    const int32 separate[] = {0, 0, 0};
    CHECK(Assigns(scene, Span<const int32>(separate)));

    scene.Scene().lights[1].position.x = 200.0f;
    const int32 touching[] = {0, 1, 0};
    CHECK(Assigns(scene, Span<const int32>(touching)));
}

// 월드에서 막 닿은 두 광원은 장면 원점이 어디든 겹치고, 1 cm 떨어지면 어디서든 겹치지 않는다.
TEST(BakeShadowChannels_TouchDoesNotDependOnTheOrigin) {
    constexpr double Base = 1000000.0;
    constexpr double Touch = 2.0 * static_cast<double>(Radius);
    const double origins[] = {0.0, 1.0 / 3.0, -123456.789, Base + 0.1};
    const double gaps[] = {0.0, 1.0};
    for (const double origin : origins) {
        for (const double gap : gaps) {
            SystemAllocator allocator;
            BakeTraceTestScene scene(allocator);
            const double places[] = {Base, Base + Touch + gap};
            for (const double place : places) {
                BakeLight& light = AddStationary(scene, BakeLightType::Point, Vec3());
                const double relative = place - origin;
                light.position.x = static_cast<float>(relative);
                light.positionRemainder.x =
                    static_cast<float>(relative - static_cast<double>(light.position.x));
            }

            const int32 expected[] = {0, gap == 0.0 ? 1 : 0};
            CHECK(Assigns(scene, Span<const int32>(expected)));
        }
    }
}

// spot의 꼭짓점 바로 뒤에서 막 닿은 구도 그렇다. 이 판정은 거리가 아니라 원뿔 검사가 한다.
TEST(BakeShadowChannels_ConeTouchDoesNotDependOnTheOrigin) {
    constexpr double Base = 1000000.0;
    const double origins[] = {0.0, 1.0 / 3.0, -123456.789, Base + 0.1};
    const double gaps[] = {0.0, 1.0};
    for (const double origin : origins) {
        for (const double gap : gaps) {
            SystemAllocator allocator;
            BakeTraceTestScene scene(allocator);
            BakeLight& spot = AddStationary(scene, BakeLightType::Spot, Vec3());
            spot.direction = Vec3(1.0f, 0.0f, 0.0f);
            spot.outerConeAngle = 20.0f;
            (void)AddStationary(scene, BakeLightType::Point, Vec3());
            const double places[] = {Base, Base - static_cast<double>(Radius) - gap};
            for (usize index = 0; index < 2; ++index) {
                BakeLight& light = scene.Scene().lights[index];
                const double relative = places[index] - origin;
                light.position.x = static_cast<float>(relative);
                light.positionRemainder.x =
                    static_cast<float>(relative - static_cast<double>(light.position.x));
            }

            const int32 expected[] = {0, gap == 0.0 ? 1 : 0};
            CHECK(Assigns(scene, Span<const int32>(expected)));
        }
    }
}

// 다섯이 모두 겹치면 마지막 번호가 채널을 받지 못한다.
TEST(BakeShadowChannels_FifthOverlappingLightHasNone) {
    SystemAllocator allocator;
    BakeTraceTestScene scene(allocator);
    for (uint32 index = 0; index < StaticShadowChannelCount + 1; ++index) {
        (void)AddStationary(scene, BakeLightType::Point,
                            Vec3(static_cast<float>(index), 0.0f, 0.0f));
    }

    const int32 expected[] = {0, 1, 2, 3, NoShadowMapChannel};
    CHECK(Assigns(scene, Span<const int32>(expected)));
}

// directional은 번호가 뒤여도 먼저 받고, 그다음은 겹침이 많은 순서다. 가운데 광원은 양쪽과
// 겹치지만 양쪽 끝은 서로 겹치지 않는다.
TEST(BakeShadowChannels_DirectionalFirstThenMostOverlaps) {
    SystemAllocator allocator;
    BakeTraceTestScene scene(allocator);
    (void)AddStationary(scene, BakeLightType::Point, Vec3(-150.0f, 0.0f, 0.0f));
    (void)AddStationary(scene, BakeLightType::Point, Vec3(0.0f, 0.0f, 0.0f));
    (void)AddStationary(scene, BakeLightType::Point, Vec3(150.0f, 0.0f, 0.0f));
    const int32 local[] = {1, 0, 1};
    CHECK(Assigns(scene, Span<const int32>(local)));

    (void)AddStationary(scene, BakeLightType::Directional, Vec3(100000.0f, 0.0f, 0.0f));
    const int32 withSun[] = {2, 1, 2, 0};
    CHECK(Assigns(scene, Span<const int32>(withSun)));
}

// spot은 거리가 닿아도 원뿔이 빗나가면 겹치지 않는다. 45도보다 좁은 원뿔과 넓은 원뿔은 경계 구
// 식이 다르다.
TEST(BakeShadowChannels_SpotConeMisses) {
    constexpr float NarrowCone = 20.0f;
    constexpr float WideCone = 60.0f;
    constexpr float SmallRadius = 20.0f;
    const float cones[] = {NarrowCone, WideCone};
    for (const float cone : cones) {
        SystemAllocator allocator;
        BakeTraceTestScene scene(allocator);
        BakeLight& spot = AddStationary(scene, BakeLightType::Spot, Vec3());
        spot.direction = Vec3(1.0f, 0.0f, 0.0f);
        spot.outerConeAngle = cone;
        AddStationary(scene, BakeLightType::Point, Vec3(70.0f, 0.0f, 0.0f)).attenuationRadius =
            SmallRadius;
        BakeLight& point = scene.Scene().lights[1];
        const int32 overlapping[] = {0, 1};
        const int32 separate[] = {0, 0};
        CHECK(Assigns(scene, Span<const int32>(overlapping)));

        // 원뿔 뒤쪽이다(거리는 두 반지름의 합보다 짧다).
        point.position = Vec3(-70.0f, 0.0f, 0.0f);
        CHECK(Assigns(scene, Span<const int32>(separate)));

        // 꼭짓점을 품은 구는 뒤에 있어도 겹친다.
        point.position = Vec3(-10.0f, 0.0f, 0.0f);
        CHECK(Assigns(scene, Span<const int32>(overlapping)));

        // 옆으로 벗어난 구다: 20도 원뿔은 비켜 가고 60도 원뿔은 닿는다.
        point.position = Vec3(50.0f, 60.0f, 0.0f);
        CHECK(Assigns(scene, cone == NarrowCone ? Span<const int32>(separate)
                                                : Span<const int32>(overlapping)));
    }
}

// Static과 usesShadowChannel이 거짓인 광원은 채널을 받지도, 남의 채널을 막지도 않는다.
TEST(BakeShadowChannels_OnlyCandidatesTakeChannels) {
    SystemAllocator allocator;
    BakeTraceTestScene scene(allocator);
    AddStationary(scene, BakeLightType::Point, Vec3()).mobility = BakeLightMobility::Static;
    AddStationary(scene, BakeLightType::Point, Vec3()).usesShadowChannel = false;
    // 그림자를 끄고 광원 함수만 있는 광원도 후보다.
    AddStationary(scene, BakeLightType::Point, Vec3()).castShadow = false;
    (void)AddStationary(scene, BakeLightType::Point, Vec3());
    const int32 expected[] = {NoShadowMapChannel, NoShadowMapChannel, 0, 1};
    CHECK(Assigns(scene, Span<const int32>(expected)));

    BakeTraceTestScene empty(allocator);
    CHECK(Assigns(empty, Span<const int32>()));
}

} // namespace rocks::ignis::test::bake_shadow_channels_tests_file
