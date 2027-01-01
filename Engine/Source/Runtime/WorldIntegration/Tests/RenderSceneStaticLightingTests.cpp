#include "../../RenderBase/Tests/LogErrorCapture.h"
#include "RenderSceneLitTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SharedPtr.h>
#include <RenderData/RenderMeshPrepare.h>
#include <World/Lights/DirectionalLightComponent.generated.h>
#include <World/Lights/DirectionalLightComponent.h>
#include <World/Lights/SkyLightComponent.generated.h>
#include <World/Lights/SkyLightComponent.h>
#include <WorldIntegration/Rendering/RenderSceneStaticLighting.h>

// 렌더 장면이 구운 조명을 쓰는 규칙의 시험이다(Docs/Design/Renderer 30.6.11절 RS7e1): atlas 공유와
// 수명, Level마다 모두 준비된 뒤 쓰기, 품질마다 다른 계수, 구운 Static 광원 거두기.
using namespace rocks;
namespace render_scene_static_lighting_tests {

using namespace rocks::render_scene_lit_test;

RenderLightmapAtlasKey HighQualityKey() noexcept {
    RenderLightmapAtlasKey key;
    key.coefficients = FixedId(LitTextureIds[0]);
    key.skyOcclusion = FixedId(LitTextureIds[2]);
    key.staticShadow = FixedId(LitTextureIds[3]);
    return key;
}

// 같은 atlas를 두 번 잡으면 id가 같고 텍스처는 한 번만 요청한다. 텍스처가 모두 준비돼야 추가가
// 실린다. 마지막 사용자가 놓으면 제거가 실리고, 받아들여진 뒤에 텍스처를 놓는다.
TEST(WorldIntegration_LightmapAtlasIsShared) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    const RenderLightmapAtlasKey key = HighQualityKey();
    CHECK(rig.connection->LightmapAtlasState(key) == RenderLightmapAtlasState::Unknown);
    auto first = rig.connection->UseLightmapAtlas(key);
    auto second = rig.connection->UseLightmapAtlas(key);
    REQUIRE((first && second));
    CHECK(first.Value() == second.Value());
    CHECK(rig.connection->LiveLightmapAtlases() == 1u);
    CHECK(rig.resources.Find(key.coefficients)->users == 1);
    RenderLightmapAtlasKey empty;
    CHECK(rig.connection->UseLightmapAtlas(empty).Error() == ErrorCode::InvalidArgument);

    SetTextureState(rig.resources, LitTextureIds[0], TextureRenderState::Ready);
    SetTextureState(rig.resources, LitTextureIds[2], TextureRenderState::Ready);
    CHECK(rig.connection->LightmapAtlasState(key) == RenderLightmapAtlasState::Loading);
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.lightmapAtlasAdds.IsEmpty());
    rig.connection->Commit(true);

    SetTextureState(rig.resources, LitTextureIds[3], TextureRenderState::Ready);
    CHECK(rig.connection->LightmapAtlasState(key) == RenderLightmapAtlasState::Ready);
    // 거부된 packet의 추가는 다시 실린다.
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.lightmapAtlasAdds.Size() == 1u);
    rig.connection->Commit(false);
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.lightmapAtlasAdds.Size() == 1u);
    const render::RenderLightmapAtlasAdd& add = frame.packets[0].changes.lightmapAtlasAdds[0];
    CHECK(add.id == first.Value());
    CHECK(add.desc.highQuality);
    CHECK(add.desc.coefficients.slot == rig.resources.TextureSlot(key.coefficients));
    CHECK(add.desc.skyOcclusion.slot == rig.resources.TextureSlot(key.skyOcclusion));
    CHECK(add.desc.staticShadow.slot == rig.resources.TextureSlot(key.staticShadow));
    rig.connection->Commit(true);

    rig.connection->UnuseLightmapAtlas(key);
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.lightmapAtlasAdds.IsEmpty());
    CHECK(frame.packets[0].changes.lightmapAtlasRemoves.IsEmpty());
    rig.connection->Commit(true);
    rig.connection->UnuseLightmapAtlas(key);
    CHECK(rig.resources.Find(key.coefficients)->releases == 0);
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.lightmapAtlasRemoves.Size() == 1u);
    CHECK(frame.packets[0].changes.lightmapAtlasRemoves[0] == first.Value());
    rig.connection->Commit(true);
    REQUIRE(rig.Settle());
    rig.connection->Update();
    for (const AssetId& texture : {key.coefficients, key.skyOcclusion, key.staticShadow}) {
        CHECK((rig.resources.Find(texture)->users == 0));
        CHECK((rig.resources.Find(texture)->releases == 1));
    }

    CHECK(rig.connection->LiveLightmapAtlases() == 0u);
    CHECK(rig.connection->PendingReleases() == 0u);
}

// Level의 atlas가 모두 준비될 때까지 인스턴스도 광원도 굽지 않은 것으로 답한다. 준비되면 한꺼번에
// 쓰고, Level이 내려가면 놓는다.
TEST(WorldIntegration_StaticLightingWaitsForEveryAtlasTexture) {
    AssetEnv env;
    REQUIRE(RegisterRegistryTypes(env));
    LitRenderRig rig(env);
    REQUIRE((rig.Connect() && rig.scene.MakeAuthor()));
    const AuthoredLevel source = rig.scene.Author(true);
    const ObjectHandle lamp = rig.scene.AuthorLight(source);
    REQUIRE((!lamp.IsNull() && rig.scene.MakeStatic(lamp)));
    LitSpec spec = SpecOf(LitAId, 1);
    spec.instanceKey = rig.scene.AuthoredKey(source);
    spec.lightKey = rig.scene.AuthoredKey(lamp);
    REQUIRE(rig.scene.Cook(Span<const LitSpec>(&spec, 1)));
    REQUIRE(rig.scene.MakeWorld(true));
    World& world = *rig.scene.world;
    RenderSceneStaticLighting lighting(rig.allocator);
    RenderSceneLightingChange change = lighting.Prepare(world, *rig.connection);
    CHECK((!change.answers && !change.usedLevels));

    const ObjectHandle level = rig.scene.Adopt(source, LitAId, {}, true);
    REQUIRE(rig.scene.rig.Settle());
    REQUIRE(rig.scene.registry->IsRegistered(level));
    const ObjectHandle component = rig.scene.FindComponent(spec.instanceKey);
    const ObjectHandle light = rig.scene.FindComponent(spec.lightKey);
    REQUIRE((!component.IsNull() && !light.IsNull()));
    change = lighting.Prepare(world, *rig.connection);
    CHECK((change.answers && !change.usedLevels));
    CHECK(lighting.PendingAtlases() == 1u);
    CHECK(lighting.FindInstance(world, component, 0, 1, {}).serial == 0u);
    CHECK(!lighting.FindLight(world, light).isValid);
    CHECK(!lighting.HasUsedLevels());

    SetTextureState(rig.resources, LitTextureIds[0], TextureRenderState::Ready);
    SetTextureState(rig.resources, LitTextureIds[2], TextureRenderState::Ready);
    change = lighting.Prepare(world, *rig.connection);
    CHECK((!change.answers && lighting.PendingAtlases() == 1u));

    SetTextureState(rig.resources, LitTextureIds[3], TextureRenderState::Ready);
    change = lighting.Prepare(world, *rig.connection);
    CHECK((change.answers && change.usedLevels));
    CHECK(lighting.PendingAtlases() == 0u);
    const RenderSceneInstanceLighting found = lighting.FindInstance(world, component, 0, 1, {});
    CHECK((found.serial != 0u && !found.desc.atlas.IsNull() && found.isBaked));
    CHECK(found.desc.texCoordIndex == 1u);
    CHECK((found.desc.coordinateScaleBias == Vec4(0.5f, 0.5f, 0.25f, 0.0f)));
    CHECK(found.desc.shadowChannelMask == 1u);
    CHECK(found.IsSame(lighting.FindInstance(world, component, 0, 1, {})));
    const RenderSceneLightLighting litLight = lighting.FindLight(world, light);
    CHECK((litLight.isValid && litLight.hasStaticLighting));
    // 결과에 없는 컴포넌트는 답이 없다.
    CHECK(lighting.FindInstance(world, light, 0, 1, {}).serial == 0u);
    change = lighting.Prepare(world, *rig.connection);
    CHECK((!change.answers && !change.usedLevels));

    // Actor가 아직 살아 있는 동안에는 atlas를 놓지 않는다.
    REQUIRE((world.DestroyLevel(level) && world.HasLevel(level)));
    change = lighting.Prepare(world, *rig.connection);
    CHECK((change.answers && !change.usedLevels));
    CHECK((lighting.HasUsedLevels() && rig.connection->LiveLightmapAtlases() == 1u));
    REQUIRE((world.Settle() && !world.HasLevel(level)));
    change = lighting.Prepare(world, *rig.connection);
    CHECK((change.usedLevels && change.sky));
    CHECK(!lighting.HasUsedLevels());
    CHECK(rig.connection->LiveLightmapAtlases() == 0u);
}

// 저품질 형식은 저품질 계수 텍스처와 계수 쌍 2·3을 쓰고 하늘 가림을 요청하지 않는다.
TEST(WorldIntegration_StaticLightingUsesLowQualityCoefficients) {
    AssetEnv env;
    REQUIRE(RegisterRegistryTypes(env));
    LitRenderRig rig(env);
    REQUIRE((rig.Connect(false) && rig.scene.MakeAuthor()));
    const AuthoredLevel source = rig.scene.Author(true);
    LitSpec spec = SpecOf(LitAId, 1);
    spec.instanceKey = rig.scene.AuthoredKey(source);
    REQUIRE(rig.scene.Cook(Span<const LitSpec>(&spec, 1)));
    REQUIRE(rig.scene.MakeWorld(true));
    SetTextureState(rig.resources, LitTextureIds[1], TextureRenderState::Ready);
    SetTextureState(rig.resources, LitTextureIds[3], TextureRenderState::Ready);
    REQUIRE(!rig.scene.Adopt(source, LitAId, {}, true).IsNull());
    REQUIRE(rig.scene.rig.Settle());
    RenderSceneStaticLighting lighting(rig.allocator);
    CHECK(lighting.Prepare(*rig.scene.world, *rig.connection).usedLevels);
    CHECK(rig.resources.Find(FixedId(LitTextureIds[0])) == nullptr);
    CHECK(rig.resources.Find(FixedId(LitTextureIds[2])) == nullptr);
    const RenderSceneInstanceLighting found = lighting.FindInstance(
        *rig.scene.world, rig.scene.FindComponent(spec.instanceKey), 0, 0, {});
    REQUIRE(found.serial != 0u);
    // 적재 규칙을 거친 LQ 값이다(음수 scale은 0).
    CHECK(found.desc.scaleVectors[0].x == 0.0f);
    CHECK(found.desc.scaleVectors[0].y == 1.0f);
    CHECK(found.desc.addVectors[0].y == 0.5f);
    lighting.Clear(rig.scene.world.Get(), *rig.connection);
    CHECK(rig.connection->LiveLightmapAtlases() == 0u);
}

