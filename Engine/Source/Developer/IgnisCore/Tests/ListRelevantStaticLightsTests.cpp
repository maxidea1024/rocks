// 할당을 비추는 Static 광원의 목록이다(Docs/Design/Ignis 9.6·14.20.7절). 한꺼번에 만든 것이
// 할당마다 만든 것과 같다.
#include <Core/Memory/SystemAllocator.h>
#include <IgnisCore/Lightmap/ListRelevantStaticLights.h>
#include <TestSupport/Test.h>

#include "BakeTraceTestScene.h"

namespace rocks::ignis::list_relevant_static_lights_tests_file {

namespace {

using namespace rocks::ignis::test;

constexpr float Spacing = 100.0f;

bool IsSame(Span<const uint32> left, Span<const uint32> right) noexcept {
    bool isSame = left.Size() == right.Size();
    for (usize index = 0; isSame && index < left.Size(); ++index) {
        isSame = left[index] == right[index];
    }

    return isSame;
}

} // namespace

// 할당 넷이 메시 하나를 다른 자리에서 쓰고, 다섯째는 다른 메시다. 광원은 판마다 하나이고 둘째는
// Stationary다. 넷째 판에는 광원이 없다.
TEST(ListRelevantStaticLights_AllMatchesOneByOne) {
    constexpr uint32 PlateCount = 5;
    SystemAllocator allocator;
    BakeTraceTestScene builder(allocator);
    BakeScene& scene = builder.Scene();
    const uint32 material = builder.AddMaterial({});
    for (uint32 plate = 0; plate < PlateCount; ++plate) {
        const float x = Spacing * static_cast<float>(plate);
        const bool isShared = plate < PlateCount - 1;
        const uint32 instance =
            builder.AddQuad(isShared ? Vec3() : Vec3(x, 0.0f, 0.0f), Vec3::UnitX() * 5.0f,
                            Vec3::UnitY() * 5.0f, material);
        if (isShared) {
            scene.instances[instance].mesh = 0;
            scene.instances[instance].localToWorld.translation = Vec3(x, 0.0f, 0.0f);
        }

        BakeAllocation allocation;
        allocation.instance = instance;
        allocation.resolution = 8;
        REQUIRE(scene.allocations.TryPushBack(allocation));
        if (plate == 3) {
            continue;
        }

        BakeLight& light = builder.AddLight(BakeLightType::Point);
        light.mobility = plate == 1 ? BakeLightMobility::Stationary : BakeLightMobility::Static;
        light.position = Vec3(x, 0.0f, 10.0f);
        light.attenuationRadius = 20.0f;
    }

    // 첫째와 둘째 판에 함께 닿는다.
    BakeLight& wide = builder.AddLight(BakeLightType::Point);
    wide.mobility = BakeLightMobility::Static;
    wide.position = Vec3(0.5f * Spacing, 0.0f, 10.0f);
    wide.attenuationRadius = 60.0f;
    REQUIRE(builder.IsReady());

    RelevantStaticLights all(allocator);
    // 앞의 내용은 버린다.
    REQUIRE((all.lights.TryPushBack(9u) && all.ends.TryPushBack(9u)));
    REQUIRE(all.bounds.TryPushBack(Box<double>()));
    REQUIRE(ListAllRelevantStaticLights(scene, all));
    REQUIRE((all.ends.Size() == PlateCount && all.bounds.Size() == PlateCount));
    const uint32 first[] = {0, 4};
    const uint32 second[] = {4};
    const uint32 third[] = {2};
    const uint32 last[] = {3};
    const Span<const uint32> expected[PlateCount] = {
        Span<const uint32>(first), Span<const uint32>(second), Span<const uint32>(third),
        Span<const uint32>(), Span<const uint32>(last)};
    Array<uint32> one(allocator);
    for (uint32 allocation = 0; allocation < PlateCount; ++allocation) {
        CHECK(IsSame(all.Of(allocation), expected[allocation]));
        REQUIRE(ListRelevantStaticLights(scene, allocation, one));
        CHECK(IsSame(all.Of(allocation), one.View()));
        // 메시를 함께 쓰는 판도 저마다 자기 자리의 상자다.
        const Box<double>& box = all.bounds[allocation];
        const double x = Spacing * static_cast<double>(allocation);
        CHECK((!box.IsEmpty() && (box.min - Vec3d(x - 5.0, -5.0, 0.0)).Length() < 0.01 &&
               (box.max - Vec3d(x + 5.0, 5.0, 0.0)).Length() < 0.01));
    }
}

} // namespace rocks::ignis::list_relevant_static_lights_tests_file
