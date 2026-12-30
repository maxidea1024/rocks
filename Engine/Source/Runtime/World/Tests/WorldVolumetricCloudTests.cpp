#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Environment/VolumetricCloud.generated.h>
#include <World/Environment/VolumetricCloud.h>
#include <World/Environment/VolumetricCloudComponent.generated.h>
#include <World/Environment/VolumetricCloudComponent.h>
#include <World/Level.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <float.h>

// 볼륨 구름 컴포넌트 시험이다(Docs/Design/Renderer 44.5a절 VC1): UE 기본값, setter 범위(밖이면
// InvalidArgument — 값 그대로), Actor root.
namespace rocks::test {

namespace world_volumetric_cloud_tests_file {

struct CloudFixture {
    CloudFixture() noexcept : types(allocator), modules(types, allocator) {
        registered = RegisterWorldTypes(modules).IsOk();
        WorldDesc desc;
        desc.name = "VolumetricCloud";
        desc.context = {0x5643315445535431ull, 1};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (created) {
            world = Move(created.Value());
        }
    }

    ~CloudFixture() {
        world.Reset();
        CHECK(modules.Unregister().IsOk());
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    bool registered = false;
    UniquePtr<World> world;
};

} // namespace world_volumetric_cloud_tests_file

using namespace world_volumetric_cloud_tests_file;

// UE 기본값(VolumetricCloudComponent.cpp:38–72)과 Actor root다.
TEST(World_VolumetricCloudDefaults) {
    CloudFixture fixture;
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto actor = world.SpawnActor<VolumetricCloud>();
    REQUIRE(actor);
    auto root = world.With<VolumetricCloud>(actor.Value(), [](VolumetricCloud& value) noexcept {
        return value.VolumetricCloudComponentHandle();
    });
    REQUIRE(root && !root.Value().IsNull());
    CHECK(world.With<VolumetricCloudComponent>(
        root.Value(), [](VolumetricCloudComponent& c) noexcept {
            CHECK(c.LayerBottomAltitude() == 5.0f && c.LayerHeight() == 10.0f);
            CHECK(c.TracingStartMaxDistance() == 350.0f &&
                  c.TracingStartDistanceFromCamera() == 0.0f);
            CHECK(c.TracingMaxDistanceMode() ==
                  VolumetricCloudTracingMaxDistanceMode::DistanceFromCloudLayerEntryPoint);
            CHECK(c.TracingMaxDistance() == 50.0f && c.PlanetRadius() == 6360.0f);
            CHECK(c.GroundAlbedo() == Color(170, 170, 170, 255));
            CHECK(c.Material().asset.IsNull());
            CHECK(!c.UsesPerSampleAtmosphericLightTransmittance());
            CHECK(c.SkyLightCloudBottomOcclusion() == 0.5f);
            CHECK(c.ViewSampleCountScale() == 1.0f && c.ReflectionViewSampleCountScale() == 1.0f &&
                  c.ShadowViewSampleCountScale() == 1.0f &&
                  c.ShadowReflectionViewSampleCountScale() == 1.0f);
            CHECK(c.ShadowTracingDistance() == 15.0f &&
                  c.StopTracingTransmittanceThreshold() == 0.005f);
            CHECK(c.AerialPerspectiveRayleighScatteringStartDistance() == 0.0f &&
                  c.AerialPerspectiveRayleighScatteringFadeDistance() == 0.0f &&
                  c.AerialPerspectiveMieScatteringStartDistance() == 0.0f &&
                  c.AerialPerspectiveMieScatteringFadeDistance() == 0.0f);
            CHECK(!c.IsHoldout() && c.RendersInMainPass() && c.IsVisibleInRealTimeSkyCaptures());
            CHECK(c.WindVelocity() == Vec3d());
        }));
    REQUIRE(world.Shutdown());
}

// setter는 범위 안 값을 넣고 밖(UE ClampMin·ClampMax)·NaN은 InvalidArgument로 거부한다(값
// 그대로).
TEST(World_VolumetricCloudSetterRanges) {
    CloudFixture fixture;
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto actor = world.SpawnActor<VolumetricCloud>();
    REQUIRE(actor);
    auto root = world.With<VolumetricCloud>(actor.Value(), [](VolumetricCloud& value) noexcept {
        return value.VolumetricCloudComponentHandle();
    });
    REQUIRE(root);
    CHECK(world.With<VolumetricCloudComponent>(root.Value(), [](VolumetricCloudComponent&
                                                                    c) noexcept {
        REQUIRE(c.SetLayerBottomAltitude(-1.5f));
        CHECK(c.LayerBottomAltitude() == -1.5f);
        CHECK(c.SetLayerBottomAltitude(NAN).Error() == ErrorCode::InvalidArgument);
        CHECK(c.LayerBottomAltitude() == -1.5f);

        CHECK(c.SetLayerHeight(0.05f).Error() == ErrorCode::InvalidArgument);
        REQUIRE(c.SetLayerHeight(VolumetricCloudComponent::MinLayerHeight));
        CHECK(c.LayerHeight() == VolumetricCloudComponent::MinLayerHeight);
        CHECK(c.SetTracingStartMaxDistance(0.5f).Error() == ErrorCode::InvalidArgument);
        CHECK(c.SetTracingStartDistanceFromCamera(-0.1f).Error() == ErrorCode::InvalidArgument);
        REQUIRE(c.SetTracingStartDistanceFromCamera(2.0f));
        CHECK(c.TracingStartDistanceFromCamera() == 2.0f);
        CHECK(c.SetTracingMaxDistance(0.0f).Error() == ErrorCode::InvalidArgument);
        CHECK(c.SetTracingMaxDistanceMode(static_cast<VolumetricCloudTracingMaxDistanceMode>(7))
                  .Error() == ErrorCode::InvalidArgument);
        REQUIRE(c.SetTracingMaxDistanceMode(
            VolumetricCloudTracingMaxDistanceMode::DistanceFromPointOfView));
        CHECK(c.TracingMaxDistanceMode() ==
              VolumetricCloudTracingMaxDistanceMode::DistanceFromPointOfView);

        CHECK(c.SetPlanetRadius(0.0f).Error() == ErrorCode::InvalidArgument);
        CHECK(c.SetPlanetRadius(VolumetricCloudComponent::MaxPlanetRadius * 2.0f).Error() ==
              ErrorCode::InvalidArgument);
        REQUIRE(c.SetPlanetRadius(VolumetricCloudComponent::MaxPlanetRadius));
        CHECK(c.PlanetRadius() == VolumetricCloudComponent::MaxPlanetRadius);
        REQUIRE(c.SetGroundAlbedo(Color(10, 20, 30, 255)));
        CHECK(c.GroundAlbedo() == Color(10, 20, 30, 255));

        CHECK(c.SetSkyLightCloudBottomOcclusion(1.5f).Error() == ErrorCode::InvalidArgument);
        REQUIRE(c.SetSkyLightCloudBottomOcclusion(1.0f));
        CHECK(c.SkyLightCloudBottomOcclusion() == 1.0f);
        CHECK(c.SetViewSampleCountScale(0.01f).Error() == ErrorCode::InvalidArgument);
        REQUIRE(c.SetReflectionViewSampleCountScale(VolumetricCloudComponent::MinSampleCountScale));
        CHECK(c.ReflectionViewSampleCountScale() == VolumetricCloudComponent::MinSampleCountScale);
        CHECK(c.SetShadowTracingDistance(0.0f).Error() == ErrorCode::InvalidArgument);
        CHECK(c.SetStopTracingTransmittanceThreshold(-0.1f).Error() == ErrorCode::InvalidArgument);
        CHECK(c.SetAerialPerspectiveMieScatteringFadeDistance(-1.0f).Error() ==
              ErrorCode::InvalidArgument);
        REQUIRE(c.SetAerialPerspectiveMieScatteringFadeDistance(3.0f));
        CHECK(c.AerialPerspectiveMieScatteringFadeDistance() == 3.0f);

        REQUIRE(c.SetHoldout(true) && c.SetRenderInMainPass(false) &&
                c.SetVisibleInRealTimeSkyCaptures(false) &&
                c.SetUsePerSampleAtmosphericLightTransmittance(true));
        CHECK(c.IsHoldout() && !c.RendersInMainPass() && !c.IsVisibleInRealTimeSkyCaptures() &&
              c.UsesPerSampleAtmosphericLightTransmittance());

        CHECK(c.SetWindVelocity(Vec3d(0.0, NAN, 0.0)).Error() == ErrorCode::InvalidArgument);
        REQUIRE(c.SetWindVelocity(Vec3d(-9000.0, 0.0, 25.0)));
        CHECK(c.WindVelocity() == Vec3d(-9000.0, 0.0, 25.0));
    }));
    REQUIRE(world.Shutdown());
}

} // namespace rocks::test
