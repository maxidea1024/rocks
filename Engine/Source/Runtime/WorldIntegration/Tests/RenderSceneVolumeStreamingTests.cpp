#include "RenderSceneTestSupport.h"

#include <Core/Math/MathUtility.h>
#include <RenderData/RenderSparseVolumeTextureStream.h>
#include <TestSupport/Test.h>
#include <World/Environment/HeterogeneousVolumeComponent.generated.h>
#include <World/Environment/HeterogeneousVolumeComponent.h>
#include <WorldIntegration/Rendering/SparseVolumeStreamingMip.h>

// 이종 볼륨의 SVT 소비 시험이다(Docs/Design/Renderer 47.5g절 6 — HV8b): 스트리밍 mip 식(가까운
// view, bias, 자르기, 직교, view 없음), 머티리얼의 첫 SVT를 잡아 해상도·프레임 배치를 같은 packet에
// 싣기, 요청 값과 flags, 머티리얼이 SVT를 잃거나 볼륨을 빼면 사용자를 놓기, 쓸 수 없는 SVT다.
namespace rocks::test {

namespace render_scene_volume_streaming_tests_file {

using namespace rocks::test::render_scene_test_support;

constexpr AssetId VolumeTexture{Guid{0x5253565354000000ull, 10}};
constexpr uint32 VolumeFrameCount = 3;
constexpr usize VolumeMipCount = 5;

bool NearMip(double value, double expected) noexcept {
    return math::Abs(value - expected) <= 1.0e-4;
}

// 원점에서 +x를 보는 90도, 폭 1920 view다(fovScreenSize 1920).
render::ViewDesc StreamingTestView() noexcept {
    render::ViewDesc view;
    view.id = render::ViewId{SlotHandle{0, 1}};
    view.nearPlane = 10.0f;
    view.horizontalFov = math::Pi<float> * 0.5f;
    view.renderSize = IntVec2(1920, 1080);
    view.bufferSize = IntVec2(1920, 1080);
    view.outputSize = IntVec2(1920, 1080);
    return view;
}

uint32 OneView(void*, World&, Span<render::ViewDesc> out) noexcept {
    out[0] = StreamingTestView();
    return 1;
}

// rig.Frame과 같되 view 하나를 싣는다.
bool FrameWithView(SceneRig& rig, RenderSceneFrame& frame) noexcept {
    (void)rig.arena.Reset();
    if (!rig.world->Tick(1.0 / 60.0)) {
        return false;
    }

    rig.connection->Update();
    return rig.connection->BuildFrame(rig.arena, &OneView, nullptr, frame).IsOk();
}

// 프레임 셋, mip 다섯인 SVT다. 첫 프레임은 비어서 mip이 하나뿐이고, 둘째 프레임부터 해상도와
// 변환이 다르다.
struct VolumeFixture {
    VolumeFixture() noexcept {
        for (uint32 index = 0; index < VolumeFrameCount; ++index) {
            frames[index].mips =
                Span<const render::RenderSparseVolumeMipPages>(mips, VolumeMipCount);
            placements[index].volumeResolution = IntVec3(64, 64, 64);
        }

        frames[0].mips = Span<const render::RenderSparseVolumeMipPages>(mips, 1);
        placements[1].volumeResolution = IntVec3(32, 48, 64);
        placements[1].transform.translation = Vec3d(8.0, 0.0, 0.0);
    }

    void Install(FakeResources& resources) noexcept {
        resources.svtDesc.volumeResolution = IntVec3(64, 64, 64);
        resources.svtDesc.frames =
            Span<const render::RenderSparseVolumeTextureFrameDesc>(frames, VolumeFrameCount);
        resources.svtPlacements =
            Span<const SparseVolumeTextureFramePlacement>(placements, VolumeFrameCount);
        resources.svtMipCount = static_cast<int32>(VolumeMipCount);
    }

