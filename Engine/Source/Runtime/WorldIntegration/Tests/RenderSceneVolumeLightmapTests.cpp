#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <RenderData/RenderVolumeLightmapStatus.h>
#include <StaticLightingWorld/LightingValidityProvider.h>
#include <StaticLightingWorld/LightingValidityTable.h>
#include <World/Lights/SkyLightComponent.generated.h>
#include <World/Lights/SkyLightComponent.h>
#include "RenderSceneLitTestSupport.h"

// 렌더 장면이 볼륨 라이트맵을 보내고 켜는 규칙의 시험이다(Docs/Design/Renderer 30.6.11절 RS7e4):
// 켜기와 광원 변경은 한 packet이고, 조각은 바탕을 따르며, 실패한 볼륨은 구운 결과를 막지 않는다.
// 렌더러는 없으므로 시험이 packet의 상태 칸에 답을 쓴다.
using namespace rocks;
namespace render_scene_volume_lightmap_tests {

using namespace rocks::render_scene_lit_test;

using VolumeStatus = render::RenderVolumeLightmapStatus;

constexpr double FrameSeconds = 1.0 / 60.0;

// 다른 Level 자료의 인스턴스 키다(광원 키는 하나 큰 값).
constexpr uint64 OtherLevelKey = 0x200;

constexpr AssetId MapAsset{Guid{0x4d4150, 1}};

// 벽돌이 있는 볼륨과 Static 점광원을 가진 주 Level의 장면이다.
struct VolumeRig {
    explicit VolumeRig(AssetEnv& sceneEnv) noexcept
        : env(sceneEnv), io(sceneEnv.allocator), lit(sceneEnv) {
        spec = SpecOf(LitAId, 1, true);
        spec.hasVolumeBricks = true;
    }

    // World를 시작한다. 두 번째 자료 LitBId도 쿠킹해 둔다(다시 구운 자료).
    bool Begin(bool areTexturesReady) noexcept {
        if (!lit.Connect() || !lit.scene.MakeAuthor()) {
            return false;
        }

        source = lit.scene.Author(true);
        body = lit.scene.Author(false);
        const ObjectHandle lamp = lit.scene.AuthorLight(source);
        const ObjectHandle sky = lit.scene.AuthorLight<SkyLightComponent>(source);
        if (lamp.IsNull() || sky.IsNull() || !lit.scene.MakeStatic(lamp)) {
            return false;
        }

        lampKey = lit.scene.AuthoredKey(lamp);
        spec.lightKey = lampKey;
        LitSpec rebaked = spec;
        rebaked.id = LitBId;
        if (isOtherLevelPart) {
            rebaked.instanceKey = LitKey(OtherLevelKey);
            rebaked.lightKey = LitKey(OtherLevelKey + 1);
            rebaked.isOwnVolumePart = true;
            rebaked.lowQualityOnly = true;
        }

        // 셀 조각의 byte를 가진 자료다.
        LitSpec bricks = SpecOf(LitCId, OtherLevelKey * 2);
        bricks.hasVolumeBricks = true;
        bricks.isOwnVolumePart = true;
        bricks.isVolumeStreamed = isCellStreamed;
        const LitSpec specs[] = {spec, rebaked, bricks};
        lit.scene.streamedIo = &io;
        if (areTexturesReady) {
            MakeTexturesReady(lit.resources);
        }

        if (!lit.scene.Cook(Span<const LitSpec>(specs)) ||
            !lit.scene.MakeWorld(true, false, &lit.render)) {
            return false;
        }

        World& world = *lit.scene.world;
        lit.subsystem = world.GetSubsystem<RenderSceneSubsystem>();
        if (lit.subsystem == nullptr || !lit.subsystem->AttachConnection(lit.connection.Get())) {
            return false;
        }

        level = lit.scene.Adopt(source, LitAId, {}, true, MapAsset);
        return !level.IsNull() && world.BeginPlay().IsOk() && lit.scene.rig.Settle() &&
               world.Tick(FrameSeconds).IsOk();
    }

    // 한 프레임을 돌리고 이 장면의 변경을 돌려준다(실패하면 null).
    const render::SceneChangeList* Frame(bool accepted = true) noexcept {
        const bool built = lit.Frame(frame, accepted) && frame.packets.Size() == 1u;
        CHECK(built);
        return built ? &frame.packets[0].changes : nullptr;
    }

    // 고운 벽돌이 든 셀을 편입한다(실패하면 null).
    ObjectHandle AdoptCell(AssetId texture = {}) noexcept {
        auto part = lit.scene.MakeBrickPart(LitCId, texture);
        const AuthoredLevel cell = lit.scene.Author(false);
        return part ? lit.scene.Adopt(cell, 0, {}, false, MapAsset, nextCell++, Move(part))
                    : ObjectHandle{};
    }

    bool End() noexcept {
        return lit.subsystem->AttachConnection(nullptr).IsOk();
    }

