#include "RenderSceneTestSupport.h"

#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Time/GameClock.h>
#include <RenderData/RenderSparseVolumeTextureStream.h>
#include <TestSupport/NFailAllocator.h>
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
constexpr AssetId SecondSvtAsset{Guid{0x5253535654000000ull, 12}};
constexpr AssetId SecondMaterial{Guid{0x5253535654000000ull, 13}};

// material을 Ready로 두고 SVT 표 칸을 정한다.
void ReadyWithVolumes(FakeResources& resources, AssetId material,
                      Span<const AssetId> volumes) noexcept {
    FakeResources::Entry& entry = resources.Ensure(material);
    entry.state = MaterialRenderState::Ready;
    entry.volumeCount = volumes.Size();
    for (usize index = 0; index < volumes.Size(); ++index) {
        entry.volumes[index] = volumes[index];
    }
}

// 렌더 장면 Warning·Error 수를 센다(이 범위 동안 Log::*가 여기로 간다).
struct ConnectionLogs {
    ConnectionLogs() noexcept : logs(logAllocator, Config()), installed(logs) {
        started = logs.Start().IsOk() && logs.AddSink(sink).IsOk();
    }

    static LogSystemConfig Config() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Warning;
        return config;
    }

    uint32 Warnings() noexcept {
        (void)logs.Pump();
        return sink.warnings;
    }

    uint32 Errors() noexcept {
        (void)logs.Pump();
        return sink.errors;
    }

    class Sink final : public RuntimeLogSink {
    public:
        Result<void> Write(const LogEvent& event) noexcept override {
            if (event.category == StringView("WorldIntegration.RenderScene")) {
                warnings += event.level == LogLevel::Warning ? 1u : 0u;
                errors += event.level == LogLevel::Error ? 1u : 0u;
            }

            return Result<void>::Success();
        }

        uint32 warnings = 0;
        uint32 errors = 0;
    };

    Sink sink;
    SystemAllocator logAllocator;
    LogSystem logs;
    LogInstallScope installed;
    bool started = false;
};

// 기본 머티리얼을 실은 첫 프레임을 받아들인다(뒤 프레임은 시험이 더한 것만 싣는다).
bool Prime(SceneRig& rig) noexcept {
    RenderSceneFrame frame;
    if (!rig.Frame(frame)) {
        return false;
    }

    rig.connection->Commit(true);
    return true;
}

// 받아들인 뒤 lane 표지를 기다려 Retiring 항목을 놓는다.
bool Accept(SceneRig& rig) noexcept {
    rig.connection->Commit(true);
    if (!rig.Settle()) {
        return false;
    }

    rig.connection->Update();
    return true;
}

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

// 머티리얼 SVT(MaterialSystem 6.14절 8항): 이미 준비된 SVT는 머티리얼과 같은 packet에 실리고 desc가
// 같은 id를 갖는다. null 칸은 null id다. 거부되면 같은 id로 다시 싣고 사용자는 그대로다.
TEST(WorldIntegration_RenderSceneMaterialSparseVolumeSamePacket) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    REQUIRE(Prime(rig));
    const AssetId volumes[] = {SvtAsset, AssetId{}};
    ReadyWithVolumes(rig.resources, MaterialAsset, volumes);
    rig.resources.Ensure(SvtAsset).svtState = SparseVolumeTextureRenderState::Ready;
    ObjectHandle actor;
    const ObjectHandle component = rig.AddMesh(actor);
    REQUIRE(!component.IsNull());

    render::RenderSparseVolumeTextureId id;
    for (bool accepted : {false, true}) {
        RenderSceneFrame frame;
        REQUIRE(rig.Frame(frame));
        const render::SceneChangeList& changes = frame.packets[0].changes;
        REQUIRE(changes.sparseVolumeTextureAdds.Size() == 1);
        REQUIRE(changes.materialAdds.Size() == 1);
        CHECK(id.IsNull() || changes.sparseVolumeTextureAdds[0].id == id);
        id = changes.sparseVolumeTextureAdds[0].id;
        CHECK(!id.IsNull());
        const render::RenderMaterialDesc& desc = changes.materialAdds[0].desc;
        CHECK(desc.referencedSparseVolumeTextureCount == 2);
        REQUIRE(desc.sparseVolumeTextures.Size() == 2);
        CHECK(desc.sparseVolumeTextures[0] == id);
        CHECK(desc.sparseVolumeTextures[1].IsNull());
        CHECK(rig.resources.Find(SvtAsset)->users == 1);
        rig.connection->Commit(accepted);
    }

    // 다음 프레임에는 추가가 없다. 컴포넌트를 지우면 머티리얼과 SVT 제거가 같은 packet이다.
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.sparseVolumeTextureAdds.IsEmpty());
    CHECK(frame.packets[0].changes.materialAdds.IsEmpty());
    REQUIRE(Accept(rig));
    REQUIRE(rig.world->DestroyComponent(component));
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.materialRemoves.Size() == 1);
    REQUIRE(frame.packets[0].changes.sparseVolumeTextureRemoves.Size() == 1);
    CHECK(frame.packets[0].changes.sparseVolumeTextureRemoves[0] == id);
    CHECK(rig.connection->LiveSparseVolumeTextures() == 0);
    REQUIRE(Accept(rig));
    CHECK(rig.connection->PendingReleases() == 0);
    CHECK(rig.resources.Find(SvtAsset)->releases == 1);
}

