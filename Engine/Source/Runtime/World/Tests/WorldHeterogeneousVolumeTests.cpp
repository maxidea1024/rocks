#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Environment/HeterogeneousVolume.generated.h>
#include <World/Environment/HeterogeneousVolume.h>
#include <World/Environment/HeterogeneousVolumeComponent.generated.h>
#include <World/Environment/HeterogeneousVolumeComponent.h>
#include <World/Level.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <float.h>

// 이종 볼륨 컴포넌트 시험이다(Docs/Design/Renderer 47.5a절 HV1): UE 기본값, setter 범위(해상도 1
// 미만·계수 0 이하·NaN은 InvalidArgument — 값 그대로), bounds(반 크기 = 해상도 ÷ 2, pivot이면
// 중심 0, FrameTransform·world 변환), Actor root.
namespace rocks::test {

namespace world_heterogeneous_volume_tests_file {

struct VolumeFixture {
    VolumeFixture() noexcept : types(allocator), modules(types, allocator) {
        registered = RegisterWorldTypes(modules).IsOk();
        WorldDesc desc;
        desc.name = "HeterogeneousVolume";
        desc.context = {0x4856544553543031ull, 1};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (created) {
            world = Move(created.Value());
        }
    }

    ~VolumeFixture() {
        world.Reset();
        CHECK(modules.Unregister().IsOk());
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    bool registered = false;
    UniquePtr<World> world;
};

bool NearVolume(double value, double expected) noexcept {
    return math::Abs(value - expected) <= 1.0e-9;
}

bool NearVolumeVector(const Vec3d& value, double x, double y, double z) noexcept {
    return NearVolume(value.x, x) && NearVolume(value.y, y) && NearVolume(value.z, z);
}

} // namespace world_heterogeneous_volume_tests_file

using namespace world_heterogeneous_volume_tests_file;

TEST(World_HeterogeneousVolumeComponent) {
    VolumeFixture fixture;
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    const Transform placed(Quatd::Identity(), Vec3d(10.0, 20.0, 30.0), Vec3d(1.0, 1.0, 1.0));
    auto actor = world.SpawnActor<HeterogeneousVolume>(SpawnParams::At(placed));
    REQUIRE(actor);
    auto root =
        world.With<HeterogeneousVolume>(actor.Value(), [](HeterogeneousVolume& value) noexcept {
            return value.HeterogeneousVolumeComponentHandle();
        });
    REQUIRE(root && !root.Value().IsNull());
    CHECK(world.With<HeterogeneousVolumeComponent>(
        root.Value(), [](HeterogeneousVolumeComponent& c) noexcept {
            // UE 기본값(HeterogeneousVolumeComponent.cpp 생성자)이다.
            CHECK(c.VolumeResolution() == IntVec3(128, 128, 128));
            CHECK(c.FrameRate() == 24.0f && c.Frame() == 0.0f);
            CHECK(c.StepFactor() == 1.0f && c.ShadowStepFactor() == 2.0f);
            CHECK(c.ShadowBiasFactor() == 0.5f && c.LightingDownsampleFactor() == 2.0f);
            CHECK(c.StreamingMipBias() == 0.0f && !c.IsPivotAtCentroid());
            CHECK(c.Material().asset.IsNull());

            // bounds: pivot이 아니면 격자 모서리가 원점이다(중심 = 반 크기).
            CHECK(NearVolumeVector(c.Bounds().origin, 74.0, 84.0, 94.0));
            CHECK(NearVolumeVector(c.Bounds().boxExtent, 64.0, 64.0, 64.0));
            REQUIRE(c.SetPivotAtCentroid(true));
            CHECK(NearVolumeVector(c.Bounds().origin, 10.0, 20.0, 30.0));
            REQUIRE(c.SetVolumeResolution(IntVec3(32, 64, 16)));
            CHECK(NearVolumeVector(c.Bounds().boxExtent, 16.0, 32.0, 8.0));
            // FrameTransform이 격자를 옮기고 늘린다(world는 그 뒤).
            const Transform frame(Quatd::Identity(), Vec3d(5.0, 0.0, 0.0), Vec3d(2.0, 1.0, 1.0));
            REQUIRE(c.SetFrameTransform(frame));
            CHECK(NearVolumeVector(c.Bounds().origin, 15.0, 20.0, 30.0));
            CHECK(NearVolumeVector(c.Bounds().boxExtent, 32.0, 32.0, 8.0));

            // 범위 밖은 거부하고 값이 그대로다.
            CHECK(c.SetVolumeResolution(IntVec3(0, 1, 1)).Error() == ErrorCode::InvalidArgument);
            CHECK(c.VolumeResolution() == IntVec3(32, 64, 16));
            CHECK(c.SetStepFactor(0.0f).Error() == ErrorCode::InvalidArgument);
            CHECK(c.SetShadowStepFactor(-1.0f).Error() == ErrorCode::InvalidArgument);
            CHECK(c.SetShadowBiasFactor(NAN).Error() == ErrorCode::InvalidArgument);
            CHECK(c.SetLightingDownsampleFactor(0.0f).Error() == ErrorCode::InvalidArgument);
            CHECK(c.SetFrameRate(-1.0f).Error() == ErrorCode::InvalidArgument);
            CHECK(c.SetStreamingMipBias(NAN).Error() == ErrorCode::InvalidArgument);
            CHECK(c.StepFactor() == 1.0f && c.ShadowStepFactor() == 2.0f);
            CHECK(c.ShadowBiasFactor() == 0.5f && c.LightingDownsampleFactor() == 2.0f);
            CHECK(c.FrameRate() == 24.0f && c.StreamingMipBias() == 0.0f);
            // 받아들이는 값이다(frame rate 0은 정지, mip bias는 음수도 된다).
            REQUIRE(c.SetStepFactor(0.25f) && c.SetFrameRate(0.0f) && c.SetStreamingMipBias(-2.0f));
            CHECK(c.StepFactor() == 0.25f && c.FrameRate() == 0.0f);
            CHECK(c.StreamingMipBias() == -2.0f);
            // 유한하지 않은 FrameTransform은 거부한다.
            Transform broken = frame;
            broken.translation.x = INFINITY;
            CHECK(c.SetFrameTransform(broken).Error() == ErrorCode::InvalidArgument);
            CHECK(c.FrameTransform().translation.x == 5.0);
        }));
    REQUIRE(world.Shutdown());
}

} // namespace rocks::test
