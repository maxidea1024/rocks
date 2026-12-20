#include "RenderSceneTestSupport.h"

#include <Base/NumericLimits.h>
#include <Core/Time/GameClock.h>
#include <RenderData/RenderSparseVolumeTextureStream.h>
#include <TestSupport/Test.h>

// SVT 장면 연결 시험이다(Docs/Design/Renderer 48.9절 10 — SVT3b): 사용자 수와 렌더러 id, 자원이
// Ready가 된 뒤 첫 packet의 추가(desc 값 복사)와 소스 참조(실음·거부), 거부된 packet의 다시 싣기,
// 요청 API(인자 오류·사용자 없음·추가 전 요청 버림·게임 시계·Commit에서 지움), 마지막 Unuse의
// 제거(거부되면 다시, 받아들여진 뒤 lane 표지가 도달하면 자원 놓기), 보내지 않은 SVT의 바로 놓기다.
namespace rocks::test {

namespace render_scene_sparse_volume_texture_tests_file {

using namespace rocks::test::render_scene_test_support;

constexpr AssetId SvtAsset{Guid{0x5253535654000000ull, 10}};
constexpr AssetId UnusedSvtAsset{Guid{0x5253535654000000ull, 11}};

} // namespace render_scene_sparse_volume_texture_tests_file

using namespace render_scene_sparse_volume_texture_tests_file;

TEST(WorldIntegration_RenderSceneSparseVolumeTextures) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    auto used = rig.connection->UseSparseVolumeTexture(SvtAsset);
    REQUIRE(used);
    const render::RenderSparseVolumeTextureId id = used.Value();
    CHECK(!id.IsNull());
    auto again = rig.connection->UseSparseVolumeTexture(SvtAsset);
    REQUIRE(again);
    CHECK(again.Value() == id);
    CHECK(rig.connection->LiveSparseVolumeTextures() == 1);
    CHECK(rig.resources.Find(SvtAsset)->users == 1);
    CHECK(rig.connection->UseSparseVolumeTexture(AssetId{}).Error() == ErrorCode::InvalidArgument);