    render::RenderSparseVolumeMipPages mips[VolumeMipCount];
    render::RenderSparseVolumeTextureFrameDesc frames[VolumeFrameCount];
    SparseVolumeTextureFramePlacement placements[VolumeFrameCount];
};

// 머티리얼을 쓰는 이종 볼륨을 더한다.
ObjectHandle AddVolume(SceneRig& rig) noexcept {
    const ObjectHandle volume = rig.AddLight<HeterogeneousVolumeComponent>();
    const auto set = rig.world->With<HeterogeneousVolumeComponent>(
        volume, [&rig](HeterogeneousVolumeComponent& value) noexcept -> Result<void> {
            SoftObjectRef<Object> reference(rig.allocator);
            if (auto assigned = reference.TryAssign(LightFunctionAsset, {}); !assigned) {
                return assigned;
            }

            return value.SetMaterial(reference);
        });
    return set ? volume : ObjectHandle{};
}

} // namespace render_scene_volume_streaming_tests_file

using namespace render_scene_volume_streaming_tests_file;

TEST(WorldIntegration_SparseVolumeStreamingMip) {
    const SparseVolumeStreamingView wide = SparseVolumeStreamingViewOf(StreamingTestView());
    CHECK(NearMip(wide.fovScreenSize, 1920.0));
    const Vec3d extent(100.0, 100.0, 100.0);
    const IntVec3 resolution(512, 256, 512);
    constexpr int32 Mips = 5;
    // 상자까지 1000 cm: 화면 폭 = 200 × 960 ÷ 1000 = 192 픽셀, mip = log2(256 ÷ 192). 옆 축은 상자
    // 안이라 −100씩 길이에 든다.
    const double distance = platform::PlatformMath::Sqrt(1000.0 * 1000.0 + 2.0 * 100.0 * 100.0);
    const double expected = platform::PlatformMath::Log2(256.0 * distance / (200.0 * 960.0));
    const Span<const SparseVolumeStreamingView> one(&wide, 1);
    const Vec3d center(1100.0, 0.0, 0.0);
    CHECK(NearMip(OptimalSparseVolumeStreamingMip(one, center, extent, resolution, Mips, 0.0f),
                  expected));
    CHECK(NearMip(OptimalSparseVolumeStreamingMip(one, center, extent, resolution, Mips, 1.0f),
                  expected + 1.0));
    CHECK(OptimalSparseVolumeStreamingMip(one, center, extent, resolution, Mips, -4.0f) == 0.0f);
    CHECK(OptimalSparseVolumeStreamingMip(one, Vec3d(1.0e6, 0.0, 0.0), extent, resolution, Mips,
                                          0.0f) == 4.0f);

    // 가장 자세한 view를 고르고, view가 없으면 가장 거친 mip이다.
    SparseVolumeStreamingView pair[2] = {wide, wide};
    pair[0].origin = Vec3d(-1.0e6, 0.0, 0.0);
    CHECK(NearMip(OptimalSparseVolumeStreamingMip(Span<const SparseVolumeStreamingView>(pair, 2),
                                                  center, extent, resolution, Mips, 0.0f),
                  expected));
    CHECK(OptimalSparseVolumeStreamingMip({}, center, extent, resolution, Mips, 0.0f) == 4.0f);
    CHECK(OptimalSparseVolumeStreamingMip(one, center, Vec3d(0.0, 0.0, 0.0), resolution, Mips,
                                          0.0f) == 4.0f);

    render::ViewDesc ortho = StreamingTestView();
    ortho.projection = render::ViewProjection::Orthographic;
    ortho.orthoWidth = 960.0f;
    CHECK(NearMip(SparseVolumeStreamingViewOf(ortho).fovScreenSize, 4.0));
}

TEST(WorldIntegration_RenderSceneVolumeStreamsMaterialTexture) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    VolumeFixture fixture;
    fixture.Install(rig.resources);
    FakeResources::Entry& material = rig.resources.Ensure(LightFunctionAsset);
    material.state = MaterialRenderState::Ready;
    material.firstVolume = VolumeTexture;
    const ObjectHandle volume = AddVolume(rig);
    REQUIRE(!volume.IsNull());

    // SVT가 올라오는 동안은 볼륨만 가고 요청이 없다.
    RenderSceneFrame frame;
    REQUIRE(FrameWithView(rig, frame));
    CHECK(rig.resources.Find(VolumeTexture)->users == 1);
    CHECK(frame.packets[0].changes.heterogeneousVolumeAdds.Size() == 1);
    CHECK(frame.packets[0].changes.sparseVolumeTextureRequests.IsEmpty());
    rig.connection->Commit(true);

    // Ready: 추가·요청·새 해상도가 같은 packet에 실린다(볼륨은 다시 만들지 않는다).
    rig.resources.Ensure(VolumeTexture).svtState = SparseVolumeTextureRenderState::Ready;
    REQUIRE(FrameWithView(rig, frame));
    const render::SceneChangeList& ready = frame.packets[0].changes;
    CHECK(ready.sparseVolumeTextureAdds.Size() == 1);
    REQUIRE(ready.sparseVolumeTextureRequests.Size() == 1);
    const render::RenderSparseVolumeTextureRequest first = ready.sparseVolumeTextureRequests[0];
    CHECK(first.frame == 0.0f && first.flags == 0);
    // 볼륨 안에 있는 view라 가장 자세한 mip에 CVar bias(기본 1)만 남는다.
    CHECK(first.mip >= 0.0f && first.mip <= 1.0f);
    CHECK(ready.heterogeneousVolumeAdds.IsEmpty() && ready.heterogeneousVolumeRemoves.IsEmpty());
    REQUIRE(ready.heterogeneousVolumeUpdates.Size() == 1);
    CHECK(ready.heterogeneousVolumeUpdates[0].desc.voxelResolution == IntVec3(64, 64, 64));
    rig.connection->Commit(true);