// SVT가 Loading이면 머티리얼 추가를 미루고, Ready·Failed로 모두 정해지면 싣는다. Failed 칸은 null
// id다.
TEST(WorldIntegration_RenderSceneMaterialSparseVolumeWaits) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    REQUIRE(Prime(rig));
    const AssetId volumes[] = {SvtAsset, SecondSvtAsset};
    ReadyWithVolumes(rig.resources, MaterialAsset, volumes);
    ObjectHandle actor;
    const ObjectHandle component = rig.AddMesh(actor);
    REQUIRE(!component.IsNull());

    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.materialAdds.IsEmpty());
    CHECK(frame.packets[0].changes.sparseVolumeTextureAdds.IsEmpty());
    rig.connection->Commit(true);

    // 하나만 정해지면 그 SVT는 실리지만 머티리얼은 기다린다.
    rig.resources.Ensure(SvtAsset).svtState = SparseVolumeTextureRenderState::Ready;
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.sparseVolumeTextureAdds.Size() == 1);
    const render::RenderSparseVolumeTextureId id =
        frame.packets[0].changes.sparseVolumeTextureAdds[0].id;
    CHECK(frame.packets[0].changes.materialAdds.IsEmpty());
    rig.connection->Commit(true);

    rig.resources.Ensure(SecondSvtAsset).svtState = SparseVolumeTextureRenderState::Failed;
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.sparseVolumeTextureAdds.IsEmpty());
    REQUIRE(frame.packets[0].changes.materialAdds.Size() == 1);
    const render::RenderMaterialDesc& desc = frame.packets[0].changes.materialAdds[0].desc;
    REQUIRE(desc.sparseVolumeTextures.Size() == 2);
    CHECK(desc.sparseVolumeTextures[0] == id);
    CHECK(desc.sparseVolumeTextures[1].IsNull());
    CHECK(rig.resources.Find(SvtAsset)->users == 1);
    CHECK(rig.resources.Find(SecondSvtAsset)->users == 1);
    REQUIRE(Accept(rig));

    // 머티리얼을 지우면 Failed SVT의 사용자도 풀린다. 보낸 적이 없으므로 제거는 하나(Ready 몫)다.
    REQUIRE(rig.world->DestroyComponent(component));
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.sparseVolumeTextureRemoves.Size() == 1);
    CHECK(frame.packets[0].changes.sparseVolumeTextureRemoves[0] == id);
    REQUIRE(Accept(rig));
    CHECK(rig.resources.Find(SvtAsset)->releases == 1);
    CHECK(rig.resources.Find(SecondSvtAsset)->releases == 1);
    CHECK(rig.connection->LiveSparseVolumeTextures() == 0);
}

// SVT를 기다리는 동안 머티리얼을 놓으면 SVT 사용자를 바로 놓고 추가·제거를 싣지 않는다.
TEST(WorldIntegration_RenderSceneMaterialSparseVolumeUnsentRelease) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    REQUIRE(Prime(rig));
    const AssetId volumes[] = {SvtAsset};
    ReadyWithVolumes(rig.resources, MaterialAsset, volumes);
    ObjectHandle actor;
    const ObjectHandle component = rig.AddMesh(actor);
    REQUIRE(!component.IsNull());
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    CHECK(rig.connection->LiveSparseVolumeTextures() == 1);
    REQUIRE(Accept(rig));

    REQUIRE(rig.world->DestroyComponent(component));
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.materialRemoves.IsEmpty());
    CHECK(frame.packets[0].changes.sparseVolumeTextureAdds.IsEmpty());
    CHECK(frame.packets[0].changes.sparseVolumeTextureRemoves.IsEmpty());
    CHECK(rig.connection->LiveSparseVolumeTextures() == 0);
    CHECK(rig.resources.Find(SvtAsset)->releases == 1);
    REQUIRE(Accept(rig));
}

