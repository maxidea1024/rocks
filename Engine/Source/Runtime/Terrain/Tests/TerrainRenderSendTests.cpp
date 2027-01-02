// 지형 component의 렌더 송신 시험이다(Docs/Design/Terrain 3.10.2절·3.10.5절 TN4b): 나누어 쓰는
// heightmap의 수명과 교체 순서, 늦은·바뀐 연결, 실패 뒤 상태와 다시 보내기, 숨김과 숨은 그림자,
// transform·콘솔 변수·필드 편집, 부분 갱신, LOD 그룹 좌표, bounds.
#include <AssetRuntime/DerivedAsset.h>
#include <Base/Compiler.h>
#include <Core/Math/Rotator.h>
#include <Object/EditObjects.h>
#include <Object/PropertyPath.h>
#include <Terrain/Render/TerrainMaterialCombinationText.h>
#include <Terrain/World/TerrainWorldSubsystem.h>

#include "TerrainRenderSendTestSupport.h"

namespace rocks::test::terrain_render_send_tests_file {

using namespace rocks::test::terrain_render_send;

namespace {

constexpr uint32 SendLodGroup = 9;
constexpr double SendTolerance = 1e-6;
constexpr AssetId SendMaterial{Guid{0x73656e646d617400ull, 1}};
constexpr IntVec2 SendPairBases[] = {IntVec2{0, 0}, IntVec2{SendQuads, 0}};

bool SendNear(double left, double right) noexcept {
    const double difference = left - right;
    return difference <= SendTolerance && -difference <= SendTolerance;
}

// 연결된 장면에 두 component 지형을 그린 상태까지 만든다.
struct SendPair {
    explicit SendPair(const SendTerrain& desc = {}) noexcept : components(TerrainAllocator()) {
        SendMust(rig.Ready());
        rig.scene.Connect();
        terrain = rig.Spawn(desc, SendPairBases, components);
        heightmap = SendHeightmap(2);
        SendMust(SendAssignPair(rig.GetWorld(), terrain, components.View(), heightmap));
        SendMust(rig.Tick());
        SendMust(rig.scene.componentCount == 2 && rig.scene.textureCount == 1);
    }