    AssetEnv& env;
    asset_test::GateStreamedIo io;
    LitRenderRig lit;
    LitSpec spec;
    // LitBId를 주 Level이 아닌 Level의 자료로 만든다. 볼륨은 조각이고, atlas는 주 Level의 자료가
    // 쓰지 않는 텍스처(LitTextureIds[1])를 기다린다.
    bool isOtherLevelPart = false;
    // 셀 조각의 byte를 sidecar에 둔다.
    bool isCellStreamed = false;
    int32 nextCell = 0;
    AuthoredLevel source;
    AuthoredLevel body;
    LightBakeKey lampKey;
    ObjectHandle level;
    RenderSceneFrame frame;
};

bool HasNoVolumeChanges(const render::SceneChangeList& changes) noexcept {
    return changes.volumeLightmapAdds.IsEmpty() && changes.volumeLightmapUses.IsEmpty() &&
           changes.volumeLightmapRemoves.IsEmpty();
}

// 바탕을 보내고 준비를 알린 뒤 켜는 프레임까지 돌린다. 바탕의 id다(실패하면 null).
render::RenderVolumeLightmapId StartBase(VolumeRig& rig) noexcept {
    const render::SceneChangeList* changes = rig.Frame();
    if (changes == nullptr || changes->volumeLightmapAdds.Size() != 1u) {
        return {};
    }

    const render::RenderVolumeLightmapAdd added = changes->volumeLightmapAdds[0];
    added.desc.status->PublishReady();
    changes = rig.Frame();
    const bool isUsed = changes != nullptr && changes->volumeLightmapUses.Size() == 1u &&
                        changes->volumeLightmapUses[0].id == added.id &&
                        changes->volumeLightmapUses[0].used;
    return isUsed ? added.id : render::RenderVolumeLightmapId{};
}

// 볼륨이 준비될 때까지 장면은 굽지 않은 것이고, 준비되면 켜기와 Static 광원 제거가 한 packet에
// 실린다. 자료가 내려가면 볼륨 제거와 광원 추가가 한 packet이다. 상태 칸은 마커까지 산다.
TEST(WorldIntegration_VolumeIsUsedWithBakedLights) {
    AssetEnv env;
    REQUIRE((RegisterRegistryTypes(env) && RegisterWorldIntegrationTypes(env.modules).IsOk()));
    VolumeRig rig(env);
    REQUIRE(rig.Begin(true));
    // 거부된 packet의 추가는 다시 실린다.
    const render::SceneChangeList* changes = rig.Frame(false);
    REQUIRE(changes != nullptr);
    REQUIRE(changes->volumeLightmapAdds.Size() == 1u);
    const render::RenderVolumeLightmapId id = changes->volumeLightmapAdds[0].id;
    changes = rig.Frame();
    REQUIRE((changes != nullptr && changes->volumeLightmapAdds.Size() == 1u));
    const render::RenderVolumeLightmapAdd added = changes->volumeLightmapAdds[0];
    CHECK((added.id == id && added.desc.IsBase()));
    CHECK(added.desc.bounds.min.x == LitOwnVolumeMark);
    CHECK((added.desc.indirectionDimensions == LitVolumeCells));
    CHECK((added.desc.brickDataDimensions == LitVolumeBricks));
    CHECK(added.desc.brickSize == LitVolumeBrickSize);
    CHECK(added.desc.indirection.Size() == LitVolumeIndirectionBytes);
    CHECK(added.desc.ambientVector.format == graphics::PixelFormat::RG11B10Ufloat);
    CHECK(added.desc.shCoefficients[0].texels.Size() == LitVolumeTexels * 4);
    CHECK(added.desc.shCoefficients[0].texels[0] == LitVolumeByte(LitOwnVolumeSeed + 1, 0));
    CHECK(added.desc.directionalLightShadowing.texels.Size() == LitVolumeTexels);
    REQUIRE(added.desc.status != nullptr);
    // 볼륨이 정해질 때까지 광원은 동적으로 남는다.
    CHECK((changes->volumeLightmapUses.IsEmpty() && changes->pendingLoads != 0u));

    changes = rig.Frame();
    REQUIRE(changes != nullptr);
    CHECK((HasNoVolumeChanges(*changes) && changes->lightRemoves.IsEmpty()));
    CHECK(changes->pendingLoads != 0u);

    added.desc.status->PublishReady();
    for (const bool accepted : {false, true}) {
        changes = rig.Frame(accepted);
        REQUIRE(changes != nullptr);
        REQUIRE(changes->volumeLightmapUses.Size() == 1u);
        CHECK((changes->volumeLightmapUses[0].id == id && changes->volumeLightmapUses[0].used));
        CHECK(changes->lightRemoves.Size() == 1u);
        CHECK((changes->volumeLightmapAdds.IsEmpty() && changes->pendingLoads == 0u));
    }

    changes = rig.Frame();
    REQUIRE(changes != nullptr);
    CHECK((HasNoVolumeChanges(*changes) && changes->lightRemoves.IsEmpty()));
    CHECK(rig.lit.connection->LiveVolumeLightmaps() == 1u);

    REQUIRE(rig.lit.scene.world->SetLevelLightingData(rig.level, AssetId{}));
    for (const bool accepted : {false, true}) {
        changes = rig.Frame(accepted);
        REQUIRE(changes != nullptr);
        REQUIRE(changes->volumeLightmapRemoves.Size() == 1u);
        CHECK(changes->volumeLightmapRemoves[0] == id);
        CHECK((changes->volumeLightmapUses.IsEmpty() && changes->lightAdds.Size() == 1u));
    }

    // 렌더 lane은 마커까지 상태 칸에 쓸 수 있다.
    CHECK(rig.lit.connection->LiveVolumeLightmaps() == 0u);
    CHECK(rig.lit.connection->PendingReleases() != 0u);
    added.desc.status->PublishRejected(ErrorCode::Cancelled);
    REQUIRE(rig.lit.Settle());
    rig.lit.connection->Update();
    CHECK(rig.lit.connection->PendingReleases() == 0u);
    REQUIRE(rig.End());
}

// 볼륨을 쓰기 시작하면 하늘을 다시 찍는다. 볼륨만 달라져도 그렇다.
TEST(WorldIntegration_VolumeChangeRecapturesSky) {
    AssetEnv env;
    REQUIRE((RegisterRegistryTypes(env) && RegisterWorldIntegrationTypes(env.modules).IsOk()));
    VolumeRig rig(env);
    REQUIRE(rig.Begin(true));
    REQUIRE(!StartBase(rig).IsNull());
    CHECK(rig.frame.packets[0].changes.skyLightChanged);
    const uint64 before = rig.frame.packets[0].changes.skyLight.captureRevision;
    const ObjectHandle instance = rig.lit.scene.Adopt(rig.body, 0, LitInstanceGuid);
    REQUIRE(!instance.IsNull());
    const render::SceneChangeList* changes = rig.Frame();
    REQUIRE((changes != nullptr && changes->volumeLightmapAdds.Size() == 1u));
    CHECK(!changes->skyLightChanged);
    changes->volumeLightmapAdds[0].desc.status->PublishReady();
    changes = rig.Frame();
    REQUIRE((changes != nullptr && changes->volumeLightmapUses.Size() == 1u));
    CHECK((changes->skyLightChanged && changes->skyLight.captureRevision != before));
    REQUIRE(rig.End());
}

// 거부된 바탕은 구운 결과를 막지 않는다. Warning을 한 번 내고 볼륨 없이 쓴다. 켠 뒤에 거부돼도
// (장치를 잃음) 볼륨만 뺀다.
TEST(WorldIntegration_RejectedVolumeKeepsBakedLights) {
    for (const bool isRejectedAfterUse : {false, true}) {
        AssetEnv env;
        REQUIRE((RegisterRegistryTypes(env) && RegisterWorldIntegrationTypes(env.modules).IsOk()));
        RegistryLogs logs;
        REQUIRE(logs.started);
        VolumeRig rig(env);
        REQUIRE(rig.Begin(true));
        const render::SceneChangeList* changes = rig.Frame();
        REQUIRE((changes != nullptr && changes->volumeLightmapAdds.Size() == 1u));
        const render::RenderVolumeLightmapAdd added = changes->volumeLightmapAdds[0];
        if (isRejectedAfterUse) {
            added.desc.status->PublishReady();
            changes = rig.Frame();
            REQUIRE((changes != nullptr && changes->volumeLightmapUses.Size() == 1u));
        }

        added.desc.status->PublishRejected(ErrorCode::DependencyFailed);
        changes = rig.Frame();
        REQUIRE(changes != nullptr);
        CHECK(changes->volumeLightmapUses.IsEmpty());
        REQUIRE(changes->volumeLightmapRemoves.Size() == 1u);
        CHECK(changes->volumeLightmapRemoves[0] == added.id);
        CHECK(changes->lightRemoves.Size() == (isRejectedAfterUse ? 0u : 1u));
        CHECK((changes->lightAdds.IsEmpty() && changes->pendingLoads == 0u));
        changes = rig.Frame();
        REQUIRE(changes != nullptr);
        CHECK(HasNoVolumeChanges(*changes));
        CHECK(logs.UnusedVolumes() == 1u);
        REQUIRE(rig.End());
    }
}

// atlas가 실패해 굽지 않은 것으로 그리는 장면은 볼륨도 켜지 않는다.
TEST(WorldIntegration_VolumeStaysOffWithoutLightmaps) {
    AssetEnv env;
    REQUIRE((RegisterRegistryTypes(env) && RegisterWorldIntegrationTypes(env.modules).IsOk()));
    VolumeRig rig(env);
    REQUIRE(rig.Begin(false));
    const render::SceneChangeList* changes = rig.Frame();
    REQUIRE((changes != nullptr && changes->volumeLightmapAdds.Size() == 1u));
    changes->volumeLightmapAdds[0].desc.status->PublishReady();
    changes = rig.Frame();
    REQUIRE(changes != nullptr);
    CHECK((HasNoVolumeChanges(*changes) && changes->lightRemoves.IsEmpty()));
    SetTextureState(rig.lit.resources, LitTextureIds[0], TextureRenderState::Failed);
    changes = rig.Frame();
    REQUIRE(changes != nullptr);
    CHECK((HasNoVolumeChanges(*changes) && changes->lightRemoves.IsEmpty()));
    CHECK(changes->pendingLoads == 0u);
    REQUIRE(rig.End());
}

// Level 인스턴스의 몫은 바탕이 준비된 뒤에 보내고, 인스턴스가 사라지면 뺀다. 거부된 조각은 바탕을
// 끄지 않는다.
TEST(WorldIntegration_VolumePartFollowsLevelInstance) {
    AssetEnv env;
    REQUIRE((RegisterRegistryTypes(env) && RegisterWorldIntegrationTypes(env.modules).IsOk()));
    VolumeRig rig(env);
    REQUIRE(rig.Begin(true));
    World& world = *rig.lit.scene.world;
    ObjectHandle instance = rig.lit.scene.Adopt(rig.body, 0, LitInstanceGuid);
    REQUIRE(!instance.IsNull());
    // 바탕이 준비될 때까지 조각은 기다린다.
    const render::SceneChangeList* changes = rig.Frame();
    REQUIRE((changes != nullptr && changes->volumeLightmapAdds.Size() == 1u));
    const render::RenderVolumeLightmapAdd base = changes->volumeLightmapAdds[0];
    CHECK(base.desc.IsBase());
    base.desc.status->PublishReady();
    changes = rig.Frame();
    REQUIRE((changes != nullptr && changes->volumeLightmapAdds.Size() == 1u));
    const render::RenderVolumeLightmapAdd part = changes->volumeLightmapAdds[0];
    REQUIRE((changes->volumeLightmapUses.Size() == 1u && !part.desc.IsBase()));
    CHECK(changes->volumeLightmapUses[0].id == base.id);
    // 조각을 기다리지 않고 구운 결과를 쓴다.
    CHECK((changes->lightRemoves.Size() == 1u && changes->pendingLoads == 1u));
    REQUIRE(part.desc.subLevelBrickPositions.Size() == 1u);
    CHECK((part.desc.subLevelBrickPositions[0] == LitPartCell));
    part.desc.status->PublishReady();
    changes = rig.Frame();
    REQUIRE((changes != nullptr && changes->volumeLightmapUses.Size() == 1u));
    CHECK((changes->volumeLightmapUses[0].id == part.id && changes->volumeLightmapUses[0].used));

    REQUIRE((world.DestroyLevel(instance) && world.Tick(FrameSeconds)));
    changes = rig.Frame();
    REQUIRE((changes != nullptr && changes->volumeLightmapRemoves.Size() == 1u));
    CHECK(changes->volumeLightmapRemoves[0] == part.id);
    CHECK((changes->volumeLightmapUses.IsEmpty() && changes->lightAdds.IsEmpty()));

    instance = rig.lit.scene.Adopt(rig.body, 0, LitInstanceGuid);
    REQUIRE(!instance.IsNull());
    changes = rig.Frame();
    REQUIRE((changes != nullptr && changes->volumeLightmapAdds.Size() == 1u));
    const render::RenderVolumeLightmapAdd rejected = changes->volumeLightmapAdds[0];
    CHECK(rejected.id != part.id);
    rejected.desc.status->PublishRejected(ErrorCode::InvalidArgument);
    changes = rig.Frame();
    REQUIRE((changes != nullptr && changes->volumeLightmapRemoves.Size() == 1u));
    CHECK(changes->volumeLightmapRemoves[0] == rejected.id);
    CHECK((changes->volumeLightmapUses.IsEmpty() && changes->pendingLoads == 0u));
    REQUIRE(rig.End());
}

// 다른 Level의 조각은 바탕이 켜져 있어도 그 Level의 자료를 쓰기 시작한 뒤에 켠다. atlas가 실패해
// 굽지 않은 것으로 그리는 Level의 조각은 켜지 않는다.
TEST(WorldIntegration_VolumePartFollowsItsOwnData) {
    for (const bool isAtlasFailed : {false, true}) {
        AssetEnv env;
        REQUIRE((RegisterRegistryTypes(env) && RegisterWorldIntegrationTypes(env.modules).IsOk()));
        VolumeRig rig(env);
        rig.isOtherLevelPart = true;
        REQUIRE(rig.Begin(true));
        const render::RenderVolumeLightmapId base = StartBase(rig);
        REQUIRE(!base.IsNull());
        REQUIRE(!rig.lit.scene.Adopt(rig.body, LitBId).IsNull());
        REQUIRE(rig.lit.scene.rig.Settle());
        const render::SceneChangeList* changes = rig.Frame();
        REQUIRE((changes != nullptr && changes->volumeLightmapAdds.Size() == 1u));
        const render::RenderVolumeLightmapAdd part = changes->volumeLightmapAdds[0];
        CHECK(!part.desc.IsBase());
        part.desc.status->PublishReady();
        changes = rig.Frame();
        REQUIRE(changes != nullptr);
        CHECK(HasNoVolumeChanges(*changes));

        SetTextureState(rig.lit.resources, LitTextureIds[1],
                        isAtlasFailed ? TextureRenderState::Failed : TextureRenderState::Ready);
        changes = rig.Frame();
        REQUIRE(changes != nullptr);
        if (isAtlasFailed) {
            CHECK(HasNoVolumeChanges(*changes));
        } else {
            REQUIRE(changes->volumeLightmapUses.Size() == 1u);
            CHECK(changes->volumeLightmapUses[0].id == part.id);
            CHECK(changes->volumeLightmapUses[0].used);
        }

        REQUIRE(rig.End());
    }
}

// 다시 구운 자료로 바꾸면 앞 바탕과 조각을 빼는 packet에 새 바탕을 싣고, 조각은 새 바탕이 준비된 뒤
// 새 자료에서 다시 읽는다.
TEST(WorldIntegration_RebakedVolumeReplacesParts) {
    AssetEnv env;
    REQUIRE((RegisterRegistryTypes(env) && RegisterWorldIntegrationTypes(env.modules).IsOk()));
    VolumeRig rig(env);
    REQUIRE(rig.Begin(true));
    REQUIRE(!StartBase(rig).IsNull());
    REQUIRE(!rig.lit.scene.Adopt(rig.body, 0, LitInstanceGuid).IsNull());
    const render::SceneChangeList* changes = rig.Frame();
    REQUIRE((changes != nullptr && changes->volumeLightmapAdds.Size() == 1u));
    changes->volumeLightmapAdds[0].desc.status->PublishReady();
    changes = rig.Frame();
    REQUIRE((changes != nullptr && changes->volumeLightmapUses.Size() == 1u));

    REQUIRE(rig.lit.scene.world->SetLevelLightingData(rig.level, FixedId(LitBId)));
    REQUIRE(rig.lit.scene.rig.Settle());
    changes = rig.Frame();
    REQUIRE(changes != nullptr);
    CHECK(changes->volumeLightmapRemoves.Size() == 2u);
    REQUIRE(changes->volumeLightmapAdds.Size() == 1u);
    const render::RenderVolumeLightmapAdd base = changes->volumeLightmapAdds[0];
    CHECK((base.desc.IsBase() && changes->volumeLightmapUses.IsEmpty()));
    CHECK(changes->lightAdds.Size() == 1u);
    base.desc.status->PublishReady();
    changes = rig.Frame();
    REQUIRE(changes != nullptr);
    CHECK((changes->volumeLightmapUses.Size() == 1u && changes->lightRemoves.Size() == 1u));
    REQUIRE(changes->volumeLightmapAdds.Size() == 1u);
    CHECK(!changes->volumeLightmapAdds[0].desc.IsBase());
    REQUIRE(rig.End());
}

// 배치가 맞지 않는 볼륨은 보내지 않고 Warning을 한 번 낸다: 색인이 없는 주 Level의 볼륨과, 자기
// 색인을 가진 다른 Level의 볼륨이다.
TEST(WorldIntegration_MismatchedVolumeIsRefused) {
    AssetEnv env;
    REQUIRE((RegisterRegistryTypes(env) && RegisterWorldIntegrationTypes(env.modules).IsOk()));
    {
        RegistryLogs logs;
        VolumeRig rig(env);
        rig.spec.isOwnVolumePart = true;
        REQUIRE((logs.started && rig.Begin(true)));
        const render::SceneChangeList* changes = rig.Frame();
        REQUIRE(changes != nullptr);
        CHECK((HasNoVolumeChanges(*changes) && changes->pendingLoads == 0u));
        CHECK(changes->lightRemoves.Size() + changes->lightAdds.Size() == 0u);
        CHECK(logs.UnusedVolumes() == 1u);
        REQUIRE(rig.End());
    }

    AssetEnv otherEnv;
    REQUIRE((RegisterRegistryTypes(otherEnv) &&
             RegisterWorldIntegrationTypes(otherEnv.modules).IsOk()));
    RegistryLogs logs;
    VolumeRig rig(otherEnv);
    REQUIRE((logs.started && rig.Begin(true)));
    REQUIRE(!StartBase(rig).IsNull());
    REQUIRE(!rig.lit.scene.Adopt(rig.body, LitBId).IsNull());
    REQUIRE(rig.lit.scene.rig.Settle());
    for (uint32 index = 0; index < 2; ++index) {
        const render::SceneChangeList* changes = rig.Frame();
        REQUIRE(changes != nullptr);
        CHECK(HasNoVolumeChanges(*changes));
    }

    CHECK(logs.UnusedVolumes() == 1u);
    REQUIRE(rig.End());
}

// sidecar의 볼륨은 읽는 동안 대기로 세고 다 읽은 뒤에 보낸다. 읽는 중에 장면을 떼어도 된다.
TEST(WorldIntegration_VolumeReadsSidecar) {
    for (const bool isDetachedInFlight : {false, true}) {
        AssetEnv env;
        REQUIRE((RegisterRegistryTypes(env) && RegisterWorldIntegrationTypes(env.modules).IsOk()));
        VolumeRig rig(env);
        rig.spec.isVolumeStreamed = true;
        rig.io.hold = true;
        REQUIRE(rig.Begin(true));
        const render::SceneChangeList* changes = rig.Frame();
        REQUIRE(changes != nullptr);
        CHECK((HasNoVolumeChanges(*changes) && changes->pendingLoads != 0u));
        CHECK((changes->lightRemoves.IsEmpty() && !rig.io.held.IsEmpty()));
        if (isDetachedInFlight) {
            REQUIRE(rig.End());
            CHECK(rig.lit.connection->LiveVolumeLightmaps() == 0u);
            rig.lit.scene.CompleteStreamedReads();
            continue;
        }

        rig.lit.scene.CompleteStreamedReads();
        changes = rig.Frame();
        REQUIRE((changes != nullptr && changes->volumeLightmapAdds.Size() == 1u));
        CHECK(changes->volumeLightmapAdds[0].desc.ambientVector.texels[1] ==
              LitVolumeByte(LitOwnVolumeSeed, 1));
        REQUIRE(rig.End());
    }
}

// 읽지 못한 볼륨은 Warning을 내고, 구운 결과는 볼륨 없이 쓴다.
TEST(WorldIntegration_UnreadableVolumeKeepsBakedLights) {
    AssetEnv env;
    REQUIRE((RegisterRegistryTypes(env) && RegisterWorldIntegrationTypes(env.modules).IsOk()));
    RegistryLogs logs;
    VolumeRig rig(env);
    rig.spec.isVolumeStreamed = true;
    rig.io.hold = true;
    REQUIRE((logs.started && rig.Begin(true)));
    REQUIRE(rig.Frame() != nullptr);
    REQUIRE(!rig.io.held.IsEmpty());
    rig.io.FailFirst(ErrorCode::IoError);
    rig.lit.scene.CompleteStreamedReads();
    const render::SceneChangeList* changes = rig.Frame();
    REQUIRE(changes != nullptr);
    CHECK((HasNoVolumeChanges(*changes) && changes->pendingLoads == 0u));
    CHECK(changes->lightRemoves.Size() == 1u);
    CHECK(logs.UnusedVolumes() == 1u);
    CHECK(rig.lit.connection->LiveVolumeLightmaps() == 0u);
    REQUIRE(rig.End());
}

// 장면을 떼면 렌더러에 보낸 볼륨의 상태 칸을 장면 제거 packet의 마커까지 연결이 쥔다.
TEST(WorldIntegration_DetachedSceneKeepsVolumeStatus) {
    AssetEnv env;
    REQUIRE((RegisterRegistryTypes(env) && RegisterWorldIntegrationTypes(env.modules).IsOk()));
    VolumeRig rig(env);
    REQUIRE(rig.Begin(true));
    const render::SceneChangeList* changes = rig.Frame();
    REQUIRE((changes != nullptr && changes->volumeLightmapAdds.Size() == 1u));
    VolumeStatus* status = changes->volumeLightmapAdds[0].desc.status;
    REQUIRE(rig.End());
    CHECK(rig.lit.connection->LiveVolumeLightmaps() == 0u);
    // 장면 제거가 받아들여지기 전에는 마커를 달지 않는다.
    rig.lit.connection->Update();
    REQUIRE(rig.lit.Settle());
    rig.lit.connection->Update();
    CHECK(rig.lit.connection->PendingVolumeReleases() == 1u);
    status->PublishReady();
    REQUIRE(rig.lit.Frame(rig.frame));
    CHECK(rig.frame.removedScenes.Size() == 1u);
    REQUIRE(rig.lit.Settle());
    rig.lit.connection->Update();
    REQUIRE(rig.lit.Frame(rig.frame));
    REQUIRE(rig.lit.Settle());
    rig.lit.connection->Update();
    CHECK(rig.lit.connection->PendingReleases() == 0u);
}

// 스트리밍 셀의 조각은 바탕이 준비된 뒤 보내고, capture를 기다리게도 다시 찍게도 하지 않는다.
// 화면을 견주는 쪽은 PendingLoads로 기다린다.
TEST(WorldIntegration_CellVolumeLeavesCapturesAlone) {
    AssetEnv env;
    REQUIRE((RegisterRegistryTypes(env) && RegisterWorldIntegrationTypes(env.modules).IsOk()));
    VolumeRig rig(env);
    REQUIRE(rig.Begin(true));
    World& world = *rig.lit.scene.world;
    const ObjectHandle cell = rig.AdoptCell();
    REQUIRE(!cell.IsNull());
    // 바탕보다 먼저 온 셀은 기다린다.
    const render::SceneChangeList* changes = rig.Frame();
    REQUIRE((changes != nullptr && changes->volumeLightmapAdds.Size() == 1u));
    const render::RenderVolumeLightmapAdd base = changes->volumeLightmapAdds[0];
    CHECK((base.desc.IsBase() && !base.desc.isCell));
    base.desc.status->PublishReady();
    changes = rig.Frame();
    REQUIRE((changes != nullptr && changes->volumeLightmapAdds.Size() == 1u));
    const render::RenderVolumeLightmapAdd part = changes->volumeLightmapAdds[0];
    CHECK((!part.desc.IsBase() && part.desc.isCell));
    CHECK(part.desc.ambientVector.texels[1] == LitVolumeByte(LitOwnVolumeSeed, 1));
    CHECK((changes->pendingLoads == 0u && rig.lit.subsystem->PendingLoads() == 1u));
    CHECK(changes->skyLightChanged);
    part.desc.status->PublishReady();
    changes = rig.Frame();
    REQUIRE((changes != nullptr && changes->volumeLightmapUses.Size() == 1u));
    CHECK((changes->volumeLightmapUses[0].id == part.id && changes->volumeLightmapUses[0].used));
    CHECK((!changes->skyLightChanged && rig.lit.subsystem->PendingLoads() == 0u));

    REQUIRE((world.DestroyLevel(cell) && world.Tick(FrameSeconds)));
    changes = rig.Frame();
    REQUIRE((changes != nullptr && changes->volumeLightmapRemoves.Size() == 1u));
    CHECK((changes->volumeLightmapRemoves[0] == part.id && !changes->skyLightChanged));
    CHECK(changes->lightAdds.IsEmpty());
    REQUIRE(rig.End());
}

// 셀의 라이트맵 텍스처가 실패해도 그 셀의 벽돌은 쓴다.
TEST(WorldIntegration_CellVolumeIgnoresItsLightmaps) {
    AssetEnv env;
    REQUIRE((RegisterRegistryTypes(env) && RegisterWorldIntegrationTypes(env.modules).IsOk()));
    VolumeRig rig(env);
    REQUIRE(rig.Begin(true));
    REQUIRE(!StartBase(rig).IsNull());
    SetTextureState(rig.lit.resources, LitTextureIds[1], TextureRenderState::Failed);
    REQUIRE(!rig.AdoptCell(FixedId(LitTextureIds[1])).IsNull());
    const render::SceneChangeList* changes = rig.Frame();
    REQUIRE((changes != nullptr && changes->volumeLightmapAdds.Size() == 1u));
    const render::RenderVolumeLightmapAdd part = changes->volumeLightmapAdds[0];
    part.desc.status->PublishReady();
    changes = rig.Frame();
    REQUIRE((changes != nullptr && changes->volumeLightmapUses.Size() == 1u));
    CHECK((changes->volumeLightmapUses[0].id == part.id && changes->volumeLightmapUses[0].used));
    REQUIRE(rig.End());
}

// 본문을 주 Level에 합친 레벨 인스턴스의 볼륨은 자기 Level이 없어도 조각으로 보내고 켠다.
TEST(WorldIntegration_EmbeddedInstanceVolumeIsUsed) {
    AssetEnv env;
    REQUIRE((RegisterRegistryTypes(env) && RegisterWorldIntegrationTypes(env.modules).IsOk()));
    VolumeRig rig(env);
    REQUIRE(rig.Begin(true));
    auto* registry = rig.lit.scene.world->GetSubsystem<LevelLightingRegistry>();
    REQUIRE(registry != nullptr);
    REQUIRE(registry->SetEmbeddedInstances(Span<const Guid>(&LitInstanceGuid, 1)));
    REQUIRE(!StartBase(rig).IsNull());
    const render::SceneChangeList* changes = &rig.frame.packets[0].changes;
    if (changes->volumeLightmapAdds.IsEmpty()) {
        changes = rig.Frame();
    }

    REQUIRE((changes != nullptr && changes->volumeLightmapAdds.Size() == 1u));
    const render::RenderVolumeLightmapAdd part = changes->volumeLightmapAdds[0];
    // 셀의 조각이 아니므로 capture가 기다린다.
    CHECK((!part.desc.IsBase() && !part.desc.isCell && changes->pendingLoads != 0u));
    part.desc.status->PublishReady();
    changes = rig.Frame();
    REQUIRE((changes != nullptr && changes->volumeLightmapUses.Size() == 1u));
    CHECK((changes->volumeLightmapUses[0].id == part.id && changes->volumeLightmapUses[0].used));
    CHECK(changes->pendingLoads == 0u);
    REQUIRE(registry->SetEmbeddedInstances({}));
    changes = rig.Frame();
    REQUIRE((changes != nullptr && changes->volumeLightmapRemoves.Size() == 1u));
    CHECK(changes->volumeLightmapRemoves[0] == part.id);
    REQUIRE(rig.End());
}

// 셀 조각은 정한 수까지만 함께 올린다. 하나가 끝나면 다음 것이 가고, 떠나는 셀은 자리를 차지하지
// 않는다. 차례를 기다리는 것도 PendingLoads에 남는다.
TEST(WorldIntegration_CellVolumesTakeTurns) {
    constexpr uint32 Limit = RenderSceneVolumeLightmaps::MaximumCellLoads;
    constexpr uint32 Cells = Limit + 3;
    AssetEnv env;
    REQUIRE((RegisterRegistryTypes(env) && RegisterWorldIntegrationTypes(env.modules).IsOk()));
    VolumeRig rig(env);
    REQUIRE(rig.Begin(true));
    REQUIRE(!StartBase(rig).IsNull());
    World& world = *rig.lit.scene.world;
    ObjectHandle cells[Cells];
    for (ObjectHandle& cell : cells) {
        cell = rig.AdoptCell();
        REQUIRE(!cell.IsNull());
    }

    const render::SceneChangeList* changes = rig.Frame();
    REQUIRE((changes != nullptr && changes->volumeLightmapAdds.Size() == Limit));
    CHECK((changes->pendingLoads == 0u && rig.lit.subsystem->PendingLoads() == Cells));
    changes->volumeLightmapAdds[0].desc.status->PublishReady();
    changes = rig.Frame();
    REQUIRE(changes != nullptr);
    CHECK((changes->volumeLightmapUses.Size() == 1u && changes->volumeLightmapAdds.Size() == 1u));
    CHECK(rig.lit.subsystem->PendingLoads() == Cells - 1);

    // 올리는 중인 셀과 기다리는 셀이 떠난다. 남은 하나가 바로 간다.
    REQUIRE((world.DestroyLevel(cells[1]) && world.DestroyLevel(cells[Cells - 1])));
    changes = rig.Frame();
    REQUIRE(changes != nullptr);
    CHECK((changes->volumeLightmapAdds.Size() == 1u && changes->volumeLightmapRemoves.IsEmpty()));
    CHECK(rig.lit.subsystem->PendingLoads() == Cells - 3);
    REQUIRE(world.Tick(FrameSeconds));
    changes = rig.Frame();
    REQUIRE(changes != nullptr);
    CHECK((changes->volumeLightmapAdds.IsEmpty() && changes->volumeLightmapRemoves.Size() == 1u));
    CHECK(rig.lit.subsystem->PendingLoads() == Cells - 3);
    // 바탕과 남은 셀이다.
    CHECK(rig.lit.connection->LiveVolumeLightmaps() == 1u + Cells - 2u);
    REQUIRE(rig.End());
}

// 읽는 중에 떠나는 셀은 읽기를 취소하고 보내지 않는다.
TEST(WorldIntegration_LeavingCellCancelsItsVolume) {
    AssetEnv env;
    REQUIRE((RegisterRegistryTypes(env) && RegisterWorldIntegrationTypes(env.modules).IsOk()));
    VolumeRig rig(env);
    rig.isCellStreamed = true;
    REQUIRE(rig.Begin(true));
    REQUIRE(!StartBase(rig).IsNull());
    rig.io.hold = true;
    const ObjectHandle cell = rig.AdoptCell();
    REQUIRE((!cell.IsNull() && rig.io.held.IsEmpty()));
    const render::SceneChangeList* changes = rig.Frame();
    REQUIRE(changes != nullptr);
    CHECK((HasNoVolumeChanges(*changes) && !rig.io.held.IsEmpty()));
    CHECK((changes->pendingLoads == 0u && rig.lit.subsystem->PendingLoads() == 1u));
    REQUIRE(rig.lit.scene.world->DestroyLevel(cell));
    changes = rig.Frame();
    REQUIRE(changes != nullptr);
    CHECK((HasNoVolumeChanges(*changes) && rig.lit.subsystem->PendingLoads() == 0u));
    CHECK(rig.lit.connection->LiveVolumeLightmaps() == 1u);
    REQUIRE(!rig.io.held.IsEmpty());
    for (const asset_test::GateStreamedIo::Held& read : rig.io.held) {
        CHECK(read.cancelled);
    }

    rig.lit.scene.CompleteStreamedReads();
    REQUIRE(rig.lit.scene.world->Tick(FrameSeconds));
    changes = rig.Frame();
    REQUIRE(changes != nullptr);
    CHECK(HasNoVolumeChanges(*changes));
    REQUIRE(rig.End());
}

// 옛 Level이 파괴를 기다리는 동안 다시 올린 셀은 새 조각이다. 옛 조각은 Level이 사라질 때까지 쓴다.
TEST(WorldIntegration_ReloadedCellGetsNewVolume) {
    AssetEnv env;
    REQUIRE((RegisterRegistryTypes(env) && RegisterWorldIntegrationTypes(env.modules).IsOk()));
    VolumeRig rig(env);
    REQUIRE(rig.Begin(true));
    REQUIRE(!StartBase(rig).IsNull());
    World& world = *rig.lit.scene.world;
    const ObjectHandle old = rig.AdoptCell();
    REQUIRE(!old.IsNull());
    const render::SceneChangeList* changes = rig.Frame();
    REQUIRE((changes != nullptr && changes->volumeLightmapAdds.Size() == 1u));
    const render::RenderVolumeLightmapAdd first = changes->volumeLightmapAdds[0];
    first.desc.status->PublishReady();
    REQUIRE(rig.Frame() != nullptr);

    REQUIRE(world.DestroyLevel(old));
    REQUIRE(!rig.AdoptCell().IsNull());
    changes = rig.Frame();
    REQUIRE((changes != nullptr && changes->volumeLightmapAdds.Size() == 1u));
    CHECK((changes->volumeLightmapUses.IsEmpty() && changes->volumeLightmapRemoves.IsEmpty()));
    const render::RenderVolumeLightmapAdd second = changes->volumeLightmapAdds[0];
    CHECK(second.id != first.id);
    second.desc.status->PublishReady();
    REQUIRE(world.Tick(FrameSeconds));
    changes = rig.Frame();
    REQUIRE((changes != nullptr && changes->volumeLightmapRemoves.Size() == 1u));
    CHECK(changes->volumeLightmapRemoves[0] == first.id);
    REQUIRE(changes->volumeLightmapUses.Size() == 1u);
    CHECK((changes->volumeLightmapUses[0].id == second.id && changes->volumeLightmapUses[0].used));
    REQUIRE(rig.End());
}

// 바탕이 거부되면 셀 조각도 빼고, 기다리는 것으로 세지 않는다.
TEST(WorldIntegration_RejectedBaseDropsCellVolumes) {
    AssetEnv env;
    REQUIRE((RegisterRegistryTypes(env) && RegisterWorldIntegrationTypes(env.modules).IsOk()));
    VolumeRig rig(env);
    REQUIRE(rig.Begin(true));
    const render::SceneChangeList* changes = rig.Frame();
    REQUIRE((changes != nullptr && changes->volumeLightmapAdds.Size() == 1u));
    const render::RenderVolumeLightmapAdd base = changes->volumeLightmapAdds[0];
    base.desc.status->PublishReady();
    REQUIRE(!rig.AdoptCell().IsNull());
    changes = rig.Frame();
    REQUIRE((changes != nullptr && changes->volumeLightmapAdds.Size() == 1u));
    changes->volumeLightmapAdds[0].desc.status->PublishReady();
    REQUIRE(rig.Frame() != nullptr);
    base.desc.status->PublishRejected(ErrorCode::DependencyFailed);
    changes = rig.Frame();
    REQUIRE(changes != nullptr);
    CHECK((changes->volumeLightmapRemoves.Size() == 2u && changes->volumeLightmapAdds.IsEmpty()));
    CHECK(rig.lit.subsystem->PendingLoads() == 0u);
    CHECK(rig.lit.connection->LiveVolumeLightmaps() == 0u);
    REQUIRE(rig.End());
}

// 같은 셀을 여러 번 올리고 내려도 남는 것이 없다.
TEST(WorldIntegration_CellVolumesDoNotPileUp) {
    AssetEnv env;
    REQUIRE((RegisterRegistryTypes(env) && RegisterWorldIntegrationTypes(env.modules).IsOk()));
    VolumeRig rig(env);
    REQUIRE(rig.Begin(true));
    REQUIRE(!StartBase(rig).IsNull());
    World& world = *rig.lit.scene.world;
    for (uint32 round = 0; round < 10; ++round) {
        const ObjectHandle cell = rig.AdoptCell();
        REQUIRE(!cell.IsNull());
        const render::SceneChangeList* changes = rig.Frame();
        REQUIRE((changes != nullptr && changes->volumeLightmapAdds.Size() == 1u));
        changes->volumeLightmapAdds[0].desc.status->PublishReady();
        changes = rig.Frame();
        REQUIRE((changes != nullptr && changes->volumeLightmapUses.Size() == 1u));
        REQUIRE((world.DestroyLevel(cell) && world.Tick(FrameSeconds)));
        changes = rig.Frame();
        REQUIRE((changes != nullptr && changes->volumeLightmapRemoves.Size() == 1u));
        CHECK(rig.lit.connection->LiveVolumeLightmaps() == 1u);
        REQUIRE(rig.lit.Settle());
        rig.lit.connection->Update();
        CHECK(rig.lit.connection->PendingReleases() == 0u);
    }

    REQUIRE(rig.End());
}

#if ROCKS_WITH_EDITOR_DATA

// 광원의 답을 시험이 정하는 유효성 hook이다.
class LampValidity final : public LightingValidityProvider {
public:
    explicit LampValidity(const LightingValidityTable& judged) noexcept
        : table(judged), previous(SetLightingValidityProvider(this)) {
    }

