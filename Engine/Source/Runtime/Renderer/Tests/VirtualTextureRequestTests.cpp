#include <Core/Memory/SystemAllocator.h>
#include <RenderData/SceneChangeList.h>
#include <Renderer/RenderMaterialTable.h>
#include <Renderer/RenderMeshTable.h>
#include <Renderer/RenderScene.h>
#include <Renderer/VirtualTextureDamage.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

#include "CapturedLogs.h"

// 게임이 부른 가상 텍스처의 다시 그리기와 미리 부르기를 장면이 받는 시험이다
// (Docs/Design/VirtualTexture 8.3–8.4절).
using namespace rocks;
using namespace rocks::render;
using renderer_test::CapturedLogs;

namespace virtual_texture_request_tests_file {

constexpr RenderVirtualTextureId RequestedTexture{AssetId{Guid{0x5251, 1}}};
constexpr RenderVirtualTextureVolumeId LiveVolume{SlotHandle{0, 1}};
constexpr RenderVirtualTextureVolumeId DeadVolume{SlotHandle{0, 2}};
constexpr char UnknownVolume[] =
    "Render virtual texture {Command} ignored: volume {Index}:{Generation} is not live";

Box<double> RequestBox() noexcept {
    return Box<double>(Vec3d(0.0, 0.0, 0.0), Vec3d(10.0, 10.0, 10.0));
}

struct RequestBench {
    RequestBench() noexcept {
        RenderVirtualTextureVolumeAdd volume;
        volume.id = LiveVolume;
        volume.desc.texture = RequestedTexture;
        volume.desc.order = 1;
        SceneChangeList changes;
        changes.virtualTextureVolumeAdds = Span<const RenderVirtualTextureVolumeAdd>(&volume, 1);
        ready = scene.VirtualTextureVolumes().Reserve(changes).IsOk();
        if (ready) {
            scene.VirtualTextureVolumes().Apply(changes);
        }
    }

    void Invalidate(const RenderVirtualTextureInvalidate& request) noexcept {
        SceneChangeList changes;
        changes.virtualTextureInvalidates = Span<const RenderVirtualTextureInvalidate>(&request, 1);
        scene.ApplyVirtualTextureRequests(changes);
    }

    // packet은 부르고 나면 사라진다.
    SharedPtr<VirtualTexturePreload> Preload(RenderVirtualTextureVolumeId volume) noexcept {
        auto state = SharedPtr<VirtualTexturePreload>::TryMake(allocator);
        if (!state) {
            return {};
        }

        auto source = SharedPtr<VirtualTexturePreloadSource>::TryMake(allocator, state.Value());
        if (!source) {
            return {};
        }

        const RenderVirtualTexturePreload request{volume, RequestBox(), 2, Move(source.Value())};
        SceneChangeList changes;
        changes.virtualTexturePreloads = Span<const RenderVirtualTexturePreload>(&request, 1);
        scene.ApplyVirtualTextureRequests(changes);
        return state.Value();
    }

    SystemAllocator allocator;
    test::NFailAllocator memory{allocator};
    RenderScene scene{memory, RenderSceneId{1, 1, 0}};
    bool ready = false;
};

} // namespace virtual_texture_request_tests_file

using namespace virtual_texture_request_tests_file;

// 먼저 정한 결과가 남는다. 결과 없이 버린 것은 실패다.
TEST(VirtualTexturePreload_SettlesOnce) {
    SystemAllocator allocator;
    auto state = SharedPtr<VirtualTexturePreload>::TryMake(allocator);
    REQUIRE(state);
    const SharedPtr<VirtualTexturePreload> preload = state.Value();
    CHECK(preload->State() == VirtualTexturePreloadState::Waiting);
    CHECK(preload->Error() == ErrorCode::None);
    {
        VirtualTexturePreloadSource source(preload);
        CHECK(source.IsWaiting());
        source.Fail(ErrorCode::CapacityExceeded);
        CHECK(!source.IsWaiting());
        source.Finish();
        preload->Cancel();
    }

    CHECK(preload->State() == VirtualTexturePreloadState::Failed);
    CHECK(preload->Error() == ErrorCode::CapacityExceeded);

    auto dropped = SharedPtr<VirtualTexturePreload>::TryMake(allocator);
    auto finished = SharedPtr<VirtualTexturePreload>::TryMake(allocator);
    auto cancelled = SharedPtr<VirtualTexturePreload>::TryMake(allocator);
    REQUIRE(dropped && finished && cancelled);
    {
        VirtualTexturePreloadSource first(dropped.Value());
        VirtualTexturePreloadSource second(finished.Value());
        VirtualTexturePreloadSource third(cancelled.Value());
        second.Finish();
        cancelled.Value()->Cancel();
        CHECK(!third.IsWaiting());
    }

    CHECK(dropped.Value()->State() == VirtualTexturePreloadState::Failed);
    CHECK(dropped.Value()->Error() == ErrorCode::NotFound);
    CHECK(finished.Value()->State() == VirtualTexturePreloadState::Done);
    CHECK(cancelled.Value()->State() == VirtualTexturePreloadState::Cancelled);
    CHECK(cancelled.Value()->Error() == ErrorCode::None);
}

