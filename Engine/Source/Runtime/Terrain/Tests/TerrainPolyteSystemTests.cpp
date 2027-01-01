// 지형 Polyte 메시의 수명 시험이다(Docs/Design/Terrain 16.7절): 묶음의 아홉 상태, 붓과 undo,
// Tick마다의 해시 수, 머티리얼 값, region과 레벨, 이동, 게임, 사라진 객체, 지형마다의 실패.
#include <Base/InitializerList.h>
#include <Terrain/Actors/Terrain.generated.h>
#include <Terrain/Components/TerrainWeightmapAllocation.h>
#include <Terrain/Render/TerrainWeightmaps.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>

#include "TerrainPolyteSystemTestSupport.h"

#include <Base/Compiler.h>

namespace rocks::test::terrain_polyte_system_tests_file {

using namespace rocks::test::terrain_polyte_system;
using State = TerrainPolyteGroupState;

namespace {

// 묶음 하나의 두 component다.
constexpr IntVec2 PairBases[] = {IntVec2{0, 0}, IntVec2{SendQuads, 0}};
// 앞 둘은 한 묶음이고 마지막은 다음 묶음이다.
constexpr IntVec2 TwoGroupBases[] = {IntVec2{0, 0}, IntVec2{SendQuads, 0},
                                     IntVec2{PolyteGroupQuads, 0}};
constexpr IntVec2 NextGroupBase[] = {IntVec2{PolyteGroupQuads, 0}};

bool ShownOnce(PolyteRig& rig, PolyteShown& out) noexcept {
    const Array<PolyteShown> shown = rig.Meshes();
    if (shown.Size() != 1) {
        return false;
    }

    out = shown[0];
    return true;
}

// 지형의 모든 component에 function을 부른다.
template <class Function>
bool OnAll(PolyteRig& rig, Function&& function) noexcept {
    for (const ObjectHandle component : rig.components) {
        if (!rig.rig.On(component, function)) {
            return false;
        }
    }

    return true;
}

Result<void> PlaceTerrain(PolyteRig& rig, const Transform& transform) noexcept {
    auto root = rig.OnProxy(rig.terrain,
                            [](TerrainProxy& proxy) noexcept { return proxy.SceneRootHandle(); });
    SendMust(root);
    return rig.GetWorld().With<SceneComponent>(root.Value(), [&](SceneComponent& value) noexcept {
        return value.SetRelativeTransform(transform);
    });
}

} // namespace

// 저장된 묶음마다 메시 하나가 제자리에 생기고, 다 읽으면 Ready다. 할 일이 없으면 프레임을 이어
// 달라고 하지 않는다.
TEST(Terrain_PolyteMeshesFollowTheSavedGroups) {
    PolyteRig rig;
    REQUIRE(rig.Start(TwoGroupBases));
    REQUIRE(rig.Save());
    REQUIRE(rig.Tick());
    CHECK(rig.AllAre(State::Checking, 2));
    CHECK(rig.Meshes().IsEmpty() && rig.AllLinked(false));
    CHECK(rig.Subsystem().WantsEditorFrame());

    REQUIRE(rig.Tick());
    CHECK(rig.AllAre(State::Loading, 2));
    Array<AssetId> saved(TerrainAllocator());
    REQUIRE(rig.ListMeshes(rig.terrain, saved));
    const Array<PolyteShown> shown = rig.Meshes();
    REQUIRE(shown.Size() == 2 && saved.Size() == 2);
    CHECK(shown[0].actor == shown[1].actor);
    CHECK(shown[0].asset == saved[0] && shown[1].asset == saved[1]);
    CHECK(shown[0].location == Vec3d::Zero());
    CHECK(shown[1].location == Vec3d(PolyteGroupQuads * PolyteScale, 0.0, 0.0));
    CHECK(shown[0].sections == 2 && shown[1].sections == 1);
    CHECK(rig.Linked(rig.components[0]) == shown[0].component);
    CHECK(rig.Linked(rig.components[1]) == shown[0].component);
    CHECK(rig.Linked(rig.components[2]) == shown[1].component);
    CHECK(!rig.Subsystem().WantsEditorFrame());

    REQUIRE(rig.FinishLoading(shown[0], true));
    CHECK(rig.CountOf(State::Ready) == 1 && rig.CountOf(State::Loading) == 1);
    REQUIRE(rig.FinishLoading(shown[1], true));
    CHECK(rig.AllAre(State::Ready, 2) && rig.AllAre(State::Ready, 2, rig.terrain));
    CHECK(rig.rig.logs.Warnings() == 0 && rig.rig.logs.Errors() == 0);
    REQUIRE(rig.GetWorld().Shutdown());
    CHECK(rig.preparer.recipes.held == 0 && rig.rig.materials.LiveCount() == 0);
    CHECK(rig.rig.scene.unknownHandles == 0);
}

// 저장하지 않았으면 Stale, 메시가 색인에 없거나 읽은 메시에 Polyte 데이터가 없으면 Missing이다.
// 없는 메시는 저장이 끝나 에셋이 바뀌면 다시 찾는다.
TEST(Terrain_PolyteGroupsWithoutAMesh) {
    PolyteRig rig;
    REQUIRE(rig.Start(PairBases));
    REQUIRE(rig.Tick(3));
    CHECK(rig.AllAre(State::Stale));

    REQUIRE(rig.Write(rig.terrain));
    REQUIRE(rig.Tick(2));
    CHECK(rig.AllAre(State::Missing));
    CHECK(rig.Meshes().IsEmpty() && rig.AllLinked(false));

    CHECK(!rig.Subsystem().WantsEditorFrame());

    REQUIRE(rig.Index(rig.terrain));
    REQUIRE(rig.Tick());
    CHECK(rig.AllAre(State::Missing));
    const AssetId saved[] = {PolyteLevelId};
    REQUIRE(rig.manager.manager->RefreshAssets(saved) && rig.manager.Pump());
    CHECK(rig.Subsystem().WantsEditorFrame());
    REQUIRE(rig.Tick());
    CHECK(rig.AllAre(State::Loading) && rig.AllLinked(true));
    CHECK(!rig.Subsystem().WantsEditorFrame());

    PolyteShown shown;
    REQUIRE(ShownOnce(rig, shown));
    REQUIRE(rig.FinishLoading(shown, false));
    CHECK(rig.AllAre(State::Missing));
}

// 모두 구멍인 묶음은 메시를 찾지 않는다. 구멍이 메워지면 저장할 때까지 Stale이다.
TEST(Terrain_PolyteGroupsOfHolesHaveNoMesh) {
    PolyteRig rig(WorldKind::Game);
    REQUIRE(rig.Start(TwoGroupBases));
    REQUIRE(rig.Save());
    REQUIRE(rig.OnProxy(
        rig.terrain, [](TerrainProxy& proxy) noexcept { proxy.polyteGroups[0].isEmpty = true; }));
    const uint32 infos = rig.rig.logs.Infos();
    REQUIRE(rig.Tick(2));
    CHECK(rig.CountOf(State::Empty) == 1 && rig.CountOf(State::Loading) == 1);
    CHECK(rig.Meshes().Size() == 1);
    CHECK(rig.Linked(rig.components[0]).IsNull() && !rig.Linked(rig.components[2]).IsNull());
    CHECK(!rig.Subsystem().WantsEditorFrame());
    CHECK(rig.rig.logs.Infos() == infos && rig.rig.logs.Warnings() == 0);
#if ROCKS_WITH_EDITOR_DATA
    constexpr uint16 Filled = 9000;
    REQUIRE(rig.Sculpt(rig.components[0], Filled));
    REQUIRE(rig.Tick(2));
    CHECK(rig.CountOf(State::Stale) == 1 && rig.CountOf(State::Empty) == 0);
#endif
}

// 그리기 설정이 묶음 안에서 다르거나, 그리기 거리가 있거나, 숨은 묶음은 메시가 없다. 되돌리면
// 해시를 다시 구하지 않고 바로 만든다. 설정은 그 Tick 끝에 렌더 장면으로 가고 다음 Tick에 본다.
TEST(Terrain_PolyteGroupsNeedOneDrawSetting) {
    PolyteRig rig;
    REQUIRE(rig.Start(PairBases));
    REQUIRE(rig.Save());
    REQUIRE(rig.MakeReady());

    REQUIRE(rig.rig.On(rig.components[1],
                       [](TerrainComponent& value) noexcept { value.SetCastShadow(false); }));
    REQUIRE(rig.Tick(2));
    CHECK(rig.AllAre(State::Mixed) && rig.Meshes().IsEmpty() && rig.AllLinked(false));

    // 모두 같으면 메시가 그 설정을 받는다.
    REQUIRE(rig.rig.On(rig.components[0],
                       [](TerrainComponent& value) noexcept { value.SetCastShadow(false); }));
    REQUIRE(rig.Tick(2));
    CHECK(rig.AllAre(State::Loading) && rig.AllLinked(true));
    PolyteShown shown;
    REQUIRE(ShownOnce(rig, shown));
    CHECK(!shown.castsShadow);

    constexpr float Distance = 5000.0f;
    REQUIRE(OnAll(rig, [](TerrainComponent& value) noexcept {
        return value.SetDesiredMaxDrawDistance(Distance);
    }));
    REQUIRE(rig.Tick(2));
    CHECK(rig.AllAre(State::DrawDistance) && rig.Meshes().IsEmpty() && rig.AllLinked(false));

    REQUIRE(OnAll(rig, [](TerrainComponent& value) noexcept {
        return value.SetDesiredMaxDrawDistance(0.0f);
    }));
    REQUIRE(OnAll(rig, [](TerrainComponent& value) noexcept { value.SetVisibility(false); }));
    REQUIRE(rig.Tick(2));
    CHECK(rig.AllAre(State::Hidden) && rig.Meshes().IsEmpty() && rig.AllLinked(false));

    // 하나만 보이면 메시 하나로 나타낼 수 없다.
    REQUIRE(rig.rig.On(rig.components[0],
                       [](TerrainComponent& value) noexcept { value.SetVisibility(true); }));
    REQUIRE(rig.Tick(2));
    CHECK(rig.AllAre(State::Mixed) && rig.Meshes().IsEmpty() && rig.AllLinked(false));

    REQUIRE(OnAll(rig, [](TerrainComponent& value) noexcept { value.SetVisibility(true); }));
    REQUIRE(rig.Tick(2));
    CHECK(rig.AllAre(State::Loading) && rig.AllLinked(true));
    CHECK(rig.rig.logs.Warnings() == 0 && rig.rig.logs.Errors() == 0);
}

// 묶음의 custom primitive data가 모두 같으면 메시가 그 값을 받는다. 다르면 0이고 지형마다 한 번
// 알린다(Renderer 58.7절).
TEST(Terrain_PolyteMeshTakesSharedCustomPrimitiveData) {
    PolyteRig rig;
    REQUIRE(rig.Start(PairBases));
    REQUIRE(rig.Save());
    REQUIRE(rig.MakeReady());
    PolyteShown shown;
    REQUIRE(ShownOnce(rig, shown));
    const auto valueOf = [&](usize index) noexcept {
        float value = 0.0f;
        SendMust(rig.GetWorld().With<TerrainPolyteComponent>(
            shown.component, [&](const TerrainPolyteComponent& mesh) noexcept {
                const Span<const float> values = mesh.CustomPrimitiveData();
                value = index < values.Size() ? values[index] : 0.0f;
            }));
        return value;
    };
    REQUIRE(OnAll(rig, [](TerrainComponent& value) noexcept {
        return value.SetCustomPrimitiveDataFloat(1, 3.0f);
    }));
    CHECK(rig.Subsystem().WantsEditorFrame());
    REQUIRE(rig.Tick());
    CHECK(valueOf(0) == 0.0f && valueOf(1) == 3.0f);
    CHECK(rig.AllAre(State::Ready) && !rig.Subsystem().WantsEditorFrame());
    CHECK(rig.rig.logs.Warnings() == 0);

    for (const float value : {5.0f, 6.0f}) {
        REQUIRE(rig.rig.On(rig.components[0], [value](TerrainComponent& component) noexcept {
            return component.SetCustomPrimitiveDataFloat(1, value);
        }));
        REQUIRE(rig.Tick());
        CHECK(valueOf(1) == 0.0f && rig.rig.logs.Warnings() == 1);
    }

    REQUIRE(OnAll(rig, [](TerrainComponent& value) noexcept {
        return value.SetCustomPrimitiveDataFloat(1, 6.0f);
    }));
    REQUIRE(rig.Tick());
    CHECK(valueOf(1) == 6.0f);

    // 새로 만든 메시도 지금 값을 받는다.
    REQUIRE(OnAll(rig, [](TerrainComponent& value) noexcept { value.SetVisibility(false); }));
    REQUIRE(rig.Tick(2));
    REQUIRE(rig.Meshes().IsEmpty());
    REQUIRE(OnAll(rig, [](TerrainComponent& value) noexcept { value.SetVisibility(true); }));
    REQUIRE(rig.Tick(2));
    REQUIRE(ShownOnce(rig, shown));
    CHECK(valueOf(1) == 6.0f && rig.rig.logs.Warnings() == 1 && rig.rig.logs.Errors() == 0);
}

// 양면 그림자와 custom depth 설정이 메시로 간다. stencil 쓰기 마스크만 달라도 다른 설정이다.
TEST(Terrain_PolyteMeshTakesCustomDepthAndTwoSidedShadow) {
    PolyteRig rig;
    REQUIRE(rig.Start(PairBases));
    REQUIRE(rig.Save());
    REQUIRE(rig.MakeReady());

    constexpr int32 Stencil = 8;
    REQUIRE(OnAll(rig, [](TerrainComponent& value) noexcept {
        value.SetCastShadowAsTwoSided(true);
        value.SetShadowCacheBehavior(ShadowCacheBehavior::Rigid);
        value.SetRenderCustomDepth(true);
        return value.SetCustomDepthStencilValue(Stencil);
    }));
    REQUIRE(rig.rig.On(rig.components[0], [](TerrainComponent& value) noexcept {
        return value.SetCustomDepthStencilWriteMask(RendererStencilMask::Mask8);
    }));
    REQUIRE(rig.Tick(2));
    CHECK(rig.AllAre(State::Mixed) && rig.Meshes().IsEmpty());

    REQUIRE(rig.rig.On(rig.components[1], [](TerrainComponent& value) noexcept {
        return value.SetCustomDepthStencilWriteMask(RendererStencilMask::Mask8);
    }));
    REQUIRE(rig.Tick(2));
    PolyteShown shown;
    REQUIRE(ShownOnce(rig, shown));
    REQUIRE(rig.GetWorld().With<StaticMeshComponent>(
        shown.component, [](StaticMeshComponent& mesh) noexcept {
            CHECK(mesh.CastsShadowAsTwoSided() && mesh.RendersCustomDepth());
            CHECK(mesh.ShadowCacheBehavior() == ShadowCacheBehavior::Rigid);
            CHECK(mesh.CustomDepthStencilWriteMask() == RendererStencilMask::Mask8);
            CHECK(mesh.CustomDepthStencilValue() == Stencil);
        }));
}

// enablePolyte를 끄면 메시와 그 Actor가 사라지고 묶음이 없다.
TEST(Terrain_PolyteGoesWhenDisabled) {
    PolyteRig rig;
    REQUIRE(rig.Start(PairBases));
    REQUIRE(rig.Save());
    REQUIRE(rig.MakeReady());
    PolyteShown shown;
    REQUIRE(ShownOnce(rig, shown));
    CHECK(rig.preparer.recipes.held > rig.components.Size());

    REQUIRE(rig.OnProxy(rig.terrain, [](TerrainProxy& proxy) noexcept {
        proxy.enablePolyte = false;
        return proxy.ResendRenderValues();
    }));
    REQUIRE(rig.Tick());
    REQUIRE(rig.GetWorld().Settle());
    CHECK(rig.Subsystem().Polyte().Counts(rig.GetWorld()).Total() == 0);
    CHECK(rig.AllLinked(false) && !rig.GetWorld().HasActor(shown.actor));
    // heightmap으로 그리는 머티리얼만 남는다.
    CHECK(rig.preparer.recipes.held == rig.components.Size());
    CHECK(rig.rig.materials.LiveCount() == rig.components.Size());
}

#if ROCKS_WITH_EDITOR_DATA
// 데이터가 바뀐 묶음은 곧바로 heightmap으로 돌아가고, 가만히 있은 뒤 해시를 견준다. 같은 데이터로
// 돌아오면 메시를 다시 만들지 않고 잇는다.
TEST(Terrain_PolyteFollowsSculptingAndUndo) {
    PolyteRig rig;
    REQUIRE(rig.Start(TwoGroupBases));
    REQUIRE(rig.Save());
    REQUIRE(rig.MakeReady());
    const ObjectHandle first = rig.Linked(rig.components[0]);
    const ObjectHandle second = rig.Linked(rig.components[2]);
    constexpr uint16 Saved = PolyteRig::SeedStep;
    constexpr uint16 Sculpted = 9000;

    // 붓질하는 동안에는 해시를 구하지 않는다. 다른 묶음은 그대로다.
    for (uint16 stroke = 0; stroke < 3; ++stroke) {
        REQUIRE(rig.Sculpt(rig.components[0], static_cast<uint16>(Sculpted + stroke)));
        REQUIRE(rig.Tick());
        CHECK(rig.CountOf(State::Checking) == 1 && rig.CountOf(State::Ready) == 1);
        CHECK(rig.Linked(rig.components[0]).IsNull() && rig.Linked(rig.components[1]).IsNull());
        CHECK(rig.Linked(rig.components[2]) == second);
    }

    // 붓질을 되돌리면 같은 메시다.
    REQUIRE(rig.Sculpt(rig.components[0], Saved));
    REQUIRE(rig.Tick(2));
    CHECK(rig.AllAre(State::Ready, 2));
    CHECK(rig.Linked(rig.components[0]) == first && rig.Linked(rig.components[1]) == first);

    // 바뀐 채로 멈추면 낡은 것이다.
    REQUIRE(rig.Sculpt(rig.components[0], Sculpted));
    REQUIRE(rig.Tick(2));
    CHECK(rig.CountOf(State::Stale) == 1 && rig.CountOf(State::Ready) == 1);
    CHECK(rig.Meshes().Size() == 1 && !rig.Subsystem().WantsEditorFrame());

    // 저장하면 새 메시를 읽는다.
    REQUIRE(rig.Save());
    REQUIRE(rig.Tick());
    CHECK(rig.CountOf(State::Loading) == 1 && rig.CountOf(State::Ready) == 1);
    CHECK(rig.AllLinked(true) && rig.Linked(rig.components[2]) == second);
}

// 해시는 Tick마다 네 묶음까지다.
TEST(Terrain_PolyteHashesAFewGroupsEachTick) {
    constexpr int32 GroupCount = 6;
    IntVec2 bases[GroupCount];
    for (int32 index = 0; index < GroupCount; ++index) {
        bases[index] = IntVec2(index * PolyteGroupQuads, 0);
    }

    PolyteRig rig;
    REQUIRE(rig.Start(bases));
    REQUIRE(rig.Save());
    REQUIRE(rig.Tick());
    CHECK(rig.CountOf(State::Checking) == GroupCount);
    REQUIRE(rig.Tick());
    CHECK(rig.CountOf(State::Loading) == TerrainPolyteSystem::MaxHashesPerTick);
    CHECK(rig.CountOf(State::Checking) == GroupCount - TerrainPolyteSystem::MaxHashesPerTick);
    CHECK(rig.Subsystem().WantsEditorFrame());
    REQUIRE(rig.Tick());
    CHECK(rig.AllAre(State::Loading, GroupCount) && !rig.Subsystem().WantsEditorFrame());
}

// 높이나 weight의 병합이 남은 지형은 기다린다. 기다리는 동안 프레임을 이어 달라고 하지 않는다. 충돌
// 병합은 기다리지 않는다.
TEST(Terrain_PolyteHashesWaitForTheMerge) {
    PolyteRig rig;
    REQUIRE(rig.Start(PairBases));
    REQUIRE(rig.Save());
    TerrainWorldSubsystem& subsystem = rig.Subsystem();
    TerrainMergeBatch batch;
    REQUIRE(subsystem.TakeMergeRequests(rig.TerrainId(), batch));
    REQUIRE(
        subsystem.RequestMerge(rig.TerrainId(), rig.components[0], TerrainMergeKind::Weightmap));
    REQUIRE(rig.Tick(4));
    CHECK(rig.AllAre(State::Checking) && !subsystem.WantsEditorFrame());

    // 병합이 바꾼 것 없이 끝나도 다시 본다.
    REQUIRE(subsystem.TakeMergeRequests(rig.TerrainId(), batch));
    CHECK(subsystem.WantsEditorFrame());
    REQUIRE(
        subsystem.RequestMerge(rig.TerrainId(), rig.components[0], TerrainMergeKind::Collision));
    REQUIRE(rig.Tick(2));
    CHECK(rig.AllAre(State::Loading));
}

// 메시의 모양을 정하는 설정이 저장된 것과 다르면 해시를 구하지 않고 Stale이다. 되돌리면 다시 쓴다.
TEST(Terrain_PolyteSettingsMakeGroupsStale) {
    PolyteRig rig;
    REQUIRE(rig.Start(PairBases));
    REQUIRE(rig.Save());
    REQUIRE(rig.MakeReady());

    const auto setLod = [&](int32 lod) noexcept {
        return rig.OnProxy(rig.terrain, [&](TerrainProxy& proxy) noexcept {
            proxy.polyteLodIndex = lod;
            return proxy.ResendRenderValues();
        });
    };
    REQUIRE(setLod(1));
    REQUIRE(rig.Tick());
    CHECK(rig.AllAre(State::Stale) && rig.Meshes().IsEmpty() && rig.AllLinked(false));
    CHECK(!rig.Subsystem().WantsEditorFrame());

    REQUIRE(setLod(0));
    REQUIRE(rig.Tick());
    CHECK(rig.AllAre(State::Loading) && rig.AllLinked(true));
}
#endif

// 머티리얼 값은 instance를 다시 만들지 않고 바로 바뀐다. weightmap이 바뀐 섹션만 새로 만든다.
TEST(Terrain_PolyteSectionsFollowTheMaterial) {
    PolyteRig rig;
    REQUIRE(rig.Start(PairBases));
    REQUIRE(rig.OnProxy(rig.terrain, [](TerrainProxy& proxy) noexcept {
        proxy.useDynamicMaterialInstance = true;
    }));
    REQUIRE(rig.Save());
    REQUIRE(rig.MakeReady());
    PolyteShown shown;
    REQUIRE(ShownOnce(rig, shown));
    const auto materialOf = [&](usize section) noexcept {
        auto read = rig.GetWorld().With<TerrainPolyteComponent>(
            shown.component, [&](TerrainPolyteComponent& mesh) noexcept {
                return mesh.RenderMaterial(static_cast<uint32>(section)).runtime;
            });
        SendMust(read);
        return read.Value();
    };
    const RuntimeMaterialId first = materialOf(0);
    const RuntimeMaterialId second = materialOf(1);
    REQUIRE(rig.rig.materials.Find(first) != nullptr && rig.rig.materials.Find(second) != nullptr);

    constexpr float Wetness = 0.25f;
    const Name wetness = rig.rig.fixture.Intern("Wetness");
    REQUIRE(rig.OnProxy(rig.terrain, [&](TerrainProxy& proxy) noexcept {
        return proxy.SetTerrainMaterialScalarParameterValue(wetness, Wetness);
    }));
    CHECK(materialOf(0) == first && materialOf(1) == second);
    for (const RuntimeMaterialId id : {first, second}) {
        const SendFakeMaterials::Material* material = rig.rig.materials.Find(id);
        REQUIRE(material != nullptr && material->scalarCount == 1);
        CHECK(material->scalars[0].parameter == wetness && material->scalars[0].value == Wetness);
    }

    REQUIRE(rig.Tick());
    CHECK(materialOf(0) == first && materialOf(1) == second);

    // 첫 component에 layer 하나를 칠한다.
    Array<TerrainWeightmapAllocation> allocations(TerrainAllocator());
    TerrainWeightmapAllocation allocation(TerrainAllocator());
    allocation.layerInfo.asset = AssetId{Guid{SendGuidHigh, 77}};
    allocation.layerName = rig.rig.fixture.Intern("Grass");
    allocation.textureIndex = 0;
    allocation.channel = 0;
    REQUIRE(allocations.TryPushBack(Move(allocation)));
    Array<SharedPtr<TerrainRenderTexture>> textures(TerrainAllocator());
    REQUIRE(textures.TryPushBack(SendHeightmap(1)));
    auto weightmaps = TerrainWeightmaps::Create(allocations.View(), Move(textures));
    REQUIRE(weightmaps);
    REQUIRE(rig.rig.On(rig.components[0], [&](TerrainComponent& value) noexcept {
        return value.SetWeightmaps(weightmaps.Value());
    }));
    REQUIRE(rig.Tick());
    CHECK(materialOf(0) != first && materialOf(1) == second);
    CHECK(rig.rig.materials.Find(first) == nullptr);
    CHECK(rig.AllAre(State::Ready) && rig.Linked(rig.components[0]) == shown.component);
    const SendFakeMaterials::Material* painted = rig.rig.materials.Find(materialOf(0));
    REQUIRE(painted != nullptr && painted->scalarCount == 1);
    CHECK(painted->scalars[0].value == Wetness);
}

// 섹션의 조합을 얻지 못한 묶음은 heightmap으로 그리고 Error 한 번이다. 다음에 훑을 때 다시 해 본다.
TEST(Terrain_PolyteWithoutACombinationStaysAHeightmap) {
    PolyteRig rig;
    REQUIRE(rig.Start(PairBases));
    REQUIRE(rig.Save());
    REQUIRE(rig.Tick());
    rig.preparer.recipes.failure = ErrorCode::NotFound;
    REQUIRE(rig.Tick());
    CHECK(rig.AllAre(State::Missing) && rig.AllLinked(false));
    const uint32 errors = rig.rig.logs.Errors();
    CHECK(errors == rig.components.Size());

    rig.Subsystem().PolyteGroupsChanged();
    REQUIRE(rig.Tick());
    CHECK(rig.AllAre(State::Missing) && rig.rig.logs.Errors() == errors);

    rig.preparer.recipes.failure = ErrorCode::None;
    rig.Subsystem().PolyteGroupsChanged();
    REQUIRE(rig.Tick());
    CHECK(rig.AllAre(State::Loading) && rig.AllLinked(true));
    CHECK(rig.rig.logs.Errors() == errors && rig.rig.logs.Warnings() == 0);
}

// region은 자기 묶음과 자기 메시 Actor를 갖는다. region이 사라지면 그것만 사라진다.
TEST(Terrain_PolyteMeshesOfARegionGoWithIt) {
    PolyteRig rig;
    REQUIRE(rig.Start(PairBases));
    Array<ObjectHandle> added(TerrainAllocator());
    World& world = rig.GetWorld();
    // 주인과 공유 값이 같은 region이라 맞춤 경고가 없다.
    SendTerrain place = rig.place;
    place.enablePolyte = true;
    const ObjectHandle region = SendSpawn<TerrainRegion>(world, place, NextGroupBase, added);
    REQUIRE(rig.Fill(region, added.View()));
    REQUIRE(rig.Save() && rig.Save(region));
    REQUIRE(rig.MakeReady());
    CHECK(rig.AllAre(State::Ready, 2) && rig.AllAre(State::Ready, 1, region));
    const Array<PolyteShown> shown = rig.Meshes();
    REQUIRE(shown.Size() == 2);
    CHECK(shown[0].actor != shown[1].actor);
    const ObjectHandle kept = rig.Linked(rig.components[0]);
    const ObjectHandle gone = rig.Linked(added[0]);
    CHECK(kept != gone && !gone.IsNull());

    REQUIRE(world.DestroyActor(region));
    REQUIRE(rig.Tick(2));
    REQUIRE(world.Settle());
    CHECK(rig.AllAre(State::Ready, 1));
    PolyteShown left;
    REQUIRE(ShownOnce(rig, left));
    CHECK(left.component == kept && rig.Linked(rig.components[0]) == kept);
    CHECK(rig.rig.logs.Warnings() == 0 && rig.rig.logs.Errors() == 0);
}

// 메시 Actor는 지형의 레벨에 있고 그 레벨과 함께 사라진다.
TEST(Terrain_PolyteMeshesGoWithTheirLevel) {
    PolyteRig rig;
    REQUIRE(rig.Start(PairBases));
    World& world = rig.GetWorld();
    auto level = world.CreateLevel("Streamed");
    REQUIRE(level);
    SendTerrain other = rig.place;
    other.guidLow = 2;
    other.level = level.Value();
    Array<ObjectHandle> added(TerrainAllocator());
    const ObjectHandle terrain = rig.rig.Spawn(other, PairBases, added);
    REQUIRE(rig.Fill(terrain, added.View()));
    REQUIRE(rig.Save() && rig.Save(terrain));
    REQUIRE(rig.MakeReady());
    CHECK(rig.AllAre(State::Ready, 1, terrain));
    ObjectHandle streamed;
    for (const PolyteShown& shown : rig.Meshes()) {
        auto home = world.GetActorLevel(shown.actor);
        REQUIRE(home);
        streamed = home.Value() == level.Value() ? shown.actor : streamed;
    }

    REQUIRE(!streamed.IsNull());
    REQUIRE(world.DestroyLevel(level.Value()));
    REQUIRE(world.Settle());
    CHECK(!world.HasActor(streamed));
    REQUIRE(rig.Tick(2));
    CHECK(rig.AllAre(State::Ready, 1) && rig.Meshes().Size() == 1);
    CHECK(rig.rig.logs.Warnings() == 0 && rig.rig.logs.Errors() == 0);
}

// 지형을 옮기면 메시가 따라가고, 움직일 수 있게 바꾸면 메시도 그렇게 새로 만든다.
TEST(Terrain_PolyteMeshesMoveWithTheTerrain) {
    PolyteRig rig;
    REQUIRE(rig.Start(PairBases));
    REQUIRE(rig.Save());
    REQUIRE(rig.MakeReady());
    const ObjectHandle mesh = rig.Linked(rig.components[0]);

    const Vec3d moved(300.0, -200.0, 50.0);
    Transform transform = rig.place.root;
    transform.translation = moved;
    REQUIRE(PlaceTerrain(rig, transform));
    REQUIRE(rig.Tick());
    CHECK(rig.AllAre(State::Ready) && rig.AllLinked(true));
    PolyteShown shown;
    REQUIRE(ShownOnce(rig, shown));
    CHECK(shown.component == mesh && shown.location == moved);
    CHECK(shown.mobility == ComponentMobility::Static);
    auto seen = rig.GetWorld().With<TerrainPolyteComponent>(
        mesh,
        [](TerrainPolyteComponent& value) noexcept { return value.ActorLocationForSceneProxy(); });
    REQUIRE(seen);
    CHECK(seen.Value() == moved);

    REQUIRE(rig.OnProxy(rig.terrain, [&](TerrainProxy& proxy) noexcept {
        return rig.GetWorld().With<SceneComponent>(
            proxy.SceneRootHandle(),
            [](SceneComponent& value) noexcept { value.SetMobility(ComponentMobility::Movable); });
    }));
    rig.Subsystem().PolyteGroupsChanged();
    REQUIRE(rig.Tick());
    PolyteShown movable;
    REQUIRE(ShownOnce(rig, movable));
    CHECK(movable.component != mesh && movable.actor != shown.actor);
    CHECK(movable.mobility == ComponentMobility::Movable && movable.location == moved);
    CHECK(rig.Linked(rig.components[1]) == movable.component);
}

// 게임과 Tryout도 같은 묶음을 그린다. 매니페스트에 없는 메시는 heightmap으로 그리고, 게임은
// 지형마다 한 번 알린다.
TEST(Terrain_PolyteMeshesInGameWorlds) {
    for (const WorldKind kind : {WorldKind::Game, WorldKind::Tryout}) {
        PolyteRig rig(kind);
        REQUIRE(rig.Start(TwoGroupBases));
        REQUIRE(rig.Write(rig.terrain));
        Array<AssetId> meshes(TerrainAllocator());
        REQUIRE(rig.ListMeshes(rig.terrain, meshes) && meshes.Size() == 2);
        REQUIRE(rig.preparer.meshes.TryPushBack(meshes[0]));
        const uint32 infos = rig.rig.logs.Infos();
        REQUIRE(rig.Tick(2));
        rig.Subsystem().PolyteGroupsChanged();
        REQUIRE(rig.Tick());
        CHECK(rig.rig.logs.Infos() - infos == (kind == WorldKind::Game ? 1u : 0u));
        CHECK(rig.CountOf(State::Loading) == 1 && rig.CountOf(State::Missing) == 1);
        PolyteShown shown;
        REQUIRE(ShownOnce(rig, shown));
        CHECK(shown.asset == meshes[0]);
        CHECK(rig.Linked(rig.components[0]) == shown.component);
        CHECK(rig.Linked(rig.components[2]).IsNull());
        CHECK(rig.rig.logs.Warnings() == 0 && rig.rig.logs.Errors() == 0);
    }
}

// 새 렌더 연결에는 텍스처와 머티리얼을 다시 올린 뒤 잇는다. 연결이 없는 동안에는 아무것도 하지
// 않는다.
TEST(Terrain_PolyteMeshesSurviveANewRenderConnection) {
    PolyteRig rig;
    REQUIRE(rig.Start(PairBases));
    REQUIRE(rig.Save());
    REQUIRE(rig.MakeReady());
    const ObjectHandle mesh = rig.Linked(rig.components[0]);
    rig.rig.scene.Disconnect();
    REQUIRE(rig.Tick(2));
    CHECK(!rig.Subsystem().WantsEditorFrame());

    rig.rig.scene.Connect();
    // 렌더 장면이 연결을 붙이며 모든 component를 다시 표시한다(RenderSceneSubsystem).
    REQUIRE(OnAll(rig, [](TerrainComponent& value) noexcept {
        return value.MarkSystemStateDirty(SystemStateKind::Render);
    }));
    REQUIRE(rig.Tick(3));
    CHECK(rig.rig.scene.componentCount == rig.components.Size());
    CHECK(rig.AllAre(State::Ready) && rig.AllLinked(true));
    CHECK(rig.Linked(rig.components[0]) == mesh);
    REQUIRE(rig.GetWorld().Shutdown());
    CHECK(rig.rig.scene.unknownHandles == 0 && rig.rig.materials.LiveCount() == 0);
}

// 머티리얼이나 렌더 장면이 실패하면 heightmap으로 그리고 Warning 한 번 뒤 Tick마다 다시 한다.
TEST(Terrain_PolyteRetriesAfterAFailure) {
    for (const bool failsMaterial : {true, false}) {
        PolyteRig rig;
        REQUIRE(rig.Start(PairBases));
        REQUIRE(rig.Save());
        // component의 heightmap 머티리얼은 이미 있다.
        REQUIRE(rig.Tick());
        rig.rig.materials.failCreate = failsMaterial;
        rig.rig.scene.failPolyteMesh = !failsMaterial;
        REQUIRE(rig.Tick(3));
        CHECK(rig.AllLinked(false) && rig.CountOf(State::Ready) == 0);
        CHECK(rig.rig.logs.Warnings() == 1 && rig.rig.logs.Errors() == 0);
        CHECK(rig.Subsystem().WantsEditorFrame());

        rig.rig.materials.failCreate = false;
        rig.rig.scene.failPolyteMesh = false;
        REQUIRE(rig.Tick());
        CHECK(rig.AllAre(State::Loading) && rig.AllLinked(true));
        CHECK(rig.rig.logs.Warnings() == 1);
        REQUIRE(rig.GetWorld().Shutdown());
        CHECK(rig.preparer.recipes.held == 0 && rig.rig.materials.LiveCount() == 0);
    }
}

// 다시 해도 같은 실패는 Warning 한 번 뒤 heightmap으로 두고 입력이 바뀔 때만 다시 한다. 프레임을
// 이어 달라고 하지 않는다.
TEST(Terrain_PolyteSettlesAfterALastingFailure) {
    PolyteRig rig;
    REQUIRE(rig.Start(PairBases));
    REQUIRE(rig.Save());
    rig.rig.scene.failPolyteMesh = true;
    rig.rig.scene.polyteMeshError = ErrorCode::CapacityExceeded;
    REQUIRE(rig.Tick(2));
    CHECK(rig.AllAre(State::Missing) && rig.AllLinked(false));
    CHECK(rig.rig.logs.Warnings() == 1 && !rig.Subsystem().WantsEditorFrame());

    rig.Subsystem().PolyteGroupsChanged();
    REQUIRE(rig.Tick());
    CHECK(rig.AllAre(State::Missing) && rig.rig.logs.Warnings() == 1);

    rig.rig.scene.failPolyteMesh = false;
    rig.Subsystem().PolyteGroupsChanged();
    REQUIRE(rig.Tick());
    CHECK(rig.AllAre(State::Loading) && rig.AllLinked(true) && rig.rig.logs.Warnings() == 1);
}

// 지형 하나가 계속 실패해도 다른 지형의 메시는 끄는 대로 사라진다.
TEST(Terrain_PolyteFailureStaysInItsTerrain) {
    PolyteRig rig;
    REQUIRE(rig.Start(PairBases));
    REQUIRE(rig.Save());
    REQUIRE(rig.MakeReady());
    PolyteShown shown;
    REQUIRE(ShownOnce(rig, shown));

    SendTerrain other = rig.place;
    other.guidLow = 2;
    Array<ObjectHandle> added(TerrainAllocator());
    const ObjectHandle failing = rig.rig.Spawn(other, PairBases, added);
    REQUIRE(rig.Fill(failing, added.View()));
    REQUIRE(rig.Save(failing));
    // component의 heightmap 머티리얼은 이미 있다.
    REQUIRE(rig.Tick());
    rig.rig.materials.failCreate = true;
    REQUIRE(rig.Tick(2));
    CHECK(rig.AllAre(State::Ready, 1, rig.terrain) && rig.AllLinked(true));
    CHECK(rig.AllAre(State::Checking, 1, failing) && rig.Subsystem().WantsEditorFrame());

    REQUIRE(rig.OnProxy(rig.terrain, [](TerrainProxy& proxy) noexcept {
        proxy.enablePolyte = false;
        return proxy.ResendRenderValues();
    }));
    REQUIRE(rig.Tick());
    REQUIRE(rig.GetWorld().Settle());
    CHECK(rig.AllLinked(false) && !rig.GetWorld().HasActor(shown.actor));
    CHECK(rig.AllAre(State::Checking, 1));

    rig.rig.materials.failCreate = false;
    REQUIRE(rig.Tick());
    CHECK(rig.AllAre(State::Loading, 1, failing) && rig.rig.logs.Warnings() == 1);
}

// 메시나 지형 component가 이 시스템 모르게 사라져도 다음에 훑을 때 바로잡는다.
TEST(Terrain_PolyteForgetsGoneObjects) {
    PolyteRig rig;
    REQUIRE(rig.Start(PairBases));
    REQUIRE(rig.Save());
    REQUIRE(rig.MakeReady());
    World& world = rig.GetWorld();
    PolyteShown first;
    REQUIRE(ShownOnce(rig, first));
    REQUIRE(world.DestroyComponent(first.component));
    rig.Subsystem().PolyteGroupsChanged();
    REQUIRE(rig.Tick());
    PolyteShown second;
    REQUIRE(ShownOnce(rig, second));
    CHECK(second.component != first.component && rig.AllLinked(true));
    CHECK(rig.rig.logs.Warnings() == 0);

    // World API 밖에서 파괴된 component는 색인이 알리고 뺀다. 남은 묶음은 저장할 때까지 낡은
    // 것이다.
    REQUIRE(world.Objects().RequestDestroy(world.Access(), rig.components[1]));
    rig.Subsystem().PolyteGroupsChanged();
    REQUIRE(rig.Tick(3));
    CHECK(rig.AllAre(State::Stale) && rig.Linked(rig.components[0]).IsNull());
    CHECK(rig.rig.logs.Warnings() == 1 && !rig.Subsystem().WantsEditorFrame());
}

} // namespace rocks::test::terrain_polyte_system_tests_file