    ~LampValidity() override {
        (void)SetLightingValidityProvider(previous);
    }

    uint32 FingerprintVersion() const noexcept override {
        return table.FingerprintVersion();
    }

    uint64 Revision() const noexcept override {
        return revision;
    }

    const LightingValidityTable* FindTable(AssetId lightingData) noexcept override {
        return lightingData == FixedId(LitAId) ? &table : nullptr;
    }

    bool IsInstanceValid(World&, ObjectHandle, const LightmapInstanceEntry&) noexcept override {
        return true;
    }

    bool AreInstancesValid(World&, const LightBakeInstanceQuery&,
                           const LightmapInstanceEntry&) noexcept override {
        return true;
    }

    bool IsLightValid(World&, ObjectHandle, const LightBakeLightEntry&) noexcept override {
        return isLampValid;
    }

    const LightingValidityTable& table;
    LightingValidityProvider* previous;
    uint64 revision = 1;
    bool isLampValid = true;
};

// 광원 key가 볼륨에 든 판정 테이블을 채운다.
bool FillLampTable(AssetEnv& env, const LightBakeKey& key, LightingValidityTable& table) noexcept {
    constexpr uint64 TablePackageId = 5801;
    ObjectRegistry& registry = *env.source;
    auto made =
        NewPackage(registry, registry.OwnerAccess(), FixedId(TablePackageId), PackageKind::Cooked);
    if (!made) {
        return false;
    }

    const ObjectHandle handle = asset_test::Make<LevelLightingData>(
        registry, GeneratedType<LevelLightingData>::Id(), made.Value().Handle(), "");
    return !handle.IsNull() &&
           asset_test::WithBorrow<LevelLightingData>(
               registry, handle, [&](LevelLightingData& value) noexcept {
                   value.publishId = LitPublishId(LitAId);
                   auto volume = value.volumes.TryEmplaceBack(env.allocator);
                   LightBakeLightEntry light;
                   light.key = key;
                   return volume &&
                          volume.Value()->data.includedStaticLights.TryPushBack(key).IsOk() &&
                          value.lights.TryPushBack(light).IsOk() && table.Assign(value).IsOk();
               });
}

// 에디터에서 Static 광원을 옮기면 볼륨을 끄기만 하고, 되돌리면 다시 읽지 않고 광원이 빠지는
// packet에 켠다.
TEST(WorldIntegration_InvalidVolumeIsToggled) {
    AssetEnv env;
    REQUIRE((RegisterRegistryTypes(env) && RegisterWorldIntegrationTypes(env.modules).IsOk()));
    VolumeRig rig(env);
    REQUIRE(rig.Begin(true));
    LightingValidityTable table(env.allocator);
    REQUIRE(FillLampTable(env, rig.lampKey, table));
    LampValidity validity(table);
    REQUIRE(rig.lit.scene.registry->UpdateValidity());
    const render::RenderVolumeLightmapId base = StartBase(rig);
    REQUIRE(!base.IsNull());
    for (const bool isValid : {false, true}) {
        validity.isLampValid = isValid;
        ++validity.revision;
        REQUIRE(rig.lit.scene.registry->UpdateValidity());
        const render::SceneChangeList* changes = rig.Frame();
        REQUIRE(changes != nullptr);
        CHECK((changes->volumeLightmapAdds.IsEmpty() && changes->volumeLightmapRemoves.IsEmpty()));
        REQUIRE(changes->volumeLightmapUses.Size() == 1u);
        CHECK(changes->volumeLightmapUses[0].id == base);
        CHECK(changes->volumeLightmapUses[0].used == isValid);
        CHECK(changes->lightAdds.Size() == (isValid ? 0u : 1u));
        CHECK(changes->lightRemoves.Size() == (isValid ? 1u : 0u));
        CHECK(changes->pendingLoads == 0u);
    }

    REQUIRE(rig.End());
}

#endif

} // namespace render_scene_volume_lightmap_tests