// 고품질을 읽는 연결도 고품질 계수가 없는 자료는 저품질로 읽는다.
TEST(WorldIntegration_StaticLightingFallsBackToLowQuality) {
    AssetEnv env;
    REQUIRE(RegisterRegistryTypes(env));
    LitRenderRig rig(env);
    REQUIRE((rig.Connect() && rig.scene.MakeAuthor()));
    const AuthoredLevel source = rig.scene.Author(true);
    LitSpec spec = SpecOf(LitAId, 1);
    spec.instanceKey = rig.scene.AuthoredKey(source);
    spec.lowQualityOnly = true;
    REQUIRE(rig.scene.Cook(Span<const LitSpec>(&spec, 1)));
    REQUIRE(rig.scene.MakeWorld(true));
    SetTextureState(rig.resources, LitTextureIds[1], TextureRenderState::Ready);
    SetTextureState(rig.resources, LitTextureIds[3], TextureRenderState::Ready);
    REQUIRE(!rig.scene.Adopt(source, LitAId, {}, true).IsNull());
    REQUIRE(rig.scene.rig.Settle());
    RenderSceneStaticLighting lighting(rig.allocator);
    CHECK(lighting.Prepare(*rig.scene.world, *rig.connection).usedLevels);
    CHECK((lighting.HasUsedLevels() && lighting.UsesLowQualityLightmaps()));
    const RenderSceneInstanceLighting found = lighting.FindInstance(
        *rig.scene.world, rig.scene.FindComponent(spec.instanceKey), 0, 0, {});
    REQUIRE(found.serial != 0u);
    CHECK(found.desc.addVectors[0].y == 0.5f);
    lighting.Clear(rig.scene.world.Get(), *rig.connection);
}

// 정적 조명을 끈 프로젝트는 구운 자료가 있어도 atlas를 잡지 않고 굽지 않은 것으로 답한다.
TEST(WorldIntegration_StaticLightingCanBeDisallowed) {
    AssetEnv env;
    REQUIRE(RegisterRegistryTypes(env));
    LitRenderRig rig(env);
    REQUIRE((rig.Connect() && rig.scene.MakeAuthor()));
    rig.connection->SetStaticLighting(false);
    const AuthoredLevel source = rig.scene.Author(true);
    LitSpec spec = SpecOf(LitAId, 1);
    spec.instanceKey = rig.scene.AuthoredKey(source);
    REQUIRE(rig.scene.Cook(Span<const LitSpec>(&spec, 1)));
    REQUIRE(rig.scene.MakeWorld(true));
    REQUIRE(!rig.scene.Adopt(source, LitAId, {}, true).IsNull());
    REQUIRE(rig.scene.rig.Settle());
    RenderSceneStaticLighting lighting(rig.allocator);
    CHECK(!lighting.Prepare(*rig.scene.world, *rig.connection).usedLevels);
    CHECK((!lighting.HasUsedLevels() && lighting.PendingAtlases() == 0u));
    CHECK(rig.connection->LiveLightmapAtlases() == 0u);
    const ObjectHandle component = rig.scene.FindComponent(spec.instanceKey);
    CHECK(lighting.FindInstance(*rig.scene.world, component, 0, 0, {}).serial == 0u);
    lighting.Clear(rig.scene.world.Get(), *rig.connection);
}

// 텍스처 하나가 실패하면 그 Level은 굽지 않은 것으로 그리고 더 기다리지 않는다. Warning은 한
// 번이다. 텍스처가 회복하면 구운 조명을 쓴다.
TEST(WorldIntegration_StaticLightingFollowsAFailedTexture) {
    texture_cache_test::LogErrorCapture logs("WorldIntegration.RenderScene");
    REQUIRE(logs.started);
    AssetEnv env;
    REQUIRE(RegisterRegistryTypes(env));
    LitRenderRig rig(env);
    REQUIRE((rig.Connect() && rig.scene.MakeAuthor()));
    const AuthoredLevel source = rig.scene.Author(true);
    LitSpec spec = SpecOf(LitAId, 1);
    spec.instanceKey = rig.scene.AuthoredKey(source);
    REQUIRE(rig.scene.Cook(Span<const LitSpec>(&spec, 1)));
    REQUIRE(rig.scene.MakeWorld(true));
    SetTextureState(rig.resources, LitTextureIds[0], TextureRenderState::Ready);
    SetTextureState(rig.resources, LitTextureIds[2], TextureRenderState::Failed);
    SetTextureState(rig.resources, LitTextureIds[3], TextureRenderState::Ready);
    REQUIRE(!rig.scene.Adopt(source, LitAId, {}, true).IsNull());
    REQUIRE(rig.scene.rig.Settle());
    RenderSceneStaticLighting lighting(rig.allocator);
    const ObjectHandle component = rig.scene.FindComponent(spec.instanceKey);
    // 다시 올리는 동안(Uploading)에도 기다리는 것으로 세지 않는다.
    for (const TextureRenderState state :
         {TextureRenderState::Failed, TextureRenderState::Failed, TextureRenderState::Uploading}) {
        SetTextureState(rig.resources, LitTextureIds[2], state);
        const RenderSceneLightingChange change =
            lighting.Prepare(*rig.scene.world, *rig.connection);
        CHECK((!change.usedLevels && !change.sky));
        CHECK((lighting.PendingAtlases() == 0u && !lighting.HasUsedLevels()));
        CHECK(lighting.FindInstance(*rig.scene.world, component, 0, 0, {}).serial == 0u);
        CHECK(logs.Warnings() == 1);
    }

    SetTextureState(rig.resources, LitTextureIds[2], TextureRenderState::Ready);
    RenderSceneLightingChange change = lighting.Prepare(*rig.scene.world, *rig.connection);
    CHECK((change.answers && change.usedLevels && change.sky && lighting.HasUsedLevels()));
    CHECK(lighting.FindInstance(*rig.scene.world, component, 0, 0, {}).serial != 0u);
    change = lighting.Prepare(*rig.scene.world, *rig.connection);
    CHECK((!change.answers && !change.usedLevels && !change.sky));
    lighting.Clear(rig.scene.world.Get(), *rig.connection);
    CHECK(rig.connection->LiveLightmapAtlases() == 0u);
}

// 장면은 구운 Static 광원을 준비된 때에 거두고, Level이 조명 자료를 잃으면 다시 보낸다. 준비하는
// 동안의 atlas는 pendingLoads에 센다.
TEST(WorldIntegration_BakedStaticLightIsWithdrawn) {
    AssetEnv env;
    REQUIRE((RegisterRegistryTypes(env) && RegisterWorldIntegrationTypes(env.modules).IsOk()));
    LitRenderRig rig(env);
    REQUIRE((rig.Connect() && rig.scene.MakeAuthor()));
    const AuthoredLevel source = rig.scene.Author(true);
    const ObjectHandle lamp = rig.scene.AuthorLight(source);
    REQUIRE((!lamp.IsNull() && rig.scene.MakeStatic(lamp)));
    LitSpec spec = SpecOf(LitAId, 1);
    spec.lightKey = rig.scene.AuthoredKey(lamp);
    REQUIRE(rig.scene.Cook(Span<const LitSpec>(&spec, 1)));
    const WorldSubsystemType render = RenderSceneSubsystem::Type();
    REQUIRE(rig.scene.MakeWorld(true, false, &render));
    World& world = *rig.scene.world;
    auto* scene = world.GetSubsystem<RenderSceneSubsystem>();
    REQUIRE((scene != nullptr && scene->AttachConnection(rig.connection.Get())));
    const ObjectHandle level = rig.scene.Adopt(source, LitAId, {}, true);
    REQUIRE((world.BeginPlay() && rig.scene.rig.Settle() && world.Tick(1.0 / 60.0)));

    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets.Size() == 1u);
    REQUIRE(frame.packets[0].changes.lightAdds.Size() == 1u);
    const render::RenderLightId sent = frame.packets[0].changes.lightAdds[0].id;
    CHECK(frame.packets[0].changes.pendingLoads == 1u);

    for (const uint64 texture : {LitTextureIds[0], LitTextureIds[2], LitTextureIds[3]}) {
        SetTextureState(rig.resources, texture, TextureRenderState::Ready);
    }

    // 거부된 packet의 제거는 다시 실린다.
    REQUIRE(rig.Frame(frame, false));
    CHECK(frame.packets[0].changes.lightRemoves.Size() == 1u);
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.lightRemoves.Size() == 1u);
    CHECK(frame.packets[0].changes.lightRemoves[0] == sent);
    CHECK(frame.packets[0].changes.lightAdds.IsEmpty());
    CHECK(frame.packets[0].changes.lightmapAtlasAdds.Size() == 1u);
    CHECK(frame.packets[0].changes.pendingLoads == 0u);
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.lightRemoves.IsEmpty());
    CHECK(frame.packets[0].changes.lightAdds.IsEmpty());

    REQUIRE(world.SetLevelLightingData(level, AssetId{}));
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.lightAdds.Size() == 1u);
    CHECK(!(frame.packets[0].changes.lightAdds[0].id == sent));
    CHECK(frame.packets[0].changes.lightmapAtlasRemoves.Size() == 1u);
    REQUIRE(scene->AttachConnection(nullptr));
}