    SendRig rig;
    Array<ObjectHandle> components;
    ObjectHandle terrain{};
    SharedPtr<TerrainRenderTexture> heightmap;
};

} // namespace

// custom primitive data는 값 전체를 다시 보내지 않고 간다(Renderer 58.7절). 보내기 전의 값과 다시
// 보내는 값은 desc에 실린다.
TEST(Terrain_RenderSendCustomPrimitiveDataAlone) {
    SendPair pair;
    SendRig& rig = pair.rig;
    rig.scene.callCount = 0;
    REQUIRE(rig.On(pair.components[1], [](TerrainComponent& value) noexcept {
        return value.SetCustomPrimitiveDataFloat(1, 4.0f);
    }));
    REQUIRE(rig.Tick());
    CHECK(rig.scene.Count(SendCall::SetCustomPrimitiveData) == 1 && rig.scene.callCount == 1);
    const SendFakeScene::Item* first = rig.scene.Find(SendPairBases[0]);
    const SendFakeScene::Item* second = rig.scene.Find(SendPairBases[1]);
    REQUIRE(first != nullptr && second != nullptr);
    CHECK(first->customDataCount == 0 && second->customDataCount == 2);
    CHECK(second->customData[0] == 0.0f && second->customData[1] == 4.0f);

    // 연결이 바뀌면 추가에 실린다. 렌더 장면이 연결을 붙이며 모든 component를 다시 표시한다.
    rig.scene.Connect();
    for (const ObjectHandle component : pair.components) {
        REQUIRE(rig.On(component, [](TerrainComponent& value) noexcept {
            return value.MarkSystemStateDirty(SystemStateKind::Render);
        }));
    }

    REQUIRE(rig.Tick());
    REQUIRE(rig.scene.Find(SendPairBases[1]) != nullptr);
    CHECK(rig.scene.Find(SendPairBases[1])->customData[1] == 4.0f);

    REQUIRE(rig.On(pair.components[1],
                   [](TerrainComponent& value) noexcept { value.ResetCustomPrimitiveData(); }));
    CHECK(rig.scene.Find(SendPairBases[1])->customDataCount == 0);
    CHECK(rig.scene.unknownHandles == 0);
}

// 자료가 없으면 보내지 않고, 넣으면 다음 갱신 지점에 보낸다. 텍스처는 마지막 component가 놓는다.
TEST(Terrain_RenderSendSharesOneHeightmap) {
    SendRig rig;
    REQUIRE(rig.Ready());
    rig.scene.Connect();
    Array<ObjectHandle> components(TerrainAllocator());
    const ObjectHandle terrain = rig.Spawn({}, SendPairBases, components);
    REQUIRE(rig.Tick());
    CHECK(rig.scene.callCount == 0 && !rig.IsSent(components[0]));

    const SharedPtr<TerrainRenderTexture> heightmap = SendHeightmap(2);
    REQUIRE(SendAssignPair(rig.GetWorld(), terrain, components.View(), heightmap));
    REQUIRE(rig.Tick());
    CHECK(rig.scene.Count(SendCall::AddTexture) == 1 && rig.scene.textureCount == 1);
    CHECK(rig.scene.componentCount == 2 && heightmap->UserCount() == 2);
    const SendFakeScene::Item* second = rig.scene.Find(SendPairBases[1]);
    REQUIRE(second != nullptr);
    CHECK(second->desc.gridCoord == IntVec2(1, 0) && second->desc.componentSizeQuads == 7);
    CHECK(second->desc.heightmap.slot == heightmap->RenderTexture());
    CHECK(SendNear(second->desc.localToWorld.At(3, 0), SendQuads));
    CHECK(second->materialCount == 1 && second->materials[0].IsNull());
    CHECK(second->desc.lastLodIndex == 2 && second->lodCount == 3);
    CHECK(second->deltaCount == SendDeltas && second->desc.lodBias == 0);
    CHECK(second->desc.visibleInMainPass && second->desc.castShadow);
    // 투명 정렬 우선순위는 지형 component의 기본값 −1이다(UE ULandscapeComponent 생성자).
    CHECK(second->desc.translucencySortPriority == -1 &&
          !second->desc.castVolumetricTranslucentShadow);
    // GUID에서 만든 그룹 키는 최상위 bit가 서고 한 지형 안에서 같다.
    CHECK((second->desc.lodGroupKey >> 63) == 1);
    CHECK(rig.scene.Find(SendPairBases[0])->desc.lodGroupKey == second->desc.lodGroupKey);

    REQUIRE(rig.GetWorld().DestroyComponent(components[0]));
    REQUIRE(rig.Tick());
    CHECK(rig.scene.componentCount == 1 && rig.scene.textureCount == 1);
    CHECK(heightmap->UserCount() == 1);
    REQUIRE(rig.GetWorld().DestroyActor(terrain));
    REQUIRE(rig.Tick());
    CHECK(rig.scene.componentCount == 0 && rig.scene.textureCount == 0);
    CHECK(heightmap->UserCount() == 0 && heightmap->RenderTexture().IsNull());
    CHECK(rig.scene.unknownHandles == 0 && rig.logs.Errors() == 0);
    REQUIRE(rig.GetWorld().Shutdown());
}

// 연결이 없으면 무동작이고, 나중에 붙거나 다시 붙으면 새 연결에 텍스처를 한 번만 만든다. 사라진
// 연결의 handle은 쓰지 않는다.
TEST(Terrain_RenderSendFollowsTheConnection) {
    SendRig rig;
    REQUIRE(rig.Ready());
    Array<ObjectHandle> components(TerrainAllocator());
    const ObjectHandle terrain = rig.Spawn({}, SendPairBases, components);
    const SharedPtr<TerrainRenderTexture> heightmap = SendHeightmap(2);
    REQUIRE(SendAssignPair(rig.GetWorld(), terrain, components.View(), heightmap));
    REQUIRE(rig.Tick());
    CHECK(rig.scene.callCount == 0);

    for (uint32 attempt = 1; attempt <= 2; ++attempt) {
        rig.scene.Connect();
        // 렌더 장면이 연결을 붙이며 모든 component를 다시 표시한다(RenderSceneSubsystem).
        for (const ObjectHandle component : components) {
            REQUIRE(rig.On(component, [](TerrainComponent& value) noexcept {
                return value.MarkSystemStateDirty(SystemStateKind::Render);
            }));
        }

        REQUIRE(rig.Tick());
        CHECK(rig.scene.componentCount == 2 && rig.scene.textureCount == 1);
        CHECK(rig.scene.Count(SendCall::AddTexture) == attempt);
        CHECK(rig.scene.Count(SendCall::RemoveComponent) == 0);
        CHECK(heightmap->UserCount() == 2);
    }

    // 연결이 떨어진 채 사라지면 렌더 장면을 부르지 않는다.
    rig.scene.Disconnect();
    REQUIRE(rig.GetWorld().DestroyActor(terrain));
    REQUIRE(rig.Tick());
    CHECK(rig.scene.unknownHandles == 0 && rig.logs.Errors() == 0);
    REQUIRE(rig.GetWorld().Shutdown());
}

#if ROCKS_WITH_EDITOR_DATA
// 편집 표시(Renderer 45.2.14절): 그리는 중이면 바로 보내고, 그리지 않을 때 준 표시와 앞서 준 표시는
// 렌더 장면에 새로 들어갈 때 다시 보낸다. 값 바꾸기는 다시 보내지 않는다.
TEST(Terrain_RenderSendEditorDisplay) {
    SendPair pair;
    SendRig& rig = pair.rig;
    constexpr AssetId baseAsset{Guid{0x73656e6462617365ull, 1}};
    constexpr AssetId brushAsset{Guid{0x73656e6462727573ull, 1}};
    const SceneMaterialRef base[] = {SceneMaterialRef(baseAsset)};
    const SceneTerrainOverlay overlays[] = {{SceneMaterialRef(brushAsset)},
                                            {SceneMaterialRef(baseAsset), true}};
    const ObjectHandle component = pair.components[0];
    const auto show = [&](Span<const SceneMaterialRef> baseMaterials,
                          Span<const SceneTerrainOverlay> list) noexcept {
        auto shown = rig.On(component, [&](TerrainComponent& value) noexcept {
            return value.SetEditorDisplay(baseMaterials, list);
        });
        return shown ? ErrorCode::None : shown.Error();
    };
    const auto setVisible = [&](bool visible) noexcept {
        SendMust(rig.On(component,
                        [&](TerrainComponent& value) noexcept { value.SetVisibility(visible); }));
        SendMust(rig.Tick());
    };
    const auto isShown = [&]() noexcept {
        const SendFakeScene::Item* item = rig.scene.Find(SendPairBases[0]);
        return item != nullptr && item->baseCount == 1 && item->overlayCount == 2 &&
               item->baseMaterials[0] == base[0] && item->overlays[0] == overlays[0] &&
               item->overlays[1] == overlays[1];
    };
    CHECK(show(base, overlays) == ErrorCode::None);
    CHECK(isShown() && rig.scene.Count(SendCall::SetEditorDisplay) == 1);

    // 값 바꾸기는 표시를 그대로 둔다.
    REQUIRE(
        rig.On(component, [](TerrainComponent& value) noexcept { value.ResendRenderValues(); }));
    REQUIRE(rig.Tick());
    CHECK(isShown() && rig.scene.Count(SendCall::SetEditorDisplay) == 1);

    // 숨겼다가 보이면 새로 넣은 component에 다시 보낸다.
    setVisible(false);
    CHECK(rig.scene.Find(SendPairBases[0]) == nullptr);
    setVisible(true);
    CHECK(isShown() && rig.scene.Count(SendCall::SetEditorDisplay) == 2);

    // 실패와 잘못된 값은 앞 표시를 남긴다.
    const SceneTerrainOverlay null[] = {{}};
    CHECK(show({}, null) == ErrorCode::InvalidArgument);
    rig.scene.failEditorDisplay = true;
    CHECK(show({}, {}) == ErrorCode::OutOfMemory && isShown());
    CHECK(rig.logs.Errors() == 0);

    // 다시 보내기가 실패하면 Error를 남기고 지형은 그린다.
    setVisible(false);
    setVisible(true);
    CHECK(rig.IsSent(component) && !isShown() && rig.logs.Errors() == 1);
    rig.scene.failEditorDisplay = false;

    // 그리지 않는 동안 없앤 표시는 돌아오지 않는다.
    setVisible(false);
    CHECK(show({}, {}) == ErrorCode::None);
    const usize sentDisplays = rig.scene.Count(SendCall::SetEditorDisplay);
    setVisible(true);
    CHECK(rig.IsSent(component) && rig.scene.Count(SendCall::SetEditorDisplay) == sentDisplays);
    CHECK(rig.scene.unknownHandles == 0);
    REQUIRE(rig.GetWorld().Shutdown());
}
#endif

// 텍스처를 바꾸면 새 텍스처를 만들고 값을 바꾼 뒤에 옛 텍스처를 놓는다.
TEST(Terrain_RenderSendReleasesTheOldHeightmapLast) {
    SendPair pair;
    SendRig& rig = pair.rig;
    const SharedPtr<TerrainRenderTexture> next = SendHeightmap(1);
    REQUIRE(rig.On(pair.components[1], [&](TerrainComponent& value) noexcept {
        return value.SetHeightmapSlot(SendSlot(next, 0));
    }));
    CHECK(rig.scene.textureCount == 2 && pair.heightmap->UserCount() == 1);

    const usize from = rig.scene.callCount;
    REQUIRE(rig.On(pair.components[0], [&](TerrainComponent& value) noexcept {
        return value.SetHeightmapSlot(SendSlot(SendHeightmap(1), 0));
    }));
    REQUIRE(rig.scene.callCount == from + 3);
    CHECK(rig.scene.calls[from] == SendCall::AddTexture);
    CHECK(rig.scene.calls[from + 1] == SendCall::UpdateComponent);
    CHECK(rig.scene.calls[from + 2] == SendCall::RemoveTexture);
    CHECK(rig.scene.textureCount == 2 && pair.heightmap->UserCount() == 0);

    // 자료를 비우면 뺀다.
    REQUIRE(rig.On(pair.components[0], [](TerrainComponent& value) noexcept {
        return value.SetHeightmapSlot(TerrainHeightmapSlot{});
    }));
    CHECK(rig.scene.componentCount == 1 && rig.scene.textureCount == 1);
    CHECK(rig.logs.Errors() == 0);
    REQUIRE(rig.GetWorld().Shutdown());
    CHECK(rig.scene.unknownHandles == 0);
}

// 보내기가 실패하면 Error 하나이고 프레임마다 다시 하지 않는다. component는 남고 다음 변경이 다시
// 보낸다. 교체가 실패하면 옛 값도 뺀다.
TEST(Terrain_RenderSendFailureWaitsForTheNextChange) {
    SendRig rig;
    REQUIRE(rig.Ready());
    rig.scene.Connect();
    Array<ObjectHandle> components(TerrainAllocator());
    const IntVec2 bases[] = {IntVec2{0, 0}};
    REQUIRE(!rig.Spawn({}, bases, components).IsNull());
    const SharedPtr<TerrainRenderTexture> heightmap = SendHeightmap(1);
    const auto resend = [](TerrainComponent& value) noexcept { value.ResendRenderValues(); };

    rig.scene.failAddTexture = true;
    REQUIRE(rig.On(components[0], [&](TerrainComponent& value) noexcept {
        return value.SetHeightmapSlot(SendSlot(heightmap, 0));
    }));
    REQUIRE(rig.Tick() && rig.Tick() && rig.Tick());
    CHECK(rig.logs.Errors() == 1 && rig.scene.Count(SendCall::AddTexture) == 1);
    CHECK(!rig.IsSent(components[0]) && heightmap->UserCount() == 0);

    // component 추가가 실패하면 잡은 텍스처를 되돌린다.
    rig.scene.failAddTexture = false;
    rig.scene.failAddComponent = true;
    REQUIRE(rig.On(components[0], resend));
    REQUIRE(rig.Tick() && rig.Tick());
    CHECK(rig.logs.Errors() == 2 && rig.scene.textureCount == 0);
    CHECK(heightmap->UserCount() == 0);

    rig.scene.failAddComponent = false;
    REQUIRE(rig.On(components[0], resend));
    REQUIRE(rig.Tick());
    CHECK(rig.IsSent(components[0]) && rig.scene.textureCount == 1);

    rig.scene.failUpdateComponent = true;
    REQUIRE(rig.On(components[0], resend));
    CHECK(rig.logs.Errors() == 3 && !rig.IsSent(components[0]));
    CHECK(rig.scene.componentCount == 0 && rig.scene.textureCount == 0);
    rig.scene.failUpdateComponent = false;
    REQUIRE(rig.On(components[0], resend));
    REQUIRE(rig.Tick());
    CHECK(rig.IsSent(components[0]) && rig.logs.Errors() == 3);
    REQUIRE(rig.GetWorld().Shutdown());
}

// 숨은 component는 빼고, 숨은 그림자 caster면 main pass 없이 보낸다. 그림자 flag는 두 값의 곱이다.
// holdout은 그대로 보낸다.
TEST(Terrain_RenderSendVisibilityAndShadow) {
    SendPair pair;
    SendRig& rig = pair.rig;
    REQUIRE(rig.On(pair.components[0],
                   [](TerrainComponent& value) noexcept { value.SetVisibility(false); }));
    // 아직 빼지 않았다. 뺀 뒤에는 보낼 높이 자료만 있다(숨은 것은 묻는 쪽이 가른다).
    const auto hasRow = [&](bool sent) noexcept {
        const auto same = rig.On(pair.components[0], [sent](TerrainComponent& value) noexcept {
            const SceneRowRef row = value.SceneRow();
            return row.kind == SceneRowKind::Terrain && !row.slot.IsNull() == sent;
        });
        return same && same.Value();
    };
    CHECK(hasRow(true));
    REQUIRE(rig.Tick());
    CHECK(rig.scene.componentCount == 1 && !rig.IsSent(pair.components[0]));
    CHECK(hasRow(false));

    REQUIRE(rig.On(pair.components[0],
                   [](TerrainComponent& value) noexcept { value.SetCastHiddenShadow(true); }));
    REQUIRE(rig.Tick());
    const SendFakeScene::Item* hidden = rig.scene.Find(SendPairBases[0]);
    REQUIRE(hidden != nullptr);
    CHECK(!hidden->desc.visibleInMainPass && hidden->desc.castShadow);

    // 이미 보낸 component의 setter는 빼지 않고 값만 바꾼다.
    const usize removed = rig.scene.Count(SendCall::RemoveComponent);
    const usize added = rig.scene.Count(SendCall::AddComponent);
    REQUIRE(rig.On(pair.components[1],
                   [](TerrainComponent& value) noexcept { value.SetCastShadow(false); }));
    REQUIRE(rig.Tick());
    const SendFakeScene::Item* lit = rig.scene.Find(SendPairBases[1]);
    REQUIRE(lit != nullptr);
    CHECK(lit->desc.visibleInMainPass && !lit->desc.castShadow);

    CHECK(!lit->desc.holdout && lit->desc.visibleInRayTracing);
    REQUIRE(rig.On(pair.components[1], [](TerrainComponent& value) noexcept {
        value.SetHoldout(true);
        value.SetVisibleInRayTracing(false);
    }));
    REQUIRE(rig.Tick());
    const SendFakeScene::Item* heldOut = rig.scene.Find(SendPairBases[1]);
    REQUIRE(heldOut != nullptr);
    CHECK(heldOut->desc.holdout && !heldOut->desc.visibleInRayTracing);

    // 양면 그림자, 거리장 조명, 간접 조명, stencil 쓰기 마스크도 component의 값이 그대로 간다.
    CHECK(!heldOut->desc.castShadowTwoSided && heldOut->desc.affectDistanceFieldLighting);
    CHECK(heldOut->desc.shadowCacheBehavior == render::RenderShadowCacheBehavior::Auto);
    CHECK(heldOut->desc.affectDynamicIndirectLighting);
    CHECK(heldOut->desc.customDepthStencilMask == render::RenderStencilMask::Default);
    REQUIRE(rig.On(pair.components[1], [](TerrainComponent& value) noexcept {
        value.SetCastShadowAsTwoSided(true);
        value.SetShadowCacheBehavior(ShadowCacheBehavior::Always);
        value.SetAffectDistanceFieldLighting(false);
        value.SetAffectDynamicIndirectLighting(false);
        return value.SetCustomDepthStencilWriteMask(RendererStencilMask::Mask8);
    }));
    REQUIRE(rig.Tick());
    const SendFakeScene::Item* masked = rig.scene.Find(SendPairBases[1]);
    REQUIRE(masked != nullptr);
    CHECK(masked->desc.castShadowTwoSided && !masked->desc.affectDistanceFieldLighting);
    CHECK(masked->desc.shadowCacheBehavior == render::RenderShadowCacheBehavior::Always);
    CHECK(!masked->desc.affectDynamicIndirectLighting);
    CHECK(masked->desc.customDepthStencilMask == render::RenderStencilMask::Mask8);
    CHECK(rig.scene.Count(SendCall::RemoveComponent) == removed);
    CHECK(rig.scene.Count(SendCall::AddComponent) == added);
    REQUIRE(rig.GetWorld().Shutdown());
    CHECK(rig.scene.componentCount == 0 && rig.scene.textureCount == 0);
}

// transform과 콘솔 변수 변경은 값만 바꾼다(빼지 않는다). 같은 콘솔 변수 값은 다시 보내지 않는다.
TEST(Terrain_RenderSendUpdatesInPlace) {
    SendPair pair;
    SendRig& rig = pair.rig;
    World& world = rig.GetWorld();
    usize from = rig.scene.callCount;
    auto root = world.With<TerrainProxy>(
        pair.terrain, [](TerrainProxy& proxy) noexcept { return proxy.SceneRootHandle(); });
    REQUIRE(root);
    REQUIRE(world.With<SceneComponent>(root.Value(), [](SceneComponent& value) noexcept {
        return value.SetRelativeLocation(Vec3d(500.0, 0.0, 20.0));
    }));
    CHECK(rig.scene.Count(SendCall::UpdateComponent, from) >= 2);
    const SendFakeScene::Item* moved = rig.scene.Find(SendPairBases[1]);
    REQUIRE(moved != nullptr);
    CHECK(SendNear(moved->desc.localToWorld.At(3, 0), 507.0));
    CHECK(SendNear(moved->desc.actorWorldPosition.x, 500.0));
    CHECK(SendNear(moved->desc.bounds.origin.z, 20.5));

    const float distribution = moved->desc.lodOnePlusDistributionScalarSquared;
    config::ConfigContext& context = rig.settings.Context();
    REQUIRE(context.AddAssignment(config::ConfigLayer::Console, "console",
                                  "terrain.lod_distribution_scale", "2.0"));
    REQUIRE(context.Sync());
    from = rig.scene.callCount;
    REQUIRE(rig.Tick());
    CHECK(rig.scene.Count(SendCall::UpdateComponent, from) == 2);
    const SendFakeScene::Item* tuned = rig.scene.Find(SendPairBases[0]);
    REQUIRE(tuned != nullptr);
    CHECK(tuned->desc.lodOnePlusDistributionScalarSquared > distribution);
    from = rig.scene.callCount;
    REQUIRE(rig.Tick());
    CHECK(rig.scene.callCount == from);
    CHECK(rig.scene.Count(SendCall::RemoveComponent) == 0 && rig.logs.Errors() == 0);
    REQUIRE(world.Shutdown());
}

// 자리 검사는 등록과 관계없이 크기를 보고, 부분 갱신은 상자·LOD 오차가 바뀔 때만 값을 다시 보낸다.
TEST(Terrain_RenderSendPartialUpdate) {
    SendPair pair;
    SendRig& rig = pair.rig;
    const ObjectHandle second = pair.components[1];
    Array<uint8> mips(TerrainAllocator());
    REQUIRE(mips.TryResize(
        TerrainRenderTexture::MipChainByteSize(IntVec2(SendTexels, SendTexels), SendMips)));
    for (uint8& texel : mips) {
        texel = 7;
    }

    float deltas[SendDeltas] = {};
    const Box<double> sameBox = SendSlot(pair.heightmap, 1).localBox;
    const Box<double> tallBox = SendSlot(pair.heightmap, 1, 40.0).localBox;
    Vec2 blocks[SendBlocks] = {Vec2(0.0f, 1.0f)};
    const auto update = [&](const Box<double>& box, Span<const uint8> texels) noexcept {
        return rig.On(second, [&](TerrainComponent& value) noexcept {
            return value.UpdateHeightmap(texels, box, deltas, blocks);
        });
    };

    usize from = rig.scene.callCount;
    REQUIRE(update(sameBox, mips.View()));
    CHECK(rig.scene.callCount == from + SendMips);
    // 둘째 영역의 첫 texel만 새 값이다.
    CHECK(pair.heightmap->MipChain()[0] == 0);
    CHECK(pair.heightmap->MipChain()[SendTexels * TerrainRenderTexture::BytesPerTexel] == 7);

    from = rig.scene.callCount;
    REQUIRE(update(tallBox, mips.View()));
    CHECK(rig.scene.Count(SendCall::UpdateComponent, from) == 1);
    CHECK(SendNear(rig.scene.Find(SendPairBases[1])->desc.bounds.boxExtent.z, 20.0));

    // 상자가 같아도 높이 묶음이 바뀌면 값을 다시 보낸다(간접광 voxel 점유가 읽는다).
    blocks[0] = Vec2(0.5f, 1.0f);
    from = rig.scene.callCount;
    REQUIRE(update(tallBox, mips.View()));
    CHECK(rig.scene.Count(SendCall::UpdateComponent, from) == 1);
    CHECK(rig.scene.Find(SendPairBases[1])->blockCount == SendBlocks &&
          rig.scene.Find(SendPairBases[1])->firstBlock.x == 0.5f);

    // 크기가 다르면 아무것도 바뀌지 않는다.
    from = rig.scene.callCount;
    CHECK(update(sameBox, mips.View().Slice(1, mips.Size() - 1)).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(rig.On(second,
                 [&](TerrainComponent& value) noexcept {
                     return value.UpdateHeightmap(mips.View(), sameBox, deltas, Span<const Vec2>{});
                 })
              .Error() == ErrorCode::InvalidArgument);
    CHECK(rig.scene.callCount == from);

    // 값이 같으면 올리지 않는다.
    from = rig.scene.callCount;
    REQUIRE(update(tallBox, mips.View()));
    CHECK(rig.scene.callCount == from);

    // mip 하나가 실패하면 오류이고, 같은 갱신을 다시 하면 올리지 못한 mip부터 이어서 올린다.
    for (uint8& texel : mips) {
        texel = 9;
    }

    rig.scene.failRegionMip = 1;
    CHECK(update(tallBox, mips.View()).Error() == ErrorCode::OutOfMemory);
    CHECK(!rig.scene.HasContentOf(*pair.heightmap));
    rig.scene.failRegionMip = -1;
    from = rig.scene.callCount;
    REQUIRE(update(tallBox, mips.View()));
    CHECK(rig.scene.Count(SendCall::UpdateRegion, from) == SendMips - 1);
    CHECK(rig.scene.HasContentOf(*pair.heightmap) && rig.scene.badRegions == 0);

    // 잘못된 자리는 거부하고 있던 자리를 지킨다.
    REQUIRE(rig.On(second, [&](TerrainComponent& value) noexcept {
        TerrainHeightmapSlot outside = SendSlot(pair.heightmap, 2);
        CHECK(value.SetHeightmapSlot(Move(outside)).Error() == ErrorCode::InvalidArgument);
        TerrainHeightmapSlot unaligned = SendSlot(pair.heightmap, 0);
        unaligned.texelOffset.x = 1;
        CHECK(value.SetHeightmapSlot(Move(unaligned)).Error() == ErrorCode::InvalidArgument);
        TerrainHeightmapSlot shortDeltas = SendSlot(pair.heightmap, 0);
        shortDeltas.mipToMipMaxDeltas.Clear();
        CHECK(value.SetHeightmapSlot(Move(shortDeltas)).Error() == ErrorCode::InvalidArgument);
        TerrainHeightmapSlot noBlocks = SendSlot(pair.heightmap, 0);
        noBlocks.heightBlocks.Clear();
        CHECK(value.SetHeightmapSlot(Move(noBlocks)).Error() == ErrorCode::InvalidArgument);
        CHECK(value.HeightmapSlot().heightmap == pair.heightmap && value.IsRenderSent());
    }));
    REQUIRE(rig.GetWorld().Shutdown());
}

// 같은 LOD 그룹의 두 지형은 첫 component를 원점으로 한 격자를 나눈다. 돌리고 키운 그룹도 칸이
// 겹치지 않는다.
TEST(Terrain_RenderSendLodGroupCoordinates) {
    constexpr double scale = 100.0;
    const Quatd turned = Rotator<double>(0.0, 30.0, 0.0).ToQuaternion();
    SendTerrain first;
    first.lodGroupKey = SendLodGroup;
    first.root = Transform(turned, Vec3d(1000.0, 2000.0, 0.0), Vec3d(scale, scale, scale));
    SendPair pair(first);
    SendRig& rig = pair.rig;
    CHECK(rig.scene.Find(SendPairBases[0])->desc.gridCoord == IntVec2(0, 0));
    CHECK(rig.scene.Find(SendPairBases[1])->desc.gridCoord == IntVec2(1, 0));

    // 둘째 지형은 첫 지형의 (−1, 2)칸 자리다.
    SendTerrain next = first;
    next.guidLow = 2;
    next.root.translation =
        first.root.translation +
        turned.RotateVector(Vec3d(-SendQuads * scale, 2.0 * SendQuads * scale, 0.0));
    Array<ObjectHandle> components(TerrainAllocator());
    const IntVec2 bases[] = {IntVec2{0, 7 * SendQuads}};
    const ObjectHandle terrain = rig.Spawn(next, bases, components);
    REQUIRE(!terrain.IsNull());
    REQUIRE(rig.On(components[0], [&](TerrainComponent& value) noexcept {
        return value.SetHeightmapSlot(SendSlot(SendHeightmap(1), 0));
    }));
    REQUIRE(rig.Tick());
    const SendFakeScene::Item* joined = rig.scene.Find(bases[0]);
    REQUIRE(joined != nullptr);
    CHECK(joined->desc.gridCoord == IntVec2(-1, 9) && joined->desc.lodGroupKey == SendLodGroup);
    CHECK(rig.logs.Warnings() == 0);

    // transform만 바뀌면 좌표는 그대로다.
    REQUIRE(rig.GetWorld().With<TerrainProxy>(terrain, [&](TerrainProxy& proxy) noexcept {
        return rig.GetWorld().With<SceneComponent>(
            proxy.SceneRootHandle(), [](SceneComponent& value) noexcept {
                return value.SetRelativeLocation(Vec3d(90000.0, 0.0, 0.0));
            });
    }));
    CHECK(rig.scene.Find(bases[0])->desc.gridCoord == IntVec2(-1, 9));
    REQUIRE(rig.GetWorld().Shutdown());
}

// bounds는 넣은 상자를 옮기고 component와 proxy의 넓힘을 더한 것이다.
TEST(Terrain_RenderSendBounds) {
    SendPair pair;
    SendRig& rig = pair.rig;
    REQUIRE(rig.GetWorld().With<TerrainProxy>(pair.terrain, [](TerrainProxy& proxy) noexcept {
        proxy.positiveZBoundsExtension = 30.0f;
        return proxy.ResendRenderValues();
    }));
    REQUIRE(rig.On(pair.components[0], [](TerrainComponent& value) noexcept {
        value.negativeZBoundsExtension = 9.0f;
        value.ResendRenderValues();
        // 상자 Z 0–1에 아래 9, 위 30을 더한 −9–31이다.
        CHECK(SendNear(value.Bounds().origin.z, 11.0));
        CHECK(SendNear(value.Bounds().boxExtent.z, 20.0));
    }));
    const SendFakeScene::Item* sent = rig.scene.Find(SendPairBases[0]);
    REQUIRE(sent != nullptr);
    CHECK(SendNear(sent->desc.bounds.boxExtent.z, 20.0));
    CHECK(SendNear(sent->desc.localBounds.extent.z, 20.0));
    REQUIRE(rig.GetWorld().Shutdown());
}

// 여러 자리를 함께 바꾸다 하나라도 맞지 않으면 아무것도 바뀌지 않는다.
TEST(Terrain_RenderSendSetRenderDataIsAtomic) {
    SendPair pair;
    SendRig& rig = pair.rig;
    Array<ObjectHandle> others(TerrainAllocator());
    SendTerrain desc;
    desc.guidLow = 2;
    const IntVec2 bases[] = {IntVec2{0, 0}};
    REQUIRE(!rig.Spawn(desc, bases, others).IsNull());

    const SharedPtr<TerrainRenderTexture> next = SendHeightmap(2);
    const usize from = rig.scene.callCount;
    // 둘째 항목이 텍스처 밖이다.
    TerrainRenderDataAssignment outside[2];
    outside[0].component = pair.components[0];
    outside[0].slot = SendSlot(next, 0);
    outside[1].component = pair.components[1];
    outside[1].slot = SendSlot(next, 2);
    // 둘째 항목이 다른 지형의 component다.
    TerrainRenderDataAssignment foreign[2];
    foreign[0].component = pair.components[0];
    foreign[0].slot = SendSlot(next, 0);
    foreign[1].component = others[0];
    foreign[1].slot = SendSlot(next, 1);
    REQUIRE(rig.GetWorld().With<TerrainProxy>(pair.terrain, [&](TerrainProxy& proxy) noexcept {
        CHECK(proxy.SetRenderData(Span<TerrainRenderDataAssignment>(outside)).Error() ==
              ErrorCode::InvalidArgument);
        CHECK(proxy.SetRenderData(Span<TerrainRenderDataAssignment>(foreign)).Error() ==
              ErrorCode::InvalidArgument);
    }));
    // 넘긴 값도 그대로다.
    CHECK(outside[0].slot.heightmap == next && foreign[0].slot.heightmap == next);
    for (const ObjectHandle component : pair.components) {
        REQUIRE(rig.On(component, [&](TerrainComponent& value) noexcept {
            CHECK(value.HeightmapSlot().heightmap == pair.heightmap);
        }));
    }

    CHECK(rig.scene.callCount == from && next->UserCount() == 0);
    REQUIRE(rig.GetWorld().Shutdown());
}

// 텍스처와 LOD 그룹을 함께 바꾸다 값 넣기가 실패하면 새로 잡은 것을 되돌리고 옛 것도 놓는다.
TEST(Terrain_RenderSendSwapFailureReleasesBoth) {
    SendTerrain desc;
    desc.lodGroupKey = SendLodGroup;
    SendPair pair(desc);
    SendRig& rig = pair.rig;
    const SharedPtr<TerrainRenderTexture> next = SendHeightmap(1);
    REQUIRE(rig.GetWorld().With<TerrainProxy>(
        pair.terrain, [](TerrainProxy& proxy) noexcept { proxy.lodGroupKey = SendLodGroup + 1; }));
    rig.scene.failUpdateComponent = true;
    REQUIRE(rig.On(pair.components[0], [&](TerrainComponent& value) noexcept {
        return value.SetHeightmapSlot(SendSlot(next, 0));
    }));
    CHECK(!rig.IsSent(pair.components[0]) && rig.logs.Errors() == 1);
    CHECK(next->UserCount() == 0 && pair.heightmap->UserCount() == 1);
    CHECK(rig.scene.textureCount == 1 && rig.scene.componentCount == 1);

    // 다음 변경이 새 값으로 다시 보낸다. 새 그룹의 첫 component가 원점이다.
    rig.scene.failUpdateComponent = false;
    for (usize index = pair.components.Size(); index-- > 0;) {
        REQUIRE(rig.On(pair.components[index],
                       [](TerrainComponent& value) noexcept { value.ResendRenderValues(); }));
    }

    REQUIRE(rig.Tick());
    const SendFakeScene::Item* first = rig.scene.Find(SendPairBases[0]);
    const SendFakeScene::Item* second = rig.scene.Find(SendPairBases[1]);
    REQUIRE(first != nullptr && second != nullptr);
    CHECK(first->desc.lodGroupKey == SendLodGroup + 1);
    CHECK(second->desc.lodGroupKey == SendLodGroup + 1);
    CHECK(second->desc.gridCoord == IntVec2(0, 0) && first->desc.gridCoord == IntVec2(-1, 0));
    CHECK(rig.scene.unknownHandles == 0 && rig.logs.Errors() == 1);
    REQUIRE(rig.GetWorld().Shutdown());
}

// 렌더 연결이 없으면 콘솔 변수를 읽지 않는다: 설정 문맥이 없는 World도 자료를 받고 Tick한다
// (읽으면 Fatal이다).
TEST(Terrain_RenderSendWithoutConsoleSettings) {
    TerrainTestLogs logs;
    TerrainTestWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    Array<ObjectHandle> components(TerrainAllocator());
    const ObjectHandle terrain = SendSpawn(world, {}, SendPairBases, components);
    REQUIRE(SendAssignPair(world, terrain, components.View(), SendHeightmap(2)));
    REQUIRE(world.Tick(SendStep));
    REQUIRE(world.With<TerrainProxy>(
        terrain, [](TerrainProxy& proxy) noexcept { return proxy.ResendRenderValues(); }));
    REQUIRE(world.Tick(SendStep));
    CHECK(logs.Errors() == 0 && logs.Warnings() == 0);
    REQUIRE(world.Shutdown());
}

#if ROCKS_WITH_EDITOR_DATA
// component와 proxy 필드 편집은 값만 다시 보낸다(AfterEdit).
TEST(Terrain_RenderSendAfterFieldEdits) {
    SendPair pair;
    SendRig& rig = pair.rig;
    World& world = rig.GetWorld();
    const auto edit = [&](TypeId type, ObjectHandle target, const char* name,
                          int64 number) noexcept {
        auto acquired = rig.fixture.types.Acquire(type);
        REQUIRE(acquired);
        PropertyPathBuffer path;
        REQUIRE(ParsePropertyPath(acquired.Value(), StringView(name), path));
        FieldValue value(rig.fixture.allocator);
        value.kind = ValueKind::Int32;
        value.signedInteger = number;
        const ObjectHandle targets[] = {target};
        auto edited = EditField(world.Objects(), world.Access(), targets, path.View(), value,
                                EditChangeKind::Committed, EditOrigin::User);
        // 쓰기가 거절되어도 Success다. 쓰인 객체 수로 확인한다.
        REQUIRE(edited);
        CHECK(edited.Value().written == 1);
    };

    const usize from = rig.scene.callCount;
    edit(ObjectTypeIdOf<TerrainComponent>(), pair.components[0], "forcedLod", 1);
    CHECK(rig.scene.Find(SendPairBases[0])->desc.forcedLod == 1);
    CHECK(rig.scene.Find(SendPairBases[1])->desc.forcedLod == -1);
    edit(ObjectTypeIdOf<Terrain>(), pair.terrain, "maxLodLevel", 0);
    CHECK(rig.scene.Find(SendPairBases[1])->desc.lastLodIndex == 0);

    // 머티리얼을 바꿔도 빼지 않고 그 자리에서 바꾼다.
    REQUIRE(world.With<TerrainProxy>(pair.terrain, [](TerrainProxy& proxy) noexcept {
        proxy.terrainMaterial.asset = SendMaterial;
        return proxy.ResendRenderValues();
    }));
    // 그리는 것은 그 머티리얼의 지형 조합을 부모로 하는 런타임 머티리얼이다(14.7.2절).
    auto combination =
        DerivedAssetId(DerivedAssetRecipeView{TerrainMaterialGeneratorName, SendMaterial, ""});
    REQUIRE(combination);
    CHECK(rig.materials.RuntimeMaterialParent(
              rig.scene.Find(SendPairBases[0])->materials[0].runtime) == combination.Value());
    CHECK(rig.scene.Count(SendCall::RemoveComponent, from) == 0);

    // PrimitiveComponent의 필드는 setter로만 바꾼다. 다음 갱신 지점에서 새 값으로 그린다.
    REQUIRE(world.With<TerrainComponent>(pair.components[0], [](TerrainComponent& value) noexcept {
        value.SetTranslucencySortPriority(3);
    }));
    REQUIRE(world.Tick(SendStep));
    REQUIRE(rig.scene.Find(SendPairBases[0]) != nullptr);
    CHECK(rig.scene.Find(SendPairBases[0])->desc.translucencySortPriority == 3);
    REQUIRE(world.Shutdown());
}
#endif

} // namespace rocks::test::terrain_render_send_tests_file
