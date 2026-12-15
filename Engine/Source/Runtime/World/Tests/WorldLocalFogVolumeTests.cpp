#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Environment/LocalFogVolume.generated.h>
#include <World/Environment/LocalFogVolume.h>
#include <World/Environment/LocalFogVolumeComponent.generated.h>
#include <World/Environment/LocalFogVolumeComponent.h>
#include <World/Level.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <float.h>

// 지역 안개 볼륨 컴포넌트 시험이다(Docs/Design/Renderer 40.5e절 LFV1): UE 기본값, setter 범위,
// 반경(500 × 최대 축 scale), Actor root.
namespace rocks::test {

namespace world_local_fog_volume_tests_file {

struct FogFixture {
    FogFixture() noexcept : types(allocator), modules(types, allocator) {
        registered = RegisterWorldTypes(modules).IsOk();
        WorldDesc desc;
        desc.name = "LocalFogVolume";
        desc.context = {0x4c46565445535431ull, 1};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (created) {
            world = Move(created.Value());
        }
    }

    ~FogFixture() {
        world.Reset();
        CHECK(modules.Unregister().IsOk());
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    bool registered = false;
    UniquePtr<World> world;
};

} // namespace world_local_fog_volume_tests_file

using namespace world_local_fog_volume_tests_file;

// UE 기본값, setter 범위(0 아래·falloff 1 아래·g 0.999 위·우선순위 ±127 밖은 자르고 NaN은
// InvalidArgument — 값 그대로), 반경 = 500 × 최대 절댓값 축 scale, Actor root 타입이다.
TEST(World_LocalFogVolumeComponent) {
    FogFixture fixture;
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    const Transform scaled(Quatd::Identity(), Vec3d(10.0, 20.0, 30.0), Vec3d(1.0, -3.0, 2.0));
    auto actor = world.SpawnActor<LocalFogVolume>(SpawnParams::At(scaled));
    REQUIRE(actor);
    auto root = world.With<LocalFogVolume>(actor.Value(), [](LocalFogVolume& value) noexcept {
        return value.LocalFogVolumeComponentHandle();
    });
    REQUIRE(root && !root.Value().IsNull());
    CHECK(
        world.With<LocalFogVolumeComponent>(root.Value(), [](LocalFogVolumeComponent& c) noexcept {
            CHECK(c.RadialFogExtinction() == 1.0f && c.HeightFogExtinction() == 1.0f);
            CHECK(c.HeightFogFalloff() == 1000.0f && c.HeightFogOffset() == 0.0f);
            CHECK(c.FogPhaseG() == 0.2f && c.FogStartDistance() == 0.0f &&
                  c.FogSortPriority() == 0);
            CHECK(c.FogAlbedo() == LinearColor::White() && c.FogEmissive() == LinearColor::Black());
            CHECK(c.FogRadius() == 1500.0);

            REQUIRE(c.SetRadialFogExtinction(-1.0f));
            CHECK(c.RadialFogExtinction() == 0.0f);
            REQUIRE(c.SetHeightFogFalloff(0.25f));
            CHECK(c.HeightFogFalloff() == LocalFogVolumeComponent::MinHeightFogFalloff);
            REQUIRE(c.SetHeightFogOffset(-1.5f));
            CHECK(c.HeightFogOffset() == -1.5f);
            REQUIRE(c.SetFogPhaseG(2.0f));
            CHECK(c.FogPhaseG() == LocalFogVolumeComponent::MaxFogPhaseG);
            REQUIRE(c.SetFogAlbedo(LinearColor(2.0f, -1.0f, 0.5f)));
            CHECK(c.FogAlbedo().r == 1.0f && c.FogAlbedo().g == 0.0f && c.FogAlbedo().b == 0.5f);
            REQUIRE(c.SetFogEmissive(LinearColor(5.0f, -1.0f, 0.0f)));
            CHECK(c.FogEmissive().r == 5.0f && c.FogEmissive().g == 0.0f);
            c.SetFogSortPriority(500);
            CHECK(c.FogSortPriority() == LocalFogVolumeComponent::MaxFogSortPriority);
            c.SetFogSortPriority(-500);
            CHECK(c.FogSortPriority() == -LocalFogVolumeComponent::MaxFogSortPriority);
            // NaN은 거부하고 값이 그대로다.
            CHECK(c.SetHeightFogExtinction(NAN).Error() == ErrorCode::InvalidArgument);
            CHECK(c.HeightFogExtinction() == 1.0f);
            CHECK(c.SetFogEmissive(LinearColor(NAN, 0.0f, 0.0f)).Error() ==
                  ErrorCode::InvalidArgument);
        }));
    REQUIRE(world.Shutdown());
}

} // namespace rocks::test