// 구운 directional은 하늘의 태양으로 남아야 하므로 거두지 않고 표시만 바꾼다.
TEST(WorldIntegration_BakedSunStaysMarked) {
    AssetEnv env;
    REQUIRE((RegisterRegistryTypes(env) && RegisterWorldIntegrationTypes(env.modules).IsOk()));
    LitRenderRig rig(env);
    REQUIRE((rig.Connect() && rig.scene.MakeAuthor()));
    const AuthoredLevel source = rig.scene.Author(true);
    const ObjectHandle sun = rig.scene.AuthorLight<DirectionalLightComponent>(source);
    REQUIRE((!sun.IsNull() && rig.scene.MakeStatic(sun)));
    LitSpec spec = SpecOf(LitAId, 1);
    spec.lightKey = rig.scene.AuthoredKey(sun);
    const ObjectHandle level = rig.Play(source, spec, [](ObjectHandle) noexcept { return true; });
    REQUIRE(!level.IsNull());
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.lightAdds.Size() == 1u);
    const render::RenderLightId sent = frame.packets[0].changes.lightAdds[0].id;
    CHECK(!frame.packets[0].changes.lightAdds[0].desc.directLightingBaked);

    MakeTexturesReady(rig.resources);
    // 거부된 packet의 표시는 다시 실린다.
    for (const bool accepted : {false, true}) {
        REQUIRE(rig.Frame(frame, accepted));
        CHECK(frame.packets[0].changes.lightRemoves.IsEmpty());
        REQUIRE(frame.packets[0].changes.lightUpdates.Size() == 1u);
        CHECK(frame.packets[0].changes.lightUpdates[0].id == sent);
        CHECK(frame.packets[0].changes.lightUpdates[0].desc.directLightingBaked);
    }

    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.lightUpdates.IsEmpty());
    REQUIRE(rig.scene.world->SetLevelLightingData(level, AssetId{}));
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.lightUpdates.Size() == 1u);
    CHECK(!frame.packets[0].changes.lightUpdates[0].desc.directLightingBaked);
    REQUIRE(rig.subsystem->AttachConnection(nullptr));
}

// Stationary 광원은 거두지 않는다. 구운 결과가 준비되면 유효 표시와 그림자 채널을 다시 보낸다.
TEST(WorldIntegration_StationaryLightGetsShadowChannel) {
    constexpr int32 Channel = 2;
    AssetEnv env;
    REQUIRE((RegisterRegistryTypes(env) && RegisterWorldIntegrationTypes(env.modules).IsOk()));
    LitRenderRig rig(env);
    REQUIRE((rig.Connect() && rig.scene.MakeAuthor()));
    const AuthoredLevel source = rig.scene.Author(true);
    const ObjectHandle lamp = rig.scene.AuthorLight<PointLightComponent>(source);
    REQUIRE((!lamp.IsNull() && rig.scene.MakeMobility(lamp, ComponentMobility::Stationary)));
    LitSpec spec = SpecOf(LitAId, 1);
    spec.lightKey = rig.scene.AuthoredKey(lamp);
    spec.hasStaticLighting = false;
    spec.shadowMapChannel = Channel;
    const ObjectHandle level = rig.Play(source, spec, [](ObjectHandle) noexcept { return true; });
    REQUIRE(!level.IsNull());
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.lightAdds.Size() == 1u);
    const render::RenderLightAdd added = frame.packets[0].changes.lightAdds[0];
    CHECK(added.desc.mobility == render::RenderLightMobility::Stationary);
    CHECK((added.desc.castShadows && added.desc.castStaticShadows && added.desc.inGameScene));
    CHECK(!added.desc.precomputedValid);
    CHECK(added.desc.shadowMapChannel == render::RenderNoShadowMapChannel);

    MakeTexturesReady(rig.resources);
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.lightRemoves.IsEmpty());
    REQUIRE(frame.packets[0].changes.lightUpdates.Size() == 1u);
    const render::RenderLightUpdate updated = frame.packets[0].changes.lightUpdates[0];
    CHECK(updated.id == added.id);
    CHECK((updated.desc.precomputedValid && updated.desc.shadowMapChannel == Channel));
    CHECK(!updated.desc.directLightingBaked);

    REQUIRE(rig.scene.world->SetLevelLightingData(level, AssetId{}));
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.lightUpdates.Size() == 1u);
    CHECK(!frame.packets[0].changes.lightUpdates[0].desc.precomputedValid);
    CHECK(frame.packets[0].changes.lightUpdates[0].desc.shadowMapChannel ==
          render::RenderNoShadowMapChannel);
    REQUIRE(rig.subsystem->AttachConnection(nullptr));
}

// 라이트맵 없이 빛을 가리기만 한 물체는 라이트맵이 없고, 구운 결과에 있다는 답만 있다.
TEST(WorldIntegration_StaticLightingFindsOccluders) {
    AssetEnv env;
    REQUIRE(RegisterRegistryTypes(env));
    LitRenderRig rig(env);
    REQUIRE((rig.Connect() && rig.scene.MakeAuthor()));
    const AuthoredLevel source = rig.scene.Author(true);
    LitSpec spec = SpecOf(LitAId, 1);
    spec.instanceKey = rig.scene.AuthoredKey(source);
    spec.occluderOnly = true;
    REQUIRE(rig.scene.Cook(Span<const LitSpec>(&spec, 1)));
    MakeTexturesReady(rig.resources);
    REQUIRE(rig.scene.MakeWorld(true));
    REQUIRE(!rig.scene.Adopt(source, LitAId, {}, true).IsNull());
    REQUIRE(rig.scene.rig.Settle());
    RenderSceneStaticLighting lighting(rig.allocator);
    (void)lighting.Prepare(*rig.scene.world, *rig.connection);
    const RenderSceneInstanceLighting found = lighting.FindInstance(
        *rig.scene.world, rig.scene.FindComponent(spec.instanceKey), 0, 0, {});
    CHECK((found.isBaked && found.serial != 0u && found.desc.atlas.IsNull()));
    CHECK(!found.IsSame(RenderSceneInstanceLighting{}));
    lighting.Clear(rig.scene.world.Get(), *rig.connection);
}

// 정적 메시 인스턴스는 자료가 준비되면 새 id로 다시 놓이고, 자료가 내려가면 라이트맵 없이 다시
// 놓인다. 메시에 라이트맵 UV 채널이 없으면 라이트맵 없이 놓이고 그림자를 구웠다는 표지만 받는다.
TEST(WorldIntegration_LightmappedInstanceIsReplaced) {
    constexpr uint32 LightmapChannel = 1;
    for (const uint32 texCoordCount : {LightmapChannel + 1, LightmapChannel}) {
        const bool hasChannel = texCoordCount > LightmapChannel;
        AssetEnv env;
        REQUIRE((RegisterRegistryTypes(env) && RegisterWorldIntegrationTypes(env.modules).IsOk()));
        LitRenderRig rig(env);
        REQUIRE((rig.Connect() && rig.scene.MakeAuthor()));
        const AuthoredLevel source = rig.scene.Author(true);
        const ObjectHandle authored = rig.AuthorStaticMesh(source);
        REQUIRE(!authored.IsNull());
        LitSpec spec = SpecOf(LitAId, 1);
        spec.instanceKey = rig.scene.AuthoredKey(authored);
        rig.resources.meshDesc.texCoordCount = texCoordCount;
        rig.resources.lightmapTexCoordIndex = LightmapChannel;
        rig.resources.Ensure(MaterialAsset).state = MaterialRenderState::Ready;
        const ObjectHandle level = rig.Play(source, spec, [&](ObjectHandle) noexcept {
            const ObjectHandle mesh = rig.scene.FindComponent(spec.instanceKey);
            return SetTestMesh(*rig.scene.world, rig.allocator, mesh, MaterialAsset);
        });
        REQUIRE(!level.IsNull());
        RenderSceneFrame frame;
        REQUIRE(rig.Frame(frame));
        REQUIRE(frame.packets[0].changes.adds.Size() == 1u);
        const render::RenderInstanceId first = frame.packets[0].changes.adds[0].id;
        constexpr uint32 StaticFlags =
            render::RenderInstanceCastsStaticShadow | render::RenderInstanceBakedOccluder;
        CHECK(frame.packets[0].changes.adds[0].desc.staticLighting.atlas.IsNull());
        CHECK((frame.packets[0].changes.adds[0].desc.flags & StaticFlags) ==
              render::RenderInstanceCastsStaticShadow);

        MakeTexturesReady(rig.resources);
        REQUIRE(rig.Frame(frame));
        const render::SceneChangeList& lit = frame.packets[0].changes;
        REQUIRE((lit.adds.Size() == 1u && lit.removes.Size() == 1u));
        CHECK(lit.removes[0] == first);
        const render::RenderInstanceId second = lit.adds[0].id;
        CHECK(!(second == first));
        CHECK(lit.adds[0].desc.staticLighting.atlas.IsNull() == !hasChannel);
        CHECK(lit.adds[0].desc.staticLighting.texCoordIndex == (hasChannel ? LightmapChannel : 0));
        CHECK((lit.adds[0].desc.flags & StaticFlags) == StaticFlags);
        // 라이트맵이 없는 정적 물체만 볼륨 라이트맵의 한 점 그림자를 읽는다.
        CHECK(((lit.adds[0].desc.flags & render::RenderInstanceSingleSampleStationaryShadow) !=
               0) == !hasChannel);

        REQUIRE(rig.Frame(frame));
        CHECK(frame.packets[0].changes.adds.IsEmpty());
        REQUIRE(rig.scene.world->SetLevelLightingData(level, AssetId{}));
        REQUIRE(rig.Frame(frame));
        const render::SceneChangeList& unlit = frame.packets[0].changes;
        REQUIRE((unlit.adds.Size() == 1u && unlit.removes.Size() == 1u));
        CHECK(unlit.removes[0] == second);
        CHECK(unlit.adds[0].desc.staticLighting.atlas.IsNull());
        CHECK((unlit.adds[0].desc.flags & StaticFlags) == render::RenderInstanceCastsStaticShadow);
        REQUIRE(rig.subsystem->AttachConnection(nullptr));
    }
}