TEST(VirtualTextureRequests_InvalidatesBecomeDamage) {
    RequestBench bench;
    CapturedLogs captured;
    LogInstallScope installed(captured.logs);
    REQUIRE(bench.ready);
    bench.Invalidate({LiveVolume, RequestBox(), false, VirtualTextureInvalidatePriority::High});
    bench.Invalidate({LiveVolume, {}, true, VirtualTextureInvalidatePriority::Normal});
    const Span<const VirtualTextureDamage::Texture> textures =
        bench.scene.PendingVirtualTextureDamage().Textures();
    REQUIRE(textures.Size() == 1);
    CHECK(textures[0].texture == RequestedTexture);
    CHECK(textures[0].Boxes(true).Size() == 1 && textures[0].all[0] && !textures[0].all[1]);

    bench.scene.PendingVirtualTextureDamage().Clear();
    bench.Invalidate({DeadVolume, RequestBox(), false, VirtualTextureInvalidatePriority::Normal});
    CHECK(bench.scene.PendingVirtualTextureDamage().IsEmpty());
    CHECK(captured.Count(LogLevel::Error, UnknownVolume) == 1);

    // 다시 그리기는 장면의 그림을 바꾼다. 미리 부르기는 아니다.
    const RenderVirtualTextureInvalidate invalidate{LiveVolume, RequestBox()};
    SceneChangeList changes;
    changes.virtualTextureInvalidates = Span<const RenderVirtualTextureInvalidate>(&invalidate, 1);
    CHECK(HasSceneChanges(changes));
    const RenderVirtualTexturePreload preload;
    changes = SceneChangeList{};
    changes.virtualTexturePreloads = Span<const RenderVirtualTexturePreload>(&preload, 1);
    CHECK(!HasSceneChanges(changes));
}

TEST(VirtualTextureRequests_PreloadsWaitInTheScene) {
    RequestBench bench;
    CapturedLogs captured;
    LogInstallScope installed(captured.logs);
    REQUIRE(bench.ready);
    const auto unknown = bench.Preload(DeadVolume);
    REQUIRE(unknown);
    CHECK(unknown->Error() == ErrorCode::NotFound);
    CHECK(captured.Count(LogLevel::Error, UnknownVolume) == 1);

    const auto kept = bench.Preload(LiveVolume);
    REQUIRE(kept);
    CHECK(kept->State() == VirtualTexturePreloadState::Waiting);
    REQUIRE(bench.scene.PendingVirtualTexturePreloads().Size() == 1);
    CHECK(bench.scene.PendingVirtualTexturePreloads()[0].texture == RequestedTexture);
    CHECK(bench.scene.PendingVirtualTexturePreloads()[0].level == 2);

    // 취소한 것은 다음 적용이 버린다. 상한을 넘으면 바로 실패한다.
    kept->Cancel();
    for (usize index = 0; index < RenderScene::MaxPendingVirtualTexturePreloads; ++index) {
        const auto waiting = bench.Preload(LiveVolume);
        REQUIRE(waiting);
        CHECK(waiting->State() == VirtualTexturePreloadState::Waiting);
    }

    const auto refused = bench.Preload(LiveVolume);
    REQUIRE(refused);
    CHECK(refused->Error() == ErrorCode::CapacityExceeded);

    bench.scene.FailVirtualTexturePreloads(ErrorCode::Unsupported);
    CHECK(bench.scene.PendingVirtualTexturePreloads().IsEmpty());
    const auto last = bench.Preload(LiveVolume);
    REQUIRE(last);
    bench.scene.FailVirtualTexturePreloads(ErrorCode::Unsupported);
    CHECK(last->Error() == ErrorCode::Unsupported);
}

TEST(VirtualTextureRequests_PreloadsFailWithoutMemory) {
    RequestBench bench;
    REQUIRE(bench.ready);
    bench.memory.FailFromAttempt(1);
    const auto preload = bench.Preload(LiveVolume);
    bench.memory.DisableFailure();
    REQUIRE(preload);
    CHECK(preload->Error() == ErrorCode::OutOfMemory);
}
