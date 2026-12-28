// 패치 컴포넌트의 등록과 값 시험이다(Docs/Design/Terrain 15.4절 — 에디터 데이터 빌드).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Terrain/Patches/TerrainCircleHeightPatch.generated.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/World.h>

#include "TerrainWorldTestSupport.h"

namespace rocks::test::patch_component_tests_file {

// 켜진 World에 놓이면 목록에 들고, 값이나 자리가 바뀔 때마다 번호가 는다. 같은 값은 바뀐 것이
// 아니다. 지우면 목록에서 빠진다.
TEST(Terrain_PatchRegistration) {
    TerrainTestWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    TerrainWorldSubsystem& subsystem = *fixture.Subsystem();
    CHECK(subsystem.Patches().IsEmpty());
    auto actor = world.SpawnActor<Actor>();
    REQUIRE(actor);
    uint64 serial = subsystem.PatchSerial();
    const auto advanced = [&]() noexcept {
        const bool hasAdvanced = subsystem.PatchSerial() != serial;
        serial = subsystem.PatchSerial();
        return hasAdvanced;
    };
    auto patch = world.AddComponent<TerrainCircleHeightPatch>(actor.Value());
    REQUIRE(patch);
    REQUIRE(subsystem.Patches().Size() == 1);
    CHECK(subsystem.Patches()[0] == patch.Value());
    CHECK(advanced());

    const auto change = [&](auto&& write) noexcept {
        auto written = world.With<TerrainCircleHeightPatch>(patch.Value(), write);
        CHECK(written);
        return advanced();
    };
    CHECK(change([](TerrainCircleHeightPatch& value) noexcept { return value.SetRadius(100.0f); }));
    CHECK(
        !change([](TerrainCircleHeightPatch& value) noexcept { return value.SetRadius(100.0f); }));
    CHECK(change([](TerrainCircleHeightPatch& value) noexcept { return value.SetPriority(3.0); }));
    CHECK(change(
        [](TerrainCircleHeightPatch& value) noexcept { return value.SetPatchEnabled(false); }));
    CHECK(change([](TerrainCircleHeightPatch& value) noexcept {
        return value.SetRelativeLocation(Vec3d(100.0, 0.0, 0.0));
    }));
    CHECK(world.With<TerrainCircleHeightPatch>(
        patch.Value(), [](TerrainCircleHeightPatch& value) noexcept {
            CHECK(!value.IsPatchEnabled());
            CHECK(value.Radius() == 100.0f);
            CHECK(value.Falloff() == TerrainCircleHeightPatch::DefaultFalloff);
            CHECK(value.Priority() == 3.0);
            CHECK(value.TerrainRef().IsNull());
            CHECK(!value.IsPlaced());
            CHECK(value.AsCircle() == &value);
            const float bad[] = {-1.0f, NumericLimits<float>::Max() * 2.0f};
            for (const float length : bad) {
                CHECK(!value.SetRadius(length));
                CHECK(!value.SetFalloff(length));
            }

            CHECK(!value.SetPriority(static_cast<double>(NumericLimits<float>::Max()) *
                                     NumericLimits<double>::Max()));
        }));
    CHECK(!advanced());

    REQUIRE(world.DestroyActor(actor.Value()));
    CHECK(world.Settle());
    CHECK(subsystem.Patches().IsEmpty());
    CHECK(advanced());
}

} // namespace rocks::test::patch_component_tests_file
#endif // ROCKS_WITH_EDITOR_DATA