// 편집기가 준 질의의 답은 라이트맵이 없는 정적 메시의 인스턴스에만 실린다(Ignis 14.19.3절). 답이
// 바뀌고 다시 물으라고 해야 인스턴스를 다시 만든다. 라이트맵 UV가 없는 메시는 묻지 않는다.
// Movable은 굽는 쪽이 정하도록 묻고, 구운 결과가 와도 그 답을 쓴다.
TEST(WorldIntegration_UnbuiltLightmapFollowsTheQuery) {
    struct Answers {
        uint32 resolution = 62;
        uint32 asked = 0;
        render::RenderLightmapTexelMark mark = render::RenderLightmapTexelMark::Outside;
    };
    constexpr uint32 LightmapChannel = 1;
    for (const uint32 step : {0u, 1u, 2u}) {
        const bool hasChannel = step != 1;
        const bool movable = step == 2;
        const uint32 texCoordCount = hasChannel ? LightmapChannel + 1 : LightmapChannel;
        AssetEnv env;
        REQUIRE((RegisterRegistryTypes(env) && RegisterWorldIntegrationTypes(env.modules).IsOk()));
        LitRenderRig rig(env);
        REQUIRE((rig.Connect() && rig.scene.MakeAuthor()));
        const AuthoredLevel source = rig.scene.Author(true);
        const ObjectHandle authored = rig.AuthorStaticMesh(source);
        REQUIRE(!authored.IsNull());
        LitSpec spec = SpecOf(LitAId, 1);
        spec.instanceKey = rig.scene.AuthoredKey(authored);
        rig.resources.meshDesc.texCoordCount = texCoordCount;
        rig.resources.lightmapTexCoordIndex = LightmapChannel;
        rig.resources.Ensure(MaterialAsset).state = MaterialRenderState::Ready;
        const ObjectHandle level = rig.Play(source, spec, [&](ObjectHandle) noexcept {
            const ObjectHandle mesh = rig.scene.FindComponent(spec.instanceKey);
            if (movable) {
                (void)rig.scene.world->With<StaticMeshComponent>(
                    mesh, [](StaticMeshComponent& component) noexcept {
                        component.SetMobility(ComponentMobility::Movable);
                    });
            }

            return SetTestMesh(*rig.scene.world, rig.allocator, mesh, MaterialAsset);
        });
        REQUIRE(!level.IsNull());
        Answers answers;
        RenderUnbuiltLightmapQuery query;
        query.context = &answers;
        query.find = [](void* context, World&, ObjectHandle) noexcept {
            auto* const values = static_cast<Answers*>(context);
            ++values->asked;
            return RenderUnbuiltLightmap{values->resolution, values->mark};
        };
        RenderSceneFrame frame;
        REQUIRE(rig.Frame(frame));
        REQUIRE(frame.packets[0].changes.adds.Size() == 1u);
        CHECK(frame.packets[0].changes.adds[0].desc.unbuiltLightmap ==
              render::RenderUnbuiltLightmapDesc{});

        rig.subsystem->SetUnbuiltLightmapQuery(query);
        REQUIRE(rig.Frame(frame));
        CHECK((answers.asked != 0u) == hasChannel);
        REQUIRE(frame.packets[0].changes.adds.Size() == (hasChannel ? 1u : 0u));
        if (hasChannel) {
            CHECK(frame.packets[0].changes.removes.Size() == 1u);
            CHECK((frame.packets[0].changes.adds[0].desc.unbuiltLightmap ==
                   render::RenderUnbuiltLightmapDesc{62, LightmapChannel}));

            // 다시 묻지 않으면 새 답을 모르고, 같은 답이면 다시 만들지 않는다.
            answers.resolution = 126;
            const uint32 asked = answers.asked;
            REQUIRE(rig.Frame(frame));
            CHECK((answers.asked == asked && frame.packets[0].changes.adds.IsEmpty()));
            rig.subsystem->InvalidateUnbuiltLightmaps();
            REQUIRE(rig.Frame(frame));
            REQUIRE(frame.packets[0].changes.adds.Size() == 1u);
            CHECK(frame.packets[0].changes.adds[0].desc.unbuiltLightmap.innerResolution == 126u);

            // 물체의 texel 상태만 바뀌어도 다시 만든다(Ignis 14.19.6절).
            answers.mark = render::RenderLightmapTexelMark::Invalid;
            rig.subsystem->InvalidateUnbuiltLightmaps();
            REQUIRE(rig.Frame(frame));
            REQUIRE(frame.packets[0].changes.adds.Size() == 1u);
            CHECK(frame.packets[0].changes.adds[0].desc.unbuiltLightmap.mark ==
                  render::RenderLightmapTexelMark::Invalid);
            rig.subsystem->InvalidateUnbuiltLightmaps();
            REQUIRE(rig.Frame(frame));
            CHECK(frame.packets[0].changes.adds.IsEmpty());

            // 라이트맵을 쓰게 되면 비운다.
            MakeTexturesReady(rig.resources);
            REQUIRE(rig.Frame(frame));
            if (movable) {
                CHECK(frame.packets[0].changes.adds.IsEmpty());
                REQUIRE(rig.subsystem->AttachConnection(nullptr));
                continue;
            }

            REQUIRE(frame.packets[0].changes.adds.Size() == 1u);
            CHECK(!frame.packets[0].changes.adds[0].desc.staticLighting.atlas.IsNull());
            CHECK(frame.packets[0].changes.adds[0].desc.unbuiltLightmap.innerResolution == 0u);
        }

        REQUIRE(rig.subsystem->AttachConnection(nullptr));
    }
}

// 그리는 LOD의 라이트맵을 읽는다. 그 LOD를 굽지 않았으면 굽지 않은 것으로 그리고, LOD들이 정적
// 조명을 나눠 쓰는 메시는 LOD 0의 것을 읽는다.
TEST(WorldIntegration_LightmapFollowsRenderLod) {
    // 1이 LOD 0이다(StaticMeshComponent::SetForcedLodModel).
    constexpr int32 SecondLodModel = 2;
    for (const bool sharesLods : {false, true}) {
        AssetEnv env;
        REQUIRE((RegisterRegistryTypes(env) && RegisterWorldIntegrationTypes(env.modules).IsOk()));
        LitRenderRig rig(env);
        REQUIRE((rig.Connect() && rig.scene.MakeAuthor()));
        const AuthoredLevel source = rig.scene.Author(true);
        const ObjectHandle authored = rig.AuthorStaticMesh(source);
        REQUIRE(!authored.IsNull());
        LitSpec spec = SpecOf(LitAId, 1);
        spec.instanceKey = rig.scene.AuthoredKey(authored);
        rig.resources.meshDesc.texCoordCount = 1;
        rig.resources.shareLightmapLods = sharesLods;
        rig.resources.Ensure(MaterialAsset).state = MaterialRenderState::Ready;
        MakeTexturesReady(rig.resources);
        const ObjectHandle level = rig.Play(source, spec, [&](ObjectHandle) noexcept {
            const ObjectHandle mesh = rig.scene.FindComponent(spec.instanceKey);
            return SetTestMesh(*rig.scene.world, rig.allocator, mesh, MaterialAsset) &&
                   IsTrue(rig.scene.world->With<StaticMeshComponent>(
                       mesh, [](StaticMeshComponent& component) noexcept {
                           return component.SetForcedLodModel(SecondLodModel).IsOk();
                       }));
        });
        REQUIRE(!level.IsNull());
        RenderSceneFrame frame;
        REQUIRE(rig.Frame(frame));
        REQUIRE(frame.packets[0].changes.adds.Size() == 1u);
        CHECK(frame.packets[0].changes.adds[0].desc.staticLighting.atlas.IsNull() == !sharesLods);
        REQUIRE(rig.subsystem->AttachConnection(nullptr));
    }
}

