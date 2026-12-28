// component의 칠 layer 허용 목록과 섞기 묶음의 시험이다(Docs/Design/Terrain 8.10.2절 — 에디터
// 데이터 빌드).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <Core/Text/NamePool.h>
#include <Terrain/TerrainEngineAssetIds.h>
#include <TerrainTools/World/TerrainBlendPeers.h>
#include <TerrainTools/World/TerrainLayerAllowList.h>
#include <TerrainTools/World/TerrainPaintLayerSource.h>
#include <TestSupport/Test.h>

#include "TerrainPaintWorldTestSupport.h"

namespace rocks::test::terrain_paint_world::allow_list_tests_file {

namespace {

constexpr IntVec2 LeftKey(0, 0);
constexpr IntVec2 RightKey(1, 0);

// 섞기 값을 테이블에서 답한다. 테이블에 없으면 NotFound다.
class BlendTable final : public TerrainPaintLayerSource {
public:
    Result<void> Find(const AssetId& layerInfo, TerrainPaintLayerBlend& out) noexcept override {
        for (const TerrainPaintLayerBlend& blend : blends) {
            if (blend.layerInfo == layerInfo) {
                out = blend;
                return Result<void>::Success();
            }
        }

        return Result<void>::Failure(ErrorCode::NotFound);
    }

