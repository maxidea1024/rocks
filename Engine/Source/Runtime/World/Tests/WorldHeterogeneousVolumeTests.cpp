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
// 중심 0, FrameTransform·world 변환), Actor root. SVT 소비(47.5g절 HV8a): 정보 적용·프레임 값·
// 애니메이션 tick·SVT가 있을 때의 setter 자르기·정수 프레임.
namespace rocks::test {

namespace world_heterogeneous_volume_tests_file {

struct HvVolumeFixture {
    HvVolumeFixture() noexcept : types(allocator), modules(types, allocator) {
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

    ~HvVolumeFixture() {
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

bool NearFrame(float value, float expected) noexcept {
    return math::Abs(value - expected) <= 1.0e-4f;
}

AssetId VolumeSvtId(const char* text) noexcept {
    auto parsed = AssetId::TryParse(StringView(text));
    return parsed ? parsed.Value() : AssetId{};
}

} // namespace world_heterogeneous_volume_tests_file

using namespace world_heterogeneous_volume_tests_file;

TEST(World_HeterogeneousVolumeComponent) {
    HvVolumeFixture fixture;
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

TEST(World_HeterogeneousVolumeSparseVolumeTexture) {
    HvVolumeFixture fixture;
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto actor = world.SpawnActor<HeterogeneousVolume>(SpawnParams::At(Transform::Identity()));
    REQUIRE(actor);
    auto root =
        world.With<HeterogeneousVolume>(actor.Value(), [](HeterogeneousVolume& value) noexcept {
            return value.HeterogeneousVolumeComponentHandle();
        });
    REQUIRE(root && !root.Value().IsNull());
    const ObjectHandle volume = root.Value();
    const AssetId first = VolumeSvtId("00000000-0000-4000-8000-000000000001");
    const AssetId second = VolumeSvtId("00000000-0000-4000-8000-000000000002");
    REQUIRE(!first.IsNull() && !second.IsNull());

    CHECK(world.With<HeterogeneousVolumeComponent>(
        volume, [&](HeterogeneousVolumeComponent& c) noexcept {
            // 정수 프레임은 0 쪽 버림, 나타낼 수 없는 값은 −1이다(47.5g절 2).
            using Component = HeterogeneousVolumeComponent;
            CHECK(Component::SparseVolumeTextureFrameIndex(2.9f) == 2);
            CHECK(Component::SparseVolumeTextureFrameIndex(-0.5f) == 0);
            CHECK(Component::SparseVolumeTextureFrameIndex(-1.5f) == -1);
            CHECK(Component::SparseVolumeTextureFrameIndex(3.0e9f) == -1);
            CHECK(Component::SparseVolumeTextureFrameIndex(-3.0e9f) == -1);
            CHECK(Component::SparseVolumeTextureFrameIndex(NAN) == -1);

            // SVT가 없으면 setter는 자르지 않고 tick이 꺼져 있다(UE와 같다).
            CHECK(!c.IsTickEnabled() && c.SparseVolumeTextureFrameCount() == 0);
            REQUIRE(c.SetFrame(7.5f) && c.SetStartFrame(3.0f) && c.SetEndFrame(-2.0f));
            CHECK(c.Frame() == 7.5f && c.StartFrame() == 3.0f && c.EndFrame() == -2.0f);
            CHECK(
                c.ApplySparseVolumeTextureFrame(IntVec3(1, 1, 1), Transform::Identity()).Error() ==
                ErrorCode::WrongContext);
            // null 적용은 SVT가 없으면 아무것도 하지 않는다.
            REQUIRE(c.ApplySparseVolumeTexture(nullptr));
            CHECK(c.Frame() == 7.5f && c.StartFrame() == 3.0f);

            // 잘못된 정보는 거부하고 바뀌지 않는다.
            HeterogeneousVolumeSparseVolumeInfo info;
            info.volumeResolution = IntVec3(32, 16, 8);
            info.frameCount = 4;
            CHECK(c.ApplySparseVolumeTexture(&info).Error() == ErrorCode::InvalidArgument);
            info.sparseVolumeTexture = first;
            info.frameCount = 0;
            CHECK(c.ApplySparseVolumeTexture(&info).Error() == ErrorCode::InvalidArgument);
            info.frameCount = 4;
            info.volumeResolution = IntVec3(32, 0, 8);
            CHECK(c.ApplySparseVolumeTexture(&info).Error() == ErrorCode::InvalidArgument);
            CHECK(c.SparseVolumeTextureFrameCount() == 0 && c.Frame() == 7.5f);

            // 적용: 해상도·Start 0·End 3·Frame 자르기·tick 켬(UE OnSparseVolumeTextureChanged).
            info.volumeResolution = IntVec3(32, 16, 8);
            REQUIRE(c.ApplySparseVolumeTexture(&info));
            CHECK(c.SparseVolumeTexture() == first && c.SparseVolumeTextureFrameCount() == 4);
            CHECK(c.VolumeResolution() == IntVec3(32, 16, 8));
            CHECK(c.StartFrame() == 0.0f && c.EndFrame() == 3.0f && c.Frame() == 3.0f);
            CHECK(c.IsTickEnabled());
            CHECK(NearVolumeVector(c.Bounds().boxExtent, 16.0, 8.0, 4.0));
            // SVT가 해상도를 정한다(47.5g절 5).
            CHECK(c.SetVolumeResolution(IntVec3(64, 64, 64)).Error() == ErrorCode::WrongContext);
            CHECK(c.VolumeResolution() == IntVec3(32, 16, 8));

            // 같은 SVT는 무시한다(해상도·프레임 수가 달라도 — UE PreviousSVT 비교).
            REQUIRE(c.SetFrame(1.0f));
            HeterogeneousVolumeSparseVolumeInfo same = info;
            same.frameCount = 9;
            same.volumeResolution = IntVec3(2, 2, 2);
            REQUIRE(c.ApplySparseVolumeTexture(&same));
            CHECK(c.SparseVolumeTextureFrameCount() == 4 && c.Frame() == 1.0f);
            CHECK(c.VolumeResolution() == IntVec3(32, 16, 8));

            // setter 자르기(UE PostEditChangeProperty).
            REQUIRE(c.SetFrame(9.0f));
            CHECK(c.Frame() == 3.0f);
            REQUIRE(c.SetFrame(-4.0f));
            CHECK(c.Frame() == 0.0f);
            REQUIRE(c.SetEndFrame(10.0f));
            CHECK(c.EndFrame() == 3.0f);
            REQUIRE(c.SetEndFrame(2.0f) && c.SetFrame(2.5f));
            CHECK(c.EndFrame() == 2.0f && c.Frame() == 2.0f);
            REQUIRE(c.SetStartFrame(-1.0f));
            CHECK(c.StartFrame() == 0.0f);
            REQUIRE(c.SetStartFrame(5.0f));
            CHECK(c.StartFrame() == 2.0f && c.Frame() == 2.0f);
            REQUIRE(c.SetEndFrame(1.0f));
            // End는 [Start, 프레임 수 − 1]이다(Start 2 → End 2).
            CHECK(c.EndFrame() == 2.0f);
            CHECK(c.SetFrame(INFINITY).Error() == ErrorCode::InvalidArgument);

            // 프레임 값: 해상도·변환(다르면 bounds가 바뀐다), 잘못된 값 거부.
            const Transform shifted(Quatd::Identity(), Vec3d(4.0, 0.0, 0.0), Vec3d(1.0, 1.0, 1.0));
            REQUIRE(c.ApplySparseVolumeTextureFrame(IntVec3(16, 16, 16), shifted));
            CHECK(c.VolumeResolution() == IntVec3(16, 16, 16));
            CHECK(c.FrameTransform().translation.x == 4.0);
            CHECK(NearVolumeVector(c.Bounds().origin, 12.0, 8.0, 8.0));
            CHECK(c.ApplySparseVolumeTextureFrame(IntVec3(0, 1, 1), shifted).Error() ==
                  ErrorCode::InvalidArgument);

            // 다른 SVT는 다시 적용한다(Start·End를 새 프레임 수로).
            REQUIRE(c.SetStartFrame(0.0f) && c.SetFrame(1.0f));
            HeterogeneousVolumeSparseVolumeInfo next;
            next.sparseVolumeTexture = second;
            next.volumeResolution = IntVec3(8, 8, 8);
            next.frameCount = 6;
            REQUIRE(c.ApplySparseVolumeTexture(&next));
            CHECK(c.SparseVolumeTexture() == second && c.EndFrame() == 5.0f);
            CHECK(c.Frame() == 1.0f && c.VolumeResolution() == IntVec3(8, 8, 8));
        }));

    // 애니메이션 tick(UE TickComponent): 재생은 Δt × 속도, 반복은 [Start, End] 감기.
    REQUIRE(world.BeginPlay());
    REQUIRE(world.With<HeterogeneousVolumeComponent>(
        volume, [](HeterogeneousVolumeComponent& c) noexcept {
            return c.SetFrameRate(10.0f) && c.SetPlaying(true) && c.SetLooping(true) &&
                   c.SetFrame(4.5f);
        }));
    REQUIRE(world.Tick(0.1));
    REQUIRE(world.Tick(0.1));
    // 4.5 + 2 = 6.5 → fmod(6.5, 6) = 0.5다.
    CHECK(world.With<HeterogeneousVolumeComponent>(
        volume, [](HeterogeneousVolumeComponent& c) noexcept {
            CHECK(NearFrame(c.Frame(), 0.5f));
            // 반복이 아니면 End에서 멈춘다.
            CHECK(c.SetLooping(false) && c.SetFrame(4.5f));
        }));
    REQUIRE(world.Tick(0.1));
    REQUIRE(world.Tick(0.1));
    CHECK(world.With<HeterogeneousVolumeComponent>(volume,
                                                   [](HeterogeneousVolumeComponent& c) noexcept {
                                                       CHECK(c.Frame() == 5.0f);
                                                       // 재생하지 않으면 값을 자르기만 한다(음수
                                                       // 시작도 [Start, End]로).
                                                       CHECK(c.SetPlaying(false));
                                                   }));
    REQUIRE(world.Tick(0.1));
    CHECK(world.With<HeterogeneousVolumeComponent>(
        volume, [](HeterogeneousVolumeComponent& c) noexcept {
            CHECK(c.Frame() == 5.0f);
            // 재생하지 않아도 반복이면 [Start, End]로 감는다.
            CHECK(c.SetStartFrame(2.0f) && c.SetLooping(true));
            CHECK(c.Frame() == 5.0f);
        }));
    REQUIRE(world.Tick(0.1));
    CHECK(world.With<HeterogeneousVolumeComponent>(
        volume, [](HeterogeneousVolumeComponent& c) noexcept {
            // range = 5 − 2 + 1 = 4, fmod(5 − 2, 4) + 2 = 5다.
            CHECK(NearFrame(c.Frame(), 5.0f));
            // null 적용은 Frame·Start·End를 0으로 하고 tick을 끈다(해상도는 그대로).
            REQUIRE(c.ApplySparseVolumeTexture(nullptr));
            CHECK(c.Frame() == 0.0f && c.StartFrame() == 0.0f && c.EndFrame() == 0.0f);
            CHECK(c.SparseVolumeTexture().IsNull() && !c.IsTickEnabled());
            CHECK(c.VolumeResolution() == IntVec3(8, 8, 8));
            CHECK(c.SetVolumeResolution(IntVec3(4, 4, 4)));
        }));
    REQUIRE(world.Shutdown());
}

} // namespace rocks::test