// 새 LOD를 기다리며 남아 있는 옛 LOD 인스턴스도 화면에 있으므로 새 구운 조명을 받는다(놓인 atlas를
// 가리키면 안 된다). 새 id로 바뀐 옛 인스턴스를 렌더러가 아직 모르면 제거를 싣지 않는다.
TEST(WorldIntegration_WaitingLodKeepsInstanceLit) {
    enum class Ending : uint8 {
        // 라이트맵을 받은 옛 LOD가 렌더러에 간 뒤 새 LOD가 준비된다.
        LodReadyLater,
        // 라이트맵과 새 LOD가 같은 프레임에 준비된다.
        LodReadyTogether,
        // 새 LOD를 기다리는 동안 구운 결과가 내려간다.
        LightingRemoved,
        // 라이트맵을 받은 옛 LOD를 렌더러가 거부한 뒤 그 LOD로 되돌아간다.
        RevertAfterRejection
    };

    constexpr Ending Endings[] = {Ending::LodReadyLater, Ending::LodReadyTogether,
                                  Ending::LightingRemoved, Ending::RevertAfterRejection};
    for (const Ending ending : Endings) {
        AssetEnv env;
        REQUIRE((RegisterRegistryTypes(env) && RegisterWorldIntegrationTypes(env.modules).IsOk()));
        LitRenderRig rig(env);
        REQUIRE((rig.Connect() && rig.scene.MakeAuthor()));
        const AuthoredLevel source = rig.scene.Author(true);
        const ObjectHandle authored = rig.AuthorStaticMesh(source);
        REQUIRE(!authored.IsNull());
        LitSpec spec = SpecOf(LitAId, 1);
        spec.instanceKey = rig.scene.AuthoredKey(authored);
        rig.resources.meshDesc.texCoordCount = 1;
        rig.resources.shareLightmapLods = true;
        rig.resources.Ensure(MaterialAsset).state = MaterialRenderState::Ready;
        const ObjectHandle level = rig.Play(source, spec, [&](ObjectHandle) noexcept {
            const ObjectHandle mesh = rig.scene.FindComponent(spec.instanceKey);
            return SetTestMesh(*rig.scene.world, rig.allocator, mesh, MaterialAsset);
        });
        REQUIRE(!level.IsNull());
        const auto forceLod = [&](int32 lod) noexcept {
            return IsTrue(rig.scene.world->With<StaticMeshComponent>(
                rig.scene.FindComponent(spec.instanceKey),
                [lod](StaticMeshComponent& component) noexcept {
                    // 1이 LOD 0이다.
                    return component.SetForcedLodModel(lod + 1).IsOk();
                }));
        };
        RenderSceneFrame frame;
        REQUIRE(rig.Frame(frame));
        REQUIRE(frame.packets[0].changes.adds.Size() == 1u);
        const render::RenderInstanceId unlit = frame.packets[0].changes.adds[0].id;
        const render::RenderMeshId oldMesh = frame.packets[0].changes.adds[0].desc.mesh;

        rig.resources.waitingLod = 1;
        REQUIRE(forceLod(1));
        REQUIRE(rig.Frame(frame));
        CHECK((frame.packets[0].changes.adds.IsEmpty() &&
               frame.packets[0].changes.removes.IsEmpty()));

        MakeTexturesReady(rig.resources);
        if (ending == Ending::LodReadyTogether) {
            rig.resources.waitingLod = NumericLimits<uint32>::Max();
        }

        REQUIRE(rig.Frame(frame, ending != Ending::RevertAfterRejection));
        REQUIRE((frame.packets[0].changes.adds.Size() == 1u &&
                 frame.packets[0].changes.removes.Size() == 1u));
        CHECK(frame.packets[0].changes.removes[0] == unlit);
        const render::RenderInstanceId lit = frame.packets[0].changes.adds[0].id;
        CHECK(!frame.packets[0].changes.adds[0].desc.staticLighting.atlas.IsNull());
        CHECK((frame.packets[0].changes.adds[0].desc.mesh == oldMesh) ==
              (ending != Ending::LodReadyTogether));

        if (ending == Ending::LodReadyLater) {
            REQUIRE(rig.Frame(frame));
            CHECK((frame.packets[0].changes.adds.IsEmpty() &&
                   frame.packets[0].changes.removes.IsEmpty()));
            rig.resources.waitingLod = NumericLimits<uint32>::Max();
            REQUIRE(rig.Frame(frame));
            // 새 조명을 받은 행이 렌더러에 있으므로 메시만 바꾼다.
            REQUIRE(frame.packets[0].changes.meshUpdates.Size() == 1u);
            CHECK((frame.packets[0].changes.adds.IsEmpty() &&
                   frame.packets[0].changes.removes.IsEmpty()));
            const render::RenderInstanceMeshUpdate& swap = frame.packets[0].changes.meshUpdates[0];
            CHECK((swap.id == lit && !(swap.mesh == oldMesh)));
            CHECK(!swap.staticLighting.atlas.IsNull());
        } else if (ending == Ending::LightingRemoved) {
            REQUIRE(rig.scene.world->SetLevelLightingData(level, AssetId{}));
            REQUIRE(rig.Frame(frame));
            REQUIRE((frame.packets[0].changes.adds.Size() == 1u &&
                     frame.packets[0].changes.removes.Size() == 1u));
            CHECK(frame.packets[0].changes.removes[0] == lit);
            CHECK(frame.packets[0].changes.adds[0].desc.mesh == oldMesh);
            CHECK(frame.packets[0].changes.adds[0].desc.staticLighting.atlas.IsNull());
            CHECK(frame.packets[0].changes.lightmapAtlasRemoves.Size() == 1u);
        } else if (ending == Ending::RevertAfterRejection) {
            REQUIRE(forceLod(0));
            REQUIRE(rig.Frame(frame));
            REQUIRE((frame.packets[0].changes.adds.Size() == 1u &&
                     frame.packets[0].changes.removes.Size() == 1u));
            CHECK(frame.packets[0].changes.removes[0] == unlit);
            CHECK(frame.packets[0].changes.adds[0].id == lit);
            CHECK(frame.packets[0].changes.adds[0].desc.mesh == oldMesh);
        }

        REQUIRE(rig.Frame(frame));
        CHECK((frame.packets[0].changes.adds.IsEmpty() &&
               frame.packets[0].changes.removes.IsEmpty()));
        if (ending != Ending::LightingRemoved) {
            CHECK(rig.subsystem->LivePrimitives() == 1u);
            CHECK(rig.subsystem->PendingPrimitives() == 0u);
        }

        REQUIRE(rig.subsystem->AttachConnection(nullptr));
    }
}

// 메시 교체가 거부된 사이에 구운 조명이 준비되면 새 LOD의 라이트맵을 싣는다. 그리던 LOD의 조명도
// 바뀌었으면 물려받을 행이 없으므로 빼고 넣는다.
TEST(WorldIntegration_RejectedMeshSwapFollowsLighting) {
    for (const bool sharesLods : {false, true}) {
        AssetEnv env;
        REQUIRE((RegisterRegistryTypes(env) && RegisterWorldIntegrationTypes(env.modules).IsOk()));
        LitRenderRig rig(env);
        REQUIRE((rig.Connect() && rig.scene.MakeAuthor()));
        const AuthoredLevel source = rig.scene.Author(true);
        const ObjectHandle authored = rig.AuthorStaticMesh(source);
        REQUIRE(!authored.IsNull());
        LitSpec spec = SpecOf(LitAId, 1);
        spec.instanceKey = rig.scene.AuthoredKey(authored);
        rig.resources.meshDesc.texCoordCount = 1;
        // 나눠 쓰지 않으면 LOD 0만 구웠다.
        rig.resources.shareLightmapLods = sharesLods;
        rig.resources.Ensure(MaterialAsset).state = MaterialRenderState::Ready;
        const auto forceLod = [&](int32 lod) noexcept {
            return IsTrue(rig.scene.world->With<StaticMeshComponent>(
                rig.scene.FindComponent(spec.instanceKey),
                [lod](StaticMeshComponent& component) noexcept {
                    // 1이 LOD 0이다.
                    return component.SetForcedLodModel(lod + 1).IsOk();
                }));
        };
        const ObjectHandle level = rig.Play(source, spec, [&](ObjectHandle) noexcept {
            const ObjectHandle mesh = rig.scene.FindComponent(spec.instanceKey);
            return SetTestMesh(*rig.scene.world, rig.allocator, mesh, MaterialAsset) && forceLod(1);
        });
        REQUIRE(!level.IsNull());
        RenderSceneFrame frame;
        REQUIRE(rig.Frame(frame));
        REQUIRE(frame.packets[0].changes.adds.Size() == 1u);
        const render::RenderInstanceId unlit = frame.packets[0].changes.adds[0].id;
        const render::RenderMeshId oldMesh = frame.packets[0].changes.adds[0].desc.mesh;

        REQUIRE(forceLod(0));
        REQUIRE(rig.Frame(frame, false));
        REQUIRE(frame.packets[0].changes.meshUpdates.Size() == 1u);
        CHECK(frame.packets[0].changes.meshUpdates[0].staticLighting.atlas.IsNull());

        MakeTexturesReady(rig.resources);
        REQUIRE(rig.Frame(frame));
        const render::SceneChangeList& changes = frame.packets[0].changes;
        render::RenderInstanceId drawn = unlit;
        if (sharesLods) {
            REQUIRE((changes.adds.Size() == 1u && changes.removes.Size() == 1u));
            CHECK((changes.meshUpdates.IsEmpty() && changes.removes[0] == unlit));
            CHECK(!(changes.adds[0].desc.mesh == oldMesh));
            CHECK(!changes.adds[0].desc.staticLighting.atlas.IsNull());
            drawn = changes.adds[0].id;
        } else {
            REQUIRE(changes.meshUpdates.Size() == 1u);
            CHECK((changes.adds.IsEmpty() && changes.removes.IsEmpty()));
            CHECK(changes.meshUpdates[0].id == unlit);
            CHECK(!(changes.meshUpdates[0].mesh == oldMesh));
            CHECK(!changes.meshUpdates[0].staticLighting.atlas.IsNull());
        }

        CHECK(rig.subsystem->FindInstanceLod(drawn) == 0u);
        CHECK(rig.subsystem->LivePrimitives() == 1u);
        REQUIRE(rig.Frame(frame));
        CHECK((frame.packets[0].changes.adds.IsEmpty() &&
               frame.packets[0].changes.removes.IsEmpty() &&
               frame.packets[0].changes.meshUpdates.IsEmpty()));
        REQUIRE(rig.subsystem->AttachConnection(nullptr));
    }
}

// 렌더러의 준비를 기다리는 사이에 그리던 LOD의 구운 조명이 바뀌면 요청을 거두고 빼고 넣는다.
TEST(WorldIntegration_RelitInstanceCancelsMeshPrepare) {
    AssetEnv env;
    REQUIRE((RegisterRegistryTypes(env) && RegisterWorldIntegrationTypes(env.modules).IsOk()));
    LitRenderRig rig(env);
    REQUIRE((rig.Connect() && rig.scene.MakeAuthor()));
    const AuthoredLevel source = rig.scene.Author(true);
    const ObjectHandle authored = rig.AuthorStaticMesh(source);
    REQUIRE(!authored.IsNull());
    LitSpec spec = SpecOf(LitAId, 1);
    spec.instanceKey = rig.scene.AuthoredKey(authored);
    rig.resources.meshDesc.texCoordCount = 1;
    rig.resources.shareLightmapLods = true;
    rig.resources.Ensure(MaterialAsset).state = MaterialRenderState::Ready;
    const auto forceLod = [&](int32 lod) noexcept {
        return IsTrue(rig.scene.world->With<StaticMeshComponent>(
            rig.scene.FindComponent(spec.instanceKey),
            [lod](StaticMeshComponent& component) noexcept {
                // 1이 LOD 0이다.
                return component.SetForcedLodModel(lod + 1).IsOk();
            }));
    };
    const ObjectHandle level = rig.Play(source, spec, [&](ObjectHandle) noexcept {
        const ObjectHandle mesh = rig.scene.FindComponent(spec.instanceKey);
        return SetTestMesh(*rig.scene.world, rig.allocator, mesh, MaterialAsset) && forceLod(1);
    });
    REQUIRE(!level.IsNull());
    // 준비 요청은 LOD를 고를 view가 있는 장면만 한다.
    const RenderSceneViewSource views = [](void*, World&, Span<render::ViewDesc> out) noexcept {
        out[0].id = render::ViewId{SlotHandle{0, 1}};
        out[0].renderSize = IntVec2(100, 100);
        out[0].bufferSize = IntVec2(100, 100);
        out[0].outputSize = IntVec2(100, 100);
        return 1u;
    };
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame, true, views));
    REQUIRE(frame.packets[0].changes.adds.Size() == 1u);
    const render::RenderInstanceId unlit = frame.packets[0].changes.adds[0].id;

    REQUIRE(forceLod(0));
    REQUIRE(rig.Frame(frame, true, views));
    REQUIRE(frame.packets[0].changes.meshPrepares.Size() == 1u);
    CHECK(frame.packets[0].changes.meshUpdates.IsEmpty());
    const SharedPtr<render::RenderMeshPrepareSource> prepare =
        frame.packets[0].changes.meshPrepares[0].source;
    REQUIRE((prepare && prepare->IsWaiting()));

    MakeTexturesReady(rig.resources);
    REQUIRE(rig.Frame(frame, true, views));
    const render::SceneChangeList& changes = frame.packets[0].changes;
    CHECK(!prepare->IsWaiting());
    REQUIRE((changes.adds.Size() == 1u && changes.removes.Size() == 1u));
    CHECK((changes.meshUpdates.IsEmpty() && changes.meshPrepares.IsEmpty()));
    CHECK(changes.removes[0] == unlit);
    CHECK(!changes.adds[0].desc.staticLighting.atlas.IsNull());
    CHECK(rig.subsystem->FindInstanceLod(changes.adds[0].id) == 0u);
    CHECK(rig.subsystem->LivePrimitives() == 1u);
    REQUIRE(rig.subsystem->AttachConnection(nullptr));
}