    // 요청 인자 오류·사용자 없는 SVT.
    constexpr uint8 Rate = render::RenderSparseVolumeTextureRequestHasFrameRate;
    const float infinity = NumericLimits<float>::Max() * 2.0f;
    CHECK(rig.scene->RequestSparseVolumeTexture(AssetId{}, 1, 24.0f, 0.0f, 0.0f, Rate).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(rig.scene->RequestSparseVolumeTexture(SvtAsset, 1, 24.0f, infinity, 0.0f, Rate).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(
        rig.scene->RequestSparseVolumeTexture(UnusedSvtAsset, 1, 24.0f, 0.0f, 0.0f, Rate).Error() ==
        ErrorCode::NotFound);

    // 자원이 Loading이면 추가가 없고 그 프레임 요청은 버려진다.
    REQUIRE(rig.scene->RequestSparseVolumeTexture(SvtAsset, 7, 24.0f, 1.5f, 0.25f, Rate));
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets.Size() == 1);
    CHECK(frame.packets[0].changes.sparseVolumeTextureAdds.IsEmpty());
    CHECK(frame.packets[0].changes.sparseVolumeTextureRequests.IsEmpty());
    rig.connection->Commit(true);
    CHECK(rig.resources.Find(SvtAsset)->svtAddsSent == 0);

    // Ready: 첫 packet에 추가(desc 값)·요청(id·게임 시계)이 실리고 소스 참조가 하나 더해진다.
    rig.resources.Ensure(SvtAsset).svtState = SparseVolumeTextureRenderState::Ready;
    rig.resources.svtDesc.streamingPoolSizeFactor = 2.0f;
    const double requestTime = rig.world->Clock().GameTimeSeconds();
    REQUIRE(rig.scene->RequestSparseVolumeTexture(SvtAsset, 7, 24.0f, 2.5f, 0.25f, Rate));
    REQUIRE(rig.Frame(frame));
    const render::SceneChangeList& added = frame.packets[0].changes;
    REQUIRE(added.sparseVolumeTextureAdds.Size() == 1);
    CHECK(added.sparseVolumeTextureAdds[0].id == id);
    CHECK(added.sparseVolumeTextureAdds[0].desc.streamingPoolSizeFactor == 2.0f);
    REQUIRE(added.sparseVolumeTextureRequests.Size() == 1);
    const render::RenderSparseVolumeTextureRequest& request = added.sparseVolumeTextureRequests[0];
    CHECK(request.id == id && request.instanceKey == 7 && request.flags == Rate);
    CHECK(request.frameRate == 24.0f && request.frame == 2.5f && request.mip == 0.25f);
    CHECK(request.time == requestTime);
    CHECK(rig.resources.Find(SvtAsset)->svtAddsSent == 1);

    // 거부: 참조를 되돌리고 다음 packet에 추가를 다시 싣는다(요청은 지워졌다).
    rig.connection->Commit(false);
    CHECK(rig.resources.Find(SvtAsset)->svtAddsUnsent == 1);
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.sparseVolumeTextureAdds.Size() == 1);
    CHECK(frame.packets[0].changes.sparseVolumeTextureRequests.IsEmpty());
    CHECK(rig.resources.Find(SvtAsset)->svtAddsSent == 2);
    rig.connection->Commit(true);
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.sparseVolumeTextureAdds.IsEmpty());
    rig.connection->Commit(true);
    CHECK(rig.resources.Find(SvtAsset)->svtAddsSent == 2);
    CHECK(rig.resources.Find(SvtAsset)->svtAddsUnsent == 1);

    // 추가 뒤 요청은 그대로 실린다(blocking).
    constexpr uint8 Blocking = render::RenderSparseVolumeTextureRequestBlocking;
    REQUIRE(rig.scene->RequestSparseVolumeTexture(SvtAsset, 9, 0.0f, 0.0f, 1.0f, Blocking));
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.sparseVolumeTextureRequests.Size() == 1);
    CHECK(frame.packets[0].changes.sparseVolumeTextureRequests[0].flags == Blocking);
    CHECK(frame.packets[0].changes.sparseVolumeTextureRequests[0].instanceKey == 9);
    rig.connection->Commit(true);

    // 마지막 Unuse: 제거를 싣고(거부되면 다시), 받아들여진 뒤 표지가 도달하면 자원을 놓는다.
    rig.connection->UnuseSparseVolumeTexture(SvtAsset);
    CHECK(rig.connection->LiveSparseVolumeTextures() == 1);
    rig.connection->UnuseSparseVolumeTexture(SvtAsset);
    CHECK(rig.connection->LiveSparseVolumeTextures() == 0);
    CHECK(rig.connection->PendingReleases() == 1);
    CHECK(rig.scene->RequestSparseVolumeTexture(SvtAsset, 1, 24.0f, 0.0f, 0.0f, Rate).Error() ==
          ErrorCode::NotFound);
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.sparseVolumeTextureRemoves.Size() == 1);
    CHECK(frame.packets[0].changes.sparseVolumeTextureRemoves[0] == id);
    rig.connection->Commit(false);
    CHECK(rig.connection->PendingReleases() == 1);
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.sparseVolumeTextureRemoves.Size() == 1);
    rig.connection->Commit(true);
    CHECK(rig.resources.Find(SvtAsset)->releases == 0);
    REQUIRE(rig.Settle());
    rig.connection->Update();
    CHECK(rig.connection->PendingReleases() == 0);
    CHECK(rig.resources.Find(SvtAsset)->releases == 1);

    // 다시 쓰면 index는 같고 generation이 다른 id다. 보내기 전에 놓으면 바로 놓는다.
    auto reused = rig.connection->UseSparseVolumeTexture(SvtAsset);
    REQUIRE(reused);
    CHECK(reused.Value().slot.index == id.slot.index && !(reused.Value() == id));
    rig.connection->UnuseSparseVolumeTexture(SvtAsset);
    CHECK(rig.connection->PendingReleases() == 0);
    CHECK(rig.resources.Find(SvtAsset)->releases == 2);
    CHECK(rig.resources.Find(SvtAsset)->svtAddsSent == 2);
}

// 월드가 없을 때 SVT 제거만 남으면 관리용 장면 packet 하나에 싣는다.
TEST(WorldIntegration_RenderSceneSparseVolumeTextureHousekeeping) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    rig.resources.Ensure(SvtAsset).svtState = SparseVolumeTextureRenderState::Ready;
    auto used = rig.connection->UseSparseVolumeTexture(SvtAsset);
    REQUIRE(used);
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.sparseVolumeTextureAdds.Size() == 1);
    rig.connection->Commit(true);

    rig.world.Reset();
    rig.scene = nullptr;
    CHECK(rig.connection->WorldCount() == 0);
    rig.connection->UnuseSparseVolumeTexture(SvtAsset);
    (void)rig.arena.Reset();
    REQUIRE(rig.connection->BuildFrame(rig.arena, nullptr, nullptr, frame));
    REQUIRE(frame.packets.Size() == 1);
    CHECK(frame.packets[0].scene.index == 0);
    REQUIRE(frame.packets[0].changes.sparseVolumeTextureRemoves.Size() == 1);
    CHECK(frame.packets[0].changes.sparseVolumeTextureRemoves[0] == used.Value());
    CHECK(frame.packets[0].changes.sparseVolumeTextureAdds.IsEmpty());
    rig.connection->Commit(true);
    REQUIRE(rig.Settle());
    rig.connection->Update();
    CHECK(rig.resources.Find(SvtAsset)->releases == 1);
}

} // namespace rocks::test