// 한 칸의 요청이 실패하면 그 칸만 null이고 Warning 하나다. 머티리얼은 나머지 SVT로 실린다.
TEST(WorldIntegration_RenderSceneMaterialSparseVolumeRefusedSlot) {
    ConnectionLogs logs;
    REQUIRE(logs.started);
    SceneRig rig;
    REQUIRE(rig.Begin());
    REQUIRE(Prime(rig));
    const AssetId volumes[] = {SecondSvtAsset, SvtAsset};
    ReadyWithVolumes(rig.resources, MaterialAsset, volumes);
    rig.resources.Ensure(SvtAsset).svtState = SparseVolumeTextureRenderState::Ready;
    rig.resources.refusedVolume = SecondSvtAsset;
    ObjectHandle actor;
    const ObjectHandle component = rig.AddMesh(actor);
    REQUIRE(!component.IsNull());
    RenderSceneFrame frame;
    for (bool accepted : {false, true}) {
        REQUIRE(rig.Frame(frame));
        REQUIRE(frame.packets[0].changes.sparseVolumeTextureAdds.Size() == 1);
        REQUIRE(frame.packets[0].changes.materialAdds.Size() == 1);
        const render::RenderMaterialDesc& desc = frame.packets[0].changes.materialAdds[0].desc;
        REQUIRE(desc.sparseVolumeTextures.Size() == 2);
        CHECK(desc.sparseVolumeTextures[0].IsNull());
        CHECK(desc.sparseVolumeTextures[1] ==
              frame.packets[0].changes.sparseVolumeTextureAdds[0].id);
        rig.connection->Commit(accepted);
    }

    CHECK(logs.Warnings() == 1);
    REQUIRE(rig.world->DestroyComponent(component));
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.sparseVolumeTextureRemoves.Size() == 1);
    REQUIRE(Accept(rig));
}

// 목록 기록 할당이 실패하면 그 머티리얼만 싣지 않고 매 프레임 다시 시도한다. Error는 한 번이고
// SVT 사용자는 남지 않는다.
TEST(WorldIntegration_RenderSceneMaterialSparseVolumeRecordFailure) {
    SystemAllocator inner;
    test::NFailAllocator gate(inner);
    ConnectionLogs logs;
    REQUIRE(logs.started);
    SceneRig rig;
    rig.connectionAllocator = &gate;
    REQUIRE(rig.Begin());
    REQUIRE(Prime(rig));
    ObjectHandle actor;
    REQUIRE(!rig.AddMesh(actor).IsNull());
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    rig.connection->Commit(true);
    const AssetId volumes[] = {SvtAsset};
    ReadyWithVolumes(rig.resources, MaterialAsset, volumes);
    rig.resources.Ensure(SvtAsset).svtState = SparseVolumeTextureRenderState::Ready;

    // 매 프레임 BuildFrame의 첫 할당(SVT 목록 복사)이 실패한다.
    constexpr uint32 FailingFrames = 3;
    for (uint32 attempt = 0; attempt < FailingFrames; ++attempt) {
        (void)rig.arena.Reset();
        REQUIRE(rig.world->Tick(1.0 / 60.0));
        rig.connection->Update();
        gate.FailOnAttempt(1);
        auto built = rig.connection->BuildFrame(rig.arena, nullptr, nullptr, frame);
        gate.DisableFailure();
        REQUIRE(built);
        CHECK(frame.packets[0].changes.materialAdds.IsEmpty());
        CHECK(rig.connection->LiveSparseVolumeTextures() == 0);
        rig.connection->Commit(true);
    }

    CHECK(logs.Errors() == 1);
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.materialAdds.Size() == 1);
    CHECK(frame.packets[0].changes.sparseVolumeTextureAdds.Size() == 1);
    CHECK(rig.resources.Find(SvtAsset)->users == 1);
    rig.connection->Commit(true);
    CHECK(logs.Errors() == 1);
}

// 두 머티리얼이 SVT 하나를 나눠 쓰면 추가 하나이고, 마지막 머티리얼과 함께 제거한다.
TEST(WorldIntegration_RenderSceneMaterialSparseVolumeShared) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    REQUIRE(Prime(rig));
    const AssetId volumes[] = {SvtAsset};
    ReadyWithVolumes(rig.resources, MaterialAsset, volumes);
    ReadyWithVolumes(rig.resources, SecondMaterial, volumes);
    rig.resources.Ensure(SvtAsset).svtState = SparseVolumeTextureRenderState::Ready;
    ObjectHandle firstActor;
    ObjectHandle secondActor;
    const ObjectHandle first = rig.AddMeshTo(*rig.world, firstActor, MaterialAsset);
    const ObjectHandle second = rig.AddMeshTo(*rig.world, secondActor, SecondMaterial);
    REQUIRE(!first.IsNull() && !second.IsNull());

    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.sparseVolumeTextureAdds.Size() == 1);
    const render::RenderSparseVolumeTextureId id =
        frame.packets[0].changes.sparseVolumeTextureAdds[0].id;
    REQUIRE(frame.packets[0].changes.materialAdds.Size() == 2);
    for (const render::RenderMaterialAdd& material : frame.packets[0].changes.materialAdds) {
        REQUIRE(material.desc.sparseVolumeTextures.Size() == 1);
        CHECK(material.desc.sparseVolumeTextures[0] == id);
    }

    REQUIRE(Accept(rig));
    REQUIRE(rig.world->DestroyComponent(first));
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.materialRemoves.Size() == 1);
    CHECK(frame.packets[0].changes.sparseVolumeTextureRemoves.IsEmpty());
    REQUIRE(Accept(rig));
    REQUIRE(rig.world->DestroyComponent(second));
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.materialRemoves.Size() == 1);
    CHECK(frame.packets[0].changes.sparseVolumeTextureRemoves.Size() == 1);
    REQUIRE(Accept(rig));
    CHECK(rig.connection->LiveSparseVolumeTextures() == 0);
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