// 구운 조명이 바뀌어 빼고 넣은 인스턴스는 간접 메시를 추가와 같은 packet에 다시 싣는다. packet이
// 거부되면 다시 넣을 때도 함께 싣는다.
TEST(WorldIntegration_RelitInstanceResendsIndirectMesh) {
    AssetEnv env;
    REQUIRE((RegisterRegistryTypes(env) && RegisterWorldIntegrationTypes(env.modules).IsOk()));
    LitRenderRig rig(env);
    REQUIRE((rig.Connect() && rig.scene.MakeAuthor()));
    const AuthoredLevel source = rig.scene.Author(true);
    const ObjectHandle authored = rig.AuthorStaticMesh(source);
    REQUIRE(!authored.IsNull());
    LitSpec spec = SpecOf(LitAId, 1);
    spec.instanceKey = rig.scene.AuthoredKey(authored);
    rig.resources.meshDesc.texCoordCount = 1;
    rig.resources.shareLightmapLods = true;
    rig.resources.Ensure(MaterialAsset).state = MaterialRenderState::Ready;
    const ObjectHandle level = rig.Play(source, spec, [&](ObjectHandle) noexcept {
        const ObjectHandle mesh = rig.scene.FindComponent(spec.instanceKey);
        return SetTestMesh(*rig.scene.world, rig.allocator, mesh, MaterialAsset);
    });
    REQUIRE(!level.IsNull());
    const RenderSceneViewSource views = [](void*, World&, Span<render::ViewDesc> out) noexcept {
        out[0].id = render::ViewId{SlotHandle{0, 1}};
        out[0].renderSize = IntVec2(100, 100);
        out[0].bufferSize = IntVec2(100, 100);
        out[0].outputSize = IntVec2(100, 100);
        out[0].post.dynamicGlobalIlluminationMethod = render::DynamicGiMethod::Radia;
        return 1u;
    };
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame, true, views));
    REQUIRE(frame.packets[0].changes.adds.Size() == 1u);
    const render::RenderInstanceId unlit = frame.packets[0].changes.adds[0].id;
    // 장면은 앞 프레임의 view를 본다.
    REQUIRE(rig.Frame(frame, true, views));
    REQUIRE(frame.packets[0].changes.indirectMeshes.Size() == 1u);
    CHECK(frame.packets[0].changes.indirectMeshes[0].id == unlit);
    const render::RenderMeshId sent = frame.packets[0].changes.indirectMeshes[0].mesh;
    REQUIRE(!sent.IsNull());

    MakeTexturesReady(rig.resources);
    for (const bool accepted : {false, true}) {
        REQUIRE(rig.Frame(frame, accepted, views));
        const render::SceneChangeList& changes = frame.packets[0].changes;
        REQUIRE((changes.adds.Size() == 1u && changes.removes.Size() == 1u));
        CHECK(changes.removes[0] == unlit);
        CHECK(!changes.adds[0].desc.staticLighting.atlas.IsNull());
        REQUIRE(changes.indirectMeshes.Size() == 1u);
        CHECK(changes.indirectMeshes[0].id == changes.adds[0].id);
        CHECK(changes.indirectMeshes[0].mesh == sent);
    }

    REQUIRE(rig.Frame(frame, true, views));
    CHECK((frame.packets[0].changes.adds.IsEmpty() &&
           frame.packets[0].changes.indirectMeshes.IsEmpty()));
    REQUIRE(rig.subsystem->AttachConnection(nullptr));
}

// 라이트맵을 받은 인스턴스의 packet이 거부되고 그사이 LOD가 바뀌거나 컴포넌트가 렌더 상태를 다시
// 만들어도, 새것이 준비될 때까지 물체가 화면에 남는다.
TEST(WorldIntegration_RelitInstanceStaysWhileNextLoads) {
    constexpr AssetId NextMaterial{Guid{0x5253534c00000000ull, 1}};
    constexpr bool Reloads[] = {false, true};
    for (const bool reload : Reloads) {
        AssetEnv env;
        REQUIRE((RegisterRegistryTypes(env) && RegisterWorldIntegrationTypes(env.modules).IsOk()));
        LitRenderRig rig(env);
        REQUIRE((rig.Connect() && rig.scene.MakeAuthor()));
        const AuthoredLevel source = rig.scene.Author(true);
        const ObjectHandle authored = rig.AuthorStaticMesh(source);
        REQUIRE(!authored.IsNull());
        LitSpec spec = SpecOf(LitAId, 1);
        spec.instanceKey = rig.scene.AuthoredKey(authored);
        rig.resources.meshDesc.texCoordCount = 1;
        rig.resources.shareLightmapLods = true;
        rig.resources.Ensure(MaterialAsset).state = MaterialRenderState::Ready;
        const ObjectHandle level = rig.Play(source, spec, [&](ObjectHandle) noexcept {
            const ObjectHandle mesh = rig.scene.FindComponent(spec.instanceKey);
            return SetTestMesh(*rig.scene.world, rig.allocator, mesh, MaterialAsset);
        });
        REQUIRE(!level.IsNull());
        RenderSceneFrame frame;
        REQUIRE(rig.Frame(frame));
        REQUIRE(frame.packets[0].changes.adds.Size() == 1u);
        const render::RenderInstanceId unlit = frame.packets[0].changes.adds[0].id;
        const render::RenderMeshId oldMesh = frame.packets[0].changes.adds[0].desc.mesh;

        MakeTexturesReady(rig.resources);
        REQUIRE(rig.Frame(frame, false));
        REQUIRE(frame.packets[0].changes.adds.Size() == 1u);
        const render::RenderInstanceId lit = frame.packets[0].changes.adds[0].id;

        const ObjectHandle component = rig.scene.FindComponent(spec.instanceKey);
        if (reload) {
            rig.resources.Ensure(NextMaterial).state = MaterialRenderState::Loading;
            REQUIRE(SetTestMesh(*rig.scene.world, rig.allocator, component, NextMaterial));
            // 더러워진 렌더 상태는 World Tick의 프레임 끝에서 다시 만들어진다.
            REQUIRE(rig.scene.world->Tick(1.0 / 60.0));
        } else {
            rig.resources.waitingLod = 1;
            REQUIRE(IsTrue(rig.scene.world->With<StaticMeshComponent>(
                component, [](StaticMeshComponent& mesh) noexcept {
                    // 1이 LOD 0이다.
                    return mesh.SetForcedLodModel(2).IsOk();
                })));
        }

        REQUIRE(rig.Frame(frame));
        REQUIRE((frame.packets[0].changes.adds.Size() == 1u &&
                 frame.packets[0].changes.removes.Size() == 1u));
        CHECK(frame.packets[0].changes.removes[0] == unlit);
        CHECK(frame.packets[0].changes.adds[0].id == lit);
        CHECK(frame.packets[0].changes.adds[0].desc.mesh == oldMesh);
        CHECK(!frame.packets[0].changes.adds[0].desc.staticLighting.atlas.IsNull());

        rig.resources.waitingLod = NumericLimits<uint32>::Max();
        rig.resources.Ensure(NextMaterial).state = MaterialRenderState::Ready;
        REQUIRE(rig.Frame(frame));
        const render::SceneChangeList& changes = frame.packets[0].changes;
        if (reload) {
            REQUIRE((changes.adds.Size() == 1u && changes.removes.Size() == 1u));
            CHECK((changes.removes[0] == lit && changes.adds[0].desc.mesh == oldMesh));
        } else {
            // LOD만 바뀌었으면 라이트맵을 받은 행에 새 메시를 싣는다.
            REQUIRE(changes.meshUpdates.Size() == 1u);
            CHECK((changes.adds.IsEmpty() && changes.removes.IsEmpty()));
            CHECK((changes.meshUpdates[0].id == lit && !(changes.meshUpdates[0].mesh == oldMesh)));
            CHECK(!changes.meshUpdates[0].staticLighting.atlas.IsNull());
        }

        CHECK(rig.subsystem->LivePrimitives() == 1u);
        REQUIRE(rig.subsystem->AttachConnection(nullptr));
    }
}