    // 프레임을 바꾸면 정수 프레임과 그 프레임의 해상도·변환이 한 packet이다.
    REQUIRE(rig.world->With<HeterogeneousVolumeComponent>(
        volume, [](HeterogeneousVolumeComponent& value) noexcept {
            return value.SetFrame(1.0f).IsOk() && value.SetStreamingMipBias(100.0f).IsOk() &&
                   value.SetIssueBlockingRequests(true).IsOk();
        }));
    REQUIRE(FrameWithView(rig, frame));
    const render::SceneChangeList& moved = frame.packets[0].changes;
    REQUIRE(moved.sparseVolumeTextureRequests.Size() == 1);
    CHECK(moved.sparseVolumeTextureRequests[0].frame == 1.0f);
    // 상한은 첫 프레임이 아니라 볼륨 전체의 mip 수다.
    CHECK(moved.sparseVolumeTextureRequests[0].mip == 4.0f);
    CHECK(moved.sparseVolumeTextureRequests[0].flags ==
          render::RenderSparseVolumeTextureRequestBlocking);
    CHECK(moved.sparseVolumeTextureRequests[0].instanceKey == first.instanceKey);
    const render::RenderHeterogeneousVolumeDesc* sent =
        !moved.heterogeneousVolumeAdds.IsEmpty()      ? &moved.heterogeneousVolumeAdds[0].desc
        : !moved.heterogeneousVolumeUpdates.IsEmpty() ? &moved.heterogeneousVolumeUpdates[0].desc
                                                      : nullptr;
    REQUIRE(sent != nullptr);
    CHECK(sent->sparseVolumeTextureFrame == 1);
    CHECK(sent->voxelResolution == IntVec3(32, 48, 64));
    CHECK(sent->instanceToLocal.m[12] == 8.0);
    rig.connection->Commit(true);

    // 숨긴 볼륨은 사용자를 놓고 요청하지 않는다.
    REQUIRE(rig.world->With<HeterogeneousVolumeComponent>(
        volume, [](HeterogeneousVolumeComponent& value) noexcept { value.SetVisibility(false); }));
    REQUIRE(FrameWithView(rig, frame));
    CHECK(frame.packets[0].changes.sparseVolumeTextureRequests.IsEmpty());
    CHECK(rig.connection->LiveSparseVolumeTextures() == 0);
    rig.connection->Commit(true);
}

TEST(WorldIntegration_RenderSceneVolumeDropsMissingTexture) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    VolumeFixture fixture;
    fixture.Install(rig.resources);
    FakeResources::Entry& material = rig.resources.Ensure(LightFunctionAsset);
    material.state = MaterialRenderState::Ready;
    material.firstVolume = VolumeTexture;
    rig.resources.Ensure(VolumeTexture).svtState = SparseVolumeTextureRenderState::Ready;
    const ObjectHandle volume = AddVolume(rig);
    REQUIRE(!volume.IsNull());
    RenderSceneFrame frame;
    REQUIRE(FrameWithView(rig, frame));
    CHECK(frame.packets[0].changes.sparseVolumeTextureRequests.Size() == 1);
    rig.connection->Commit(true);
    auto frames = rig.world->With<HeterogeneousVolumeComponent>(
        volume, [](HeterogeneousVolumeComponent& value) noexcept {
            return value.SparseVolumeTextureFrameCount();
        });
    CHECK(frames && frames.Value() == VolumeFrameCount);

    // SVT를 더는 쓸 수 없으면 컴포넌트가 SVT 없음이 되고 요청이 멈춘다.
    rig.resources.Ensure(VolumeTexture).svtState = SparseVolumeTextureRenderState::Failed;
    REQUIRE(FrameWithView(rig, frame));
    CHECK(frame.packets[0].changes.sparseVolumeTextureRequests.IsEmpty());
    rig.connection->Commit(true);
    frames = rig.world->With<HeterogeneousVolumeComponent>(
        volume, [](HeterogeneousVolumeComponent& value) noexcept {
            return value.SparseVolumeTextureFrameCount();
        });
    CHECK(frames && frames.Value() == 0);

    // 머티리얼이 SVT를 잃으면 사용자를 놓는다.
    material.firstVolume = AssetId{};
    REQUIRE(FrameWithView(rig, frame));
    CHECK(rig.connection->LiveSparseVolumeTextures() == 0);
    rig.connection->Commit(true);
}

} // namespace rocks::test