    Span<const TerrainPaintLayerBlend> blends;
};

constexpr usize BlendLayerCount = 7;

constexpr AssetId BlendLayer(usize index) noexcept {
    return AssetId{Guid{0x7000000000000000ull + index, 5}};
}

} // namespace

TEST(Terrain_LayerAllowListChanges) {
    PaintScene scene(2, 1);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const ObjectHandle left = PartsComponent(world, scene.guid, LeftKey);
    const ObjectHandle right = PartsComponent(world, scene.guid, RightKey);
    const ObjectHandle both[] = {left, right, left};
    UndoSink sink;
    const auto change = [&](Span<const ObjectHandle> components, const AssetId& layerInfo,
                            bool isAllowed) noexcept {
        auto changed = ChangeTerrainLayerAllowList(world, scene.guid, components, layerInfo,
                                                   isAllowed, scene.base, sink);
        return changed ? static_cast<int32>(changed.Value()) : -1;
    };
    const auto allowed = [&](ObjectHandle component, const AssetId& layerInfo) noexcept {
        auto read = world.With<TerrainComponent>(component, [&](TerrainComponent& value) noexcept {
            return IsTerrainLayerAllowed(value, layerInfo);
        });
        return read && read.Value();
    };
    CHECK(!allowed(left, OpsRock));
    // 같은 component를 두 번 줘도 한 번만 바뀐다.
    CHECK(change(both, OpsRock, true) == 2);
    CHECK(change(both, OpsRock, true) == 0);
    CHECK(change(Span<const ObjectHandle>(&right, 1), OpsGrass, true) == 1);
    CHECK(allowed(left, OpsRock) && allowed(right, OpsRock) && allowed(right, OpsGrass));
    CHECK(!allowed(left, OpsGrass));
    CHECK(scene.AllowCount(RightKey) == 2);
    CHECK(sink.records.IsEmpty());

    CHECK(change(Span<const ObjectHandle>(&right, 1), OpsRock, false) == 1);
    CHECK(!allowed(right, OpsRock) && allowed(right, OpsGrass) && allowed(left, OpsRock));
    CHECK(change(Span<const ObjectHandle>(), OpsRock, false) == 0);
    // 칠한 것이 없으면 병합도 예약하지 않는다.
    CHECK(!scene.Subsystem().HasMergeRequests(scene.guid));
}

// 빼면 고른 edit layer의 칠도 사라진다. 이웃의 경계도 0이 되고 나머지는 그대로다.
TEST(Terrain_LayerAllowListRemovesPaint) {
    PaintScene scene(2, 1);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    REQUIRE(scene.Fill(scene.base, OpsRock, scene.Whole(), 200));
    REQUIRE(scene.Fill(scene.base, OpsGrass, scene.Whole(), 30));
    const ObjectHandle right[] = {PartsComponent(world, scene.guid, RightKey)};
    UndoSink sink;
    // 목록에는 없어도 칠은 지운다.
    auto changed =
        ChangeTerrainLayerAllowList(world, scene.guid, right, OpsRock, false, scene.base, sink);
    REQUIRE(changed);
    CHECK(changed.Value() == 0);
    CHECK(!scene.HasPlane(RightKey, OpsRock));
    CHECK(scene.PlaneAt(LeftKey, OpsRock, IntVec2(PartsQuads, 3)) == 0);
    CHECK(scene.PlaneAt(LeftKey, OpsRock, IntVec2(PartsQuads - 1, 3)) == 200);
    CHECK(scene.PlaneAt(RightKey, OpsGrass, IntVec2(2, 3)) == 30);
    CHECK(scene.Subsystem().HasMergeRequests(scene.guid));

    sink.Undo(world);
    CHECK(scene.PlaneAt(RightKey, OpsRock, IntVec2(2, 3)) == 200);
    CHECK(scene.PlaneAt(LeftKey, OpsRock, IntVec2(PartsQuads, 3)) == 200);
}

// 다른 edit layer가 보이는 칠 layer는 목록에서 빼도 칠할 수 있다.
TEST(Terrain_LayerAllowListShownElsewhere) {
    PaintScene scene(2, 1);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const Guid upper = scene.AddLayer(1.0f);
    REQUIRE(upper != Guid{});
    REQUIRE(scene.Fill(upper, OpsRock, scene.Whole(), 60));
    REQUIRE(scene.Fill(scene.base, OpsRock, scene.Whole(), 200));
    const ObjectHandle left[] = {PartsComponent(world, scene.guid, LeftKey)};
    TerrainDiscardChangeSink sink;
    REQUIRE(ChangeTerrainLayerAllowList(world, scene.guid, left, OpsRock, true, scene.base, sink));
    REQUIRE(ChangeTerrainLayerAllowList(world, scene.guid, left, OpsRock, false, scene.base, sink));
    REQUIRE(scene.MergeWeights());
    CHECK(scene.AllowCount(LeftKey) == 0);
    CHECK(!scene.HasPlane(LeftKey, OpsRock));
    auto allowed = world.With<TerrainComponent>(left[0], [](TerrainComponent& value) noexcept {
        return IsTerrainLayerAllowed(value, OpsRock);
    });
    CHECK(allowed && allowed.Value());
}

TEST(Terrain_LayerAllowListRefusals) {
    PaintScene scene(2, 1);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const ObjectHandle component[] = {PartsComponent(world, scene.guid, LeftKey)};
    const ObjectHandle stranger[] = {scene.owner};
    TerrainDiscardChangeSink sink;
    const auto failed = [&](const Guid& terrain, Span<const ObjectHandle> components,
                            const AssetId& layerInfo, bool isAllowed, const Guid& layer,
                            ErrorCode expected) noexcept {
        auto changed = ChangeTerrainLayerAllowList(world, terrain, components, layerInfo, isAllowed,
                                                   layer, sink);
        return !changed && changed.Error() == expected && scene.AllowCount(LeftKey) == 0;
    };
    CHECK(failed(scene.guid, component, AssetId{}, true, Guid{}, ErrorCode::InvalidArgument));
    CHECK(failed(scene.guid, stranger, OpsRock, true, Guid{}, ErrorCode::InvalidArgument));
    CHECK(failed(Guid{3, 4}, component, OpsRock, true, Guid{}, ErrorCode::NotFound));
    CHECK(failed(scene.guid, component, OpsRock, false, Guid{3, 4}, ErrorCode::NotFound));
    REQUIRE(SetTerrainEditLayerLocked(world, scene.owner, scene.base, true));
    CHECK(failed(scene.guid, component, OpsRock, false, scene.base, ErrorCode::PermissionDenied));
}

// 묶음은 섞기 방식과 이름이 모두 같은 layer다.
TEST(Terrain_BlendPeers) {
    TerrainTestLogs logs;
    TerrainTestWorld fixture{WorldKind::Editor, true, true};
    REQUIRE(fixture.Ready());
    const char* const names[BlendLayerCount] = {"A", "B", "C", "D", "E", "F", "G"};
    TerrainCreateTargetLayer layers[BlendLayerCount];
    for (usize index = 0; index < BlendLayerCount; ++index) {
        layers[index].name = fixture.Intern(names[index]);
        layers[index].layerInfo = BlendLayer(index);
    }

    TerrainCreateParams params = PartsParams(1, 1);
    params.targetLayers = Span<const TerrainCreateTargetLayer>(layers);
    const Guid guid = PartsCreate(*fixture.world, params, Span<const uint16>());
    REQUIRE(guid != Guid{});
    const TerrainInfo* info = PartsInfo(*fixture.world, guid);
    REQUIRE(info != nullptr);

    const Name rocks = fixture.Intern("Rocks");
    // 6번은 테이블에 없다.
    TerrainPaintLayerBlend blends[BlendLayerCount - 1];
    for (usize index = 0; index < BlendLayerCount - 1; ++index) {
        blends[index].layerInfo = BlendLayer(index);
        blends[index].layerName = layers[index].name;
    }

    blends[0].blendMethod = TerrainLayerBlendMethod::FinalWeightBlending;
    blends[1].blendMethod = TerrainLayerBlendMethod::PremultipliedAlphaBlending;
    blends[2].blendMethod = TerrainLayerBlendMethod::PremultipliedAlphaBlending;
    blends[2].blendGroup = rocks;
    blends[3].blendMethod = TerrainLayerBlendMethod::FinalWeightBlending;
    blends[4].blendMethod = TerrainLayerBlendMethod::PremultipliedAlphaBlending;
    blends[4].blendGroup = rocks;
    BlendTable table;
    table.blends = Span<const TerrainPaintLayerBlend>(blends);

    const auto peerIs = [&](usize chosen, int32 expected) noexcept {
        Array<AssetId> peers(TerrainAllocator());
        if (!CollectTerrainBlendPeers(*info, table, BlendLayer(chosen), peers)) {
            return false;
        }

        return expected < 0
                   ? peers.IsEmpty()
                   : peers.Size() == 1 && peers[0] == BlendLayer(static_cast<usize>(expected));
    };
    CHECK(peerIs(0, 3));
    CHECK(peerIs(3, 0));
    CHECK(peerIs(1, -1));
    CHECK(peerIs(2, 4));
    CHECK(peerIs(5, -1)); // None
    CHECK(peerIs(6, -1)); // 읽지 못한 layer
    blends[3].hole = true;
    CHECK(peerIs(0, -1));
    CHECK(peerIs(3, -1));
}

} // namespace rocks::test::terrain_paint_world::allow_list_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