// 쓰고 있는 라이트맵 텍스처가 새 판이 되면 atlas는 id를 지키고 텍스처만 바뀐다. 거부되면 다시 싣고,
// 받아들여지기 전에는 옛 텍스처를 놓지 않는다. 다른 텍스처의 새 판은 atlas를 건드리지 않는다.
TEST(WorldIntegration_LightmapTextureRefreshReplacesAtlas) {
    AssetEnv env;
    REQUIRE((RegisterRegistryTypes(env) && RegisterWorldIntegrationTypes(env.modules).IsOk()));
    LitRenderRig rig(env);
    REQUIRE((rig.Connect() && rig.scene.MakeAuthor()));
    const AuthoredLevel source = rig.scene.Author(true);
    const ObjectHandle authored = rig.AuthorStaticMesh(source);
    REQUIRE(!authored.IsNull());
    LitSpec spec = SpecOf(LitAId, 1);
    spec.instanceKey = rig.scene.AuthoredKey(authored);
    rig.resources.meshDesc.texCoordCount = 1;
    rig.resources.Ensure(MaterialAsset).state = MaterialRenderState::Ready;
    MakeTexturesReady(rig.resources);
    const ObjectHandle level = rig.Play(source, spec, [&](ObjectHandle) noexcept {
        const ObjectHandle mesh = rig.scene.FindComponent(spec.instanceKey);
        return SetTestMesh(*rig.scene.world, rig.allocator, mesh, MaterialAsset);
    });
    REQUIRE(!level.IsNull());
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.lightmapAtlasAdds.Size() == 1u);
    const render::RenderLightmapAtlasAdd first = frame.packets[0].changes.lightmapAtlasAdds[0];

    rig.resources.listedTextures[0] = MaterialAsset;
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.lightmapAtlasReplaces.IsEmpty());
    REQUIRE(rig.SettleLane());
    CHECK(rig.resources.released.textures == 1u);

    const AssetId shadow = HighQualityKey().staticShadow;
    ++rig.resources.Ensure(shadow).textureGeneration;
    rig.resources.listedTextures[0] = shadow;
    // 새 판을 그릴 수 없는 동안에는 옛 텍스처를 그대로 쓰고 놓지 않는다.
    SetTextureState(rig.resources, LitTextureIds[3], TextureRenderState::CpuPlaceholder);
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.lightmapAtlasReplaces.IsEmpty());
    REQUIRE(rig.SettleLane());
    CHECK(rig.resources.released.textures == 1u);
    SetTextureState(rig.resources, LitTextureIds[3], TextureRenderState::Ready);
    constexpr bool Accepted[] = {false, true};
    for (const bool accepted : Accepted) {
        REQUIRE(rig.Frame(frame, accepted));
        const render::SceneChangeList& changes = frame.packets[0].changes;
        REQUIRE(changes.lightmapAtlasReplaces.Size() == 1u);
        CHECK(render::HasSharedContentChanges(changes));
        CHECK(changes.lightmapAtlasReplaces[0].id == first.id);
        const render::RenderLightmapAtlasDesc& desc = changes.lightmapAtlasReplaces[0].desc;
        CHECK(desc.staticShadow.slot == rig.resources.TextureSlot(shadow));
        CHECK(!(desc.staticShadow == first.desc.staticShadow));
        CHECK(desc.coefficients == first.desc.coefficients);
        CHECK((changes.lightmapAtlasAdds.IsEmpty() && changes.lightmapAtlasRemoves.IsEmpty()));
        CHECK((changes.adds.IsEmpty() && changes.removes.IsEmpty()));
        REQUIRE(rig.SettleLane());
        CHECK(rig.resources.released.textures == (accepted ? 2u : 1u));
    }

    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.lightmapAtlasReplaces.IsEmpty());
    REQUIRE(rig.subsystem->AttachConnection(nullptr));
}

// 스트리밍 셀의 몫은 그 셀의 인스턴스만 다시 묻게 하고, 들고 날 때 반사 capture를 다시 찍게 하지
// 않는다.
TEST(WorldIntegration_StaticLightingCellChangesOnlyItself) {
    constexpr AssetId MapAsset{Guid{0x4d4150, 1}};
    AssetEnv env;
    REQUIRE(RegisterRegistryTypes(env));
    LitRenderRig rig(env);
    REQUIRE((rig.Connect() && rig.scene.MakeAuthor()));
    const AuthoredLevel mainSource = rig.scene.Author(true);
    const AuthoredLevel cellSource = rig.scene.Author(false);
    REQUIRE((rig.scene.Cook({}) && rig.scene.MakeWorld(false)));
    World& world = *rig.scene.world;
    const LightBakeKey mainKeys[] = {rig.scene.AuthoredKey(mainSource)};
    const LightBakeKey cellKeys[] = {rig.scene.AuthoredKey(cellSource)};
    auto mainPart = rig.scene.MakePart(mainKeys, FixedId(LitTextureIds[0]), true);
    auto cellPart = rig.scene.MakePart(cellKeys, FixedId(LitTextureIds[1]), false);
    REQUIRE((mainPart && cellPart));
    SetTextureState(rig.resources, LitTextureIds[0], TextureRenderState::Ready);
    REQUIRE(!rig.scene.Adopt(mainSource, 0, {}, true, MapAsset, NoStreamingCell, Move(mainPart))
                 .IsNull());
    RenderSceneStaticLighting lighting(rig.allocator);
    RenderSceneLightingChange change = lighting.Prepare(world, *rig.connection);
    CHECK((change.answers && change.usedLevels && !change.cells));

    const ObjectHandle cell =
        rig.scene.Adopt(cellSource, 0, {}, false, MapAsset, 0, Move(cellPart));
    REQUIRE(!cell.IsNull());
    const ObjectHandle component = rig.scene.ComponentOf(cell);
    change = lighting.Prepare(world, *rig.connection);
    CHECK((!change.answers && !change.usedLevels && !change.cells));
    CHECK((lighting.PendingAtlases() == 1u && !lighting.IsReadyCell(cell)));
    CHECK(lighting.FindInstance(world, component, 0, 0, {}).serial == 0u);

    SetTextureState(rig.resources, LitTextureIds[1], TextureRenderState::Ready);
    change = lighting.Prepare(world, *rig.connection);
    CHECK((!change.answers && !change.usedLevels && change.cells));
    CHECK((lighting.IsReadyCell(cell) && !lighting.IsReadyCell(world.MainLevel())));
    CHECK(lighting.FindInstance(world, component, 0, 0, {}).serial != 0u);
    change = lighting.Prepare(world, *rig.connection);
    CHECK((!change.cells && !lighting.IsReadyCell(cell)));

    // Actor가 아직 살아 있는 동안에는 atlas를 놓지 않는다.
    REQUIRE((world.DestroyLevel(cell) && world.HasLevel(cell)));
    change = lighting.Prepare(world, *rig.connection);
    CHECK((!change.answers && !change.usedLevels && !change.cells && !change.sky));
    CHECK(rig.connection->LiveLightmapAtlases() == 2u);
    REQUIRE((world.Settle() && !world.HasLevel(cell)));
    change = lighting.Prepare(world, *rig.connection);
    CHECK((!change.answers && !change.usedLevels && !change.cells && !change.sky));
    CHECK((lighting.HasUsedLevels() && lighting.PendingAtlases() == 0u));
    CHECK(rig.connection->LiveLightmapAtlases() == 1u);
    lighting.Clear(rig.scene.world.Get(), *rig.connection);
}

// 셀의 몫은 주 Level의 자료가 준비된 뒤에 쓴다. 주 Level의 자료가 실패하면 셀도 굽지 않은 것이다.
TEST(WorldIntegration_StaticLightingCellWaitsForMain) {
    constexpr AssetId MapAsset{Guid{0x4d4150, 1}};
    for (const TextureRenderState mainState :
         {TextureRenderState::Ready, TextureRenderState::Failed}) {
        const bool isMainReady = mainState == TextureRenderState::Ready;
        AssetEnv env;
        REQUIRE(RegisterRegistryTypes(env));
        LitRenderRig rig(env);
        REQUIRE((rig.Connect() && rig.scene.MakeAuthor()));
        const AuthoredLevel mainSource = rig.scene.Author(true);
        const AuthoredLevel cellSource = rig.scene.Author(false);
        REQUIRE((rig.scene.Cook({}) && rig.scene.MakeWorld(false)));
        World& world = *rig.scene.world;
        const LightBakeKey mainKeys[] = {rig.scene.AuthoredKey(mainSource)};
        const LightBakeKey cellKeys[] = {rig.scene.AuthoredKey(cellSource)};
        auto mainPart = rig.scene.MakePart(mainKeys, FixedId(LitTextureIds[0]), true);
        auto cellPart = rig.scene.MakePart(cellKeys, FixedId(LitTextureIds[1]), false);
        REQUIRE((mainPart && cellPart));
        SetTextureState(rig.resources, LitTextureIds[1], TextureRenderState::Ready);
        REQUIRE(!rig.scene.Adopt(mainSource, 0, {}, true, MapAsset, NoStreamingCell, Move(mainPart))
                     .IsNull());
        const ObjectHandle cell =
            rig.scene.Adopt(cellSource, 0, {}, false, MapAsset, 0, Move(cellPart));
        REQUIRE(!cell.IsNull());
        const ObjectHandle component = rig.scene.ComponentOf(cell);
        RenderSceneStaticLighting lighting(rig.allocator);
        RenderSceneLightingChange change = lighting.Prepare(world, *rig.connection);
        CHECK((!change.usedLevels && !change.sky && !lighting.HasUsedLevels()));
        CHECK(lighting.FindInstance(world, component, 0, 0, {}).serial == 0u);

        SetTextureState(rig.resources, LitTextureIds[0], mainState);
        change = lighting.Prepare(world, *rig.connection);
        // 주 Level의 자료가 준비되면 셀의 인스턴스도 다시 묻게 한다.
        CHECK((change.answers == isMainReady && change.sky == isMainReady));
        CHECK(lighting.HasUsedLevels() == isMainReady);
        CHECK((lighting.FindInstance(world, component, 0, 0, {}).serial != 0u) == isMainReady);
        lighting.Clear(rig.scene.world.Get(), *rig.connection);
    }
}

// 주 Level에 구운 것이 없고 셀에만 있어도 sky light 값을 다시 보내게 한다.
TEST(WorldIntegration_StaticLightingCellAloneChangesSky) {
    constexpr AssetId MapAsset{Guid{0x4d4150, 1}};
    AssetEnv env;
    REQUIRE(RegisterRegistryTypes(env));
    LitRenderRig rig(env);
    REQUIRE((rig.Connect() && rig.scene.MakeAuthor()));
    const AuthoredLevel mainSource = rig.scene.Author(true);
    const AuthoredLevel cellSource = rig.scene.Author(false);
    REQUIRE((rig.scene.Cook({}) && rig.scene.MakeWorld(false)));
    World& world = *rig.scene.world;
    const LightBakeKey cellKeys[] = {rig.scene.AuthoredKey(cellSource)};
    auto cellPart = rig.scene.MakePart(cellKeys, FixedId(LitTextureIds[1]), false);
    REQUIRE(cellPart);
    SetTextureState(rig.resources, LitTextureIds[1], TextureRenderState::Ready);
    REQUIRE(!rig.scene.Adopt(mainSource, 0, {}, true, MapAsset).IsNull());
    const ObjectHandle cell =
        rig.scene.Adopt(cellSource, 0, {}, false, MapAsset, 0, Move(cellPart));
    REQUIRE(!cell.IsNull());
    RenderSceneStaticLighting lighting(rig.allocator);
    RenderSceneLightingChange change = lighting.Prepare(world, *rig.connection);
    CHECK((change.cells && change.sky && !change.usedLevels && lighting.HasUsedLevels()));
    change = lighting.Prepare(world, *rig.connection);
    CHECK((!change.cells && !change.sky));

    REQUIRE((world.DestroyLevel(cell) && world.Settle()));
    change = lighting.Prepare(world, *rig.connection);
    CHECK((change.sky && !change.usedLevels && !lighting.HasUsedLevels()));
    CHECK(rig.connection->LiveLightmapAtlases() == 0u);
    lighting.Clear(rig.scene.world.Get(), *rig.connection);
}

// 셀이 준비되면 그 셀의 인스턴스만 다시 놓이고, 셀을 내리면 인스턴스와 atlas가 같은 프레임에
// 빠진다.
TEST(WorldIntegration_StreamingCellInstanceIsReplaced) {
    constexpr AssetId MapAsset{Guid{0x4d4150, 1}};
    constexpr double FrameSeconds = 1.0 / 60.0;
    AssetEnv env;
    REQUIRE((RegisterRegistryTypes(env) && RegisterWorldIntegrationTypes(env.modules).IsOk()));
    LitRenderRig rig(env);
    REQUIRE((rig.Connect() && rig.scene.MakeAuthor()));
    const AuthoredLevel mainSource = rig.scene.Author(true);
    const AuthoredLevel cellSource = rig.scene.Author(false);
    const ObjectHandle mainMesh = rig.AuthorStaticMesh(mainSource);
    const ObjectHandle cellMesh = rig.AuthorStaticMesh(cellSource);
    REQUIRE((!mainMesh.IsNull() && !cellMesh.IsNull()));
    const LightBakeKey mainKeys[] = {rig.scene.AuthoredKey(mainMesh)};
    const LightBakeKey cellKeys[] = {rig.scene.AuthoredKey(cellMesh)};
    auto mainPart = rig.scene.MakePart(mainKeys, FixedId(LitTextureIds[0]), true);
    auto cellPart = rig.scene.MakePart(cellKeys, FixedId(LitTextureIds[1]), false);
    REQUIRE((mainPart && cellPart));
    REQUIRE((rig.scene.Cook({}) && rig.scene.MakeWorld(false, false, &rig.render)));
    World& world = *rig.scene.world;
    rig.subsystem = world.GetSubsystem<RenderSceneSubsystem>();
    REQUIRE((rig.subsystem != nullptr && rig.subsystem->AttachConnection(rig.connection.Get())));
    rig.resources.meshDesc.texCoordCount = 1;
    rig.resources.Ensure(MaterialAsset).state = MaterialRenderState::Ready;
    SetTextureState(rig.resources, LitTextureIds[0], TextureRenderState::Ready);
    REQUIRE(!rig.scene.Adopt(mainSource, 0, {}, true, MapAsset, NoStreamingCell, Move(mainPart))
                 .IsNull());
    const ObjectHandle cell =
        rig.scene.Adopt(cellSource, 0, {}, false, MapAsset, 0, Move(cellPart));
    REQUIRE(!cell.IsNull());
    for (const LightBakeKey& key : {mainKeys[0], cellKeys[0]}) {
        REQUIRE(SetTestMesh(world, rig.allocator, rig.scene.FindComponent(key), MaterialAsset));
    }

    REQUIRE((world.BeginPlay() && world.Tick(FrameSeconds)));
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    const Span<const render::RenderInstanceAdd> placed = frame.packets[0].changes.adds;
    REQUIRE(placed.Size() == 2u);
    const usize unlit = placed[0].desc.staticLighting.atlas.IsNull() ? 0 : 1;
    CHECK(placed[unlit].desc.staticLighting.atlas.IsNull());
    CHECK(!placed[1 - unlit].desc.staticLighting.atlas.IsNull());
    const render::RenderInstanceId first = placed[unlit].id;

    SetTextureState(rig.resources, LitTextureIds[1], TextureRenderState::Ready);
    REQUIRE(rig.Frame(frame));
    REQUIRE((frame.packets[0].changes.adds.Size() == 1u &&
             frame.packets[0].changes.removes.Size() == 1u));
    CHECK(frame.packets[0].changes.removes[0] == first);
    CHECK(!frame.packets[0].changes.adds[0].desc.staticLighting.atlas.IsNull());
    const render::RenderInstanceId second = frame.packets[0].changes.adds[0].id;

    // 셀을 내린 프레임에는 Actor가 아직 있다.
    REQUIRE(world.DestroyLevel(cell));
    REQUIRE(rig.Frame(frame));
    CHECK((frame.packets[0].changes.adds.IsEmpty() && frame.packets[0].changes.removes.IsEmpty()));
    CHECK(frame.packets[0].changes.lightmapAtlasRemoves.IsEmpty());
    REQUIRE(world.Tick(FrameSeconds));
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.removes.Size() == 1u);
    CHECK(frame.packets[0].changes.removes[0] == second);
    CHECK((frame.packets[0].changes.adds.IsEmpty() &&
           frame.packets[0].changes.lightmapAtlasRemoves.Size() == 1u));
    REQUIRE(rig.subsystem->AttachConnection(nullptr));
}

// 정적 조명을 쓰지 않는 프로젝트의 Stationary 광원은 Movable로 보낸다.
TEST(WorldIntegration_StationaryLightIsMovableWithoutStaticLighting) {
    for (const bool allowsStaticLighting : {true, false}) {
        AssetEnv env;
        REQUIRE((RegisterRegistryTypes(env) && RegisterWorldIntegrationTypes(env.modules).IsOk()));
        LitRenderRig rig(env);
        REQUIRE((rig.Connect() && rig.scene.MakeAuthor()));
        rig.connection->SetStaticLighting(allowsStaticLighting);
        const AuthoredLevel source = rig.scene.Author(true);
        const ObjectHandle lamp = rig.scene.AuthorLight<PointLightComponent>(source);
        REQUIRE((!lamp.IsNull() && rig.scene.MakeMobility(lamp, ComponentMobility::Stationary)));
        const ObjectHandle level =
            rig.Play(source, SpecOf(LitAId, 1), [](ObjectHandle) noexcept { return true; });
        REQUIRE(!level.IsNull());
        RenderSceneFrame frame;
        REQUIRE(rig.Frame(frame));
        REQUIRE(frame.packets[0].changes.lightAdds.Size() == 1u);
        CHECK(frame.packets[0].changes.lightAdds[0].desc.mobility ==
              (allowsStaticLighting ? render::RenderLightMobility::Stationary
                                    : render::RenderLightMobility::Movable));
        REQUIRE(rig.subsystem->AttachConnection(nullptr));
    }
}

// sky light의 확산은 mobility와 라이트맵 품질이 정하고, 구운 조명을 쓰기 시작하면 장면을 다시 찍게
// 한다(30.6.9절).
TEST(WorldIntegration_SkyDiffuseFollowsLighting) {
    struct SkyCase {
        ComponentMobility mobility;
        bool highQuality;
        render::RenderSkyLightDiffuse diffuse;
    };

    constexpr SkyCase Cases[] = {
        {ComponentMobility::Static, true, render::RenderSkyLightDiffuse::Baked},
        {ComponentMobility::Stationary, true, render::RenderSkyLightDiffuse::OccludedInLightmap},
        {ComponentMobility::Stationary, false, render::RenderSkyLightDiffuse::BakedInLightmap},
        {ComponentMobility::Movable, false, render::RenderSkyLightDiffuse::Dynamic},
    };

    for (const SkyCase& sky : Cases) {
        AssetEnv env;
        REQUIRE((RegisterRegistryTypes(env) && RegisterWorldIntegrationTypes(env.modules).IsOk()));
        LitRenderRig rig(env);
        REQUIRE((rig.Connect(sky.highQuality) && rig.scene.MakeAuthor()));
        const AuthoredLevel source = rig.scene.Author(true);
        const ObjectHandle light = rig.scene.AuthorLight<SkyLightComponent>(source);
        REQUIRE((!light.IsNull() && rig.scene.MakeMobility(light, sky.mobility)));
        const LitSpec spec = SpecOf(LitAId, 1);
        const ObjectHandle level =
            rig.Play(source, spec, [](ObjectHandle) noexcept { return true; });
        REQUIRE(!level.IsNull());
        RenderSceneFrame frame;
        REQUIRE(rig.Frame(frame));
        REQUIRE(frame.packets[0].changes.skyLightChanged);
        const render::RenderSkyLightDesc before = frame.packets[0].changes.skyLight;
        CHECK((before.present && before.diffuse == render::RenderSkyLightDiffuse::Dynamic));

        MakeTexturesReady(rig.resources, sky.highQuality);
        REQUIRE(rig.Frame(frame));
        REQUIRE(frame.packets[0].changes.skyLightChanged);
        CHECK(frame.packets[0].changes.skyLight.diffuse == sky.diffuse);
        CHECK(frame.packets[0].changes.skyLight.captureRevision != before.captureRevision);
        REQUIRE(rig.subsystem->AttachConnection(nullptr));
    }
}

// 구운 하늘 가림은 그림자를 드리우는 sky light에만 곱한다. 그림자를 바꾸면 값만 다시 보내고 장면은
// 다시 찍지 않는다(30.6.9절).
TEST(WorldIntegration_SkyShadowsFollowComponent) {
    AssetEnv env;
    REQUIRE((RegisterRegistryTypes(env) && RegisterWorldIntegrationTypes(env.modules).IsOk()));
    LitRenderRig rig(env);
    REQUIRE((rig.Connect(true) && rig.scene.MakeAuthor()));
    const AuthoredLevel source = rig.scene.Author(true);
    const ObjectHandle light = rig.scene.AuthorLight<SkyLightComponent>(source);
    REQUIRE(!light.IsNull());
    const LightBakeKey key = rig.scene.AuthoredKey(light);
    const auto setShadows = [&](bool cast) noexcept {
        return IsTrue(rig.scene.world->With<SkyLightComponent>(
            rig.scene.FindComponent(key), [cast](SkyLightComponent& component) noexcept {
                return component.SetCastShadows(cast).IsOk();
            }));
    };
    const ObjectHandle level = rig.Play(source, SpecOf(LitAId, 1),
                                        [&](ObjectHandle) noexcept { return setShadows(false); });
    REQUIRE(!level.IsNull());
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.skyLightChanged);
    const render::RenderSkyLightDesc before = frame.packets[0].changes.skyLight;
    CHECK((before.present && !before.castShadows));

    REQUIRE(setShadows(true));
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.skyLightChanged);
    CHECK(frame.packets[0].changes.skyLight.castShadows);
    CHECK(frame.packets[0].changes.skyLight.captureRevision == before.captureRevision);
    REQUIRE(rig.subsystem->AttachConnection(nullptr));
}

} // namespace render_scene_static_lighting_tests
