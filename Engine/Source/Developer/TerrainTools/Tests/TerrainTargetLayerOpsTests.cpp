// 칠 layer 목록 조작의 시험이다(Docs/Design/Terrain 8.10.4절 — 에디터 데이터 빌드): 이름 규칙,
// 더하기, 지우기와 layer info 바꾸기가 모든 edit layer에 미침, 빼기 표시와 허용 목록, 평면을
// 합치기, 이름 바꾸기, 채우기, 되돌리기.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <Terrain/EditLayers/TerrainEditLayer.h>
#include <Terrain/TerrainEngineAssetIds.h>
#include <TerrainTools/World/TerrainLayerAllowList.h>
#include <TerrainTools/World/TerrainTargetLayerOps.h>
#include <TestSupport/Test.h>

#include "TerrainPaintWorldTestSupport.h"

namespace rocks::test::terrain_paint_world::target_layer_ops_tests_file {

namespace {

constexpr IntVec2 LeftKey(0, 0);
constexpr IntVec2 RightKey(1, 0);
// 왼쪽 component만 쓰는 정점이다.
constexpr TerrainVertexRect LeftOnly{IntVec2(0, 0), IntVec2(PartsQuads - 1, PartsQuads)};
// 병합의 섞기 테이블(OpsPaintTable)이 아는 layer info라 이것으로 칠하고 병합할 수 있다.
constexpr AssetId NewInfo = OpsSand;
constexpr AssetId OtherInfo{Guid{0x55, 0x66}};

// 목록의 이름과 layer info를 순서대로 읽는다.
bool ReadList(PaintScene& scene, Array<TerrainCreateTargetLayer>& out) noexcept {
    out.Clear();
    return scene.GetWorld()
        .With<TerrainProxy>(
            scene.owner,
            [&](TerrainProxy& proxy) noexcept {
                proxy.targetLayers.ForEach(
                    [&](const Name& name, const TerrainTargetLayerSettings& settings) noexcept {
                        CHECK(out.TryPushBack({name, settings.layerInfo.asset}));
                    });
            })
        .IsOk();
}

// 목록이 expected와 같고 지형 색인의 목록도 같은지다.
bool ListIs(PaintScene& scene, Span<const TerrainCreateTargetLayer> expected) noexcept {
    Array<TerrainCreateTargetLayer> list(TerrainAllocator());
    const TerrainInfo* info = PartsInfo(scene.GetWorld(), scene.guid);
    if (!ReadList(scene, list) || list.Size() != expected.Size() || info == nullptr) {
        return false;
    }

    for (usize index = 0; index < expected.Size(); ++index) {
        const TerrainCreateTargetLayer& wanted = expected[index];
        const TerrainInfoLayer* indexed = info->FindLayer(wanted.name);
        if (list[index].name != wanted.name || list[index].layerInfo != wanted.layerInfo ||
            indexed == nullptr || indexed->layerInfo != wanted.layerInfo) {
            return false;
        }
    }

    return true;
}

// 칸 key의 component가 layer에 가진 평면의 값이다. 평면이 없으면 −1이다.
int32 LayerPlaneAt(PaintScene& scene, IntVec2 key, const Guid& layer,
                   const AssetId& layerInfo) noexcept {
    const Guid kept = scene.base;
    scene.base = layer;
    const int32 value = scene.PlaneAt(key, layerInfo, IntVec2(1, 1));
    scene.base = kept;
    return value;
}

bool IsSubtractive(PaintScene& scene, const AssetId& layerInfo, usize editLayer = 0) noexcept {
    bool isFound = false;
    auto read = scene.GetWorld().With<Terrain>(
        scene.owner, [&](Terrain& value) noexcept { return value.editLayers[editLayer]; });
    CHECK(read);
    CHECK(read &&
          scene.GetWorld()
              .With<TerrainEditLayer>(read.Value(),
                                      [&](TerrainEditLayer& layer) noexcept {
                                          for (const SoftObjectRef<TerrainLayerInfo>& entry :
                                               layer.subtractiveLayers) {
                                              isFound = isFound || entry.asset == layerInfo;
                                          }
                                      })
              .IsOk());
    return isFound;
}

// 평면 기록을 accepted개까지만 받는 sink다.
class FailingPlaneSink final : public TerrainChangeSink {
public:
    explicit FailingPlaneSink(uint32 accepted) noexcept : accepted_(accepted) {
    }

    Result<void> RecordChange(const TerrainChangeRecord& change) noexcept override {
        (void)change;
        return Result<void>::Success();
    }

    Result<void> RecordLayerEntry(const TerrainLayerEntryRecord& entry) noexcept override {
        (void)entry;
        return Result<void>::Success();
    }

    Result<void> RecordWeightPlane(const TerrainWeightPlaneRecord& record) noexcept override {
        (void)record;
        return used_++ < accepted_ ? Result<void>::Success()
                                   : Result<void>::Failure(ErrorCode::OutOfMemory);
    }

private:
    uint32 accepted_ = 0;
    uint32 used_ = 0;
};

template <typename T>
bool Refused(const Result<T>& result, ErrorCode expected) noexcept {
    return !result && result.Error() == expected;
}

} // namespace

TEST(Terrain_TargetLayerNames) {
    PaintScene scene(1, 1);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const Name grass = scene.fixture.Intern("Grass");
    const auto refusal = [&](StringView text, Name current) noexcept {
        auto checked = CheckTerrainTargetLayerName(world, scene.owner, text, current);
        CHECK(checked);
        return checked ? checked.Value() : TerrainTargetLayerRefusal::LayerInfoInUse;
    };
    CHECK(refusal("NeverUsedBefore", Name{}) == TerrainTargetLayerRefusal::None);
    CHECK(refusal("", Name{}) == TerrainTargetLayerRefusal::EmptyName);
    CHECK(refusal("hole", Name{}) == TerrainTargetLayerRefusal::ReservedName);
    CHECK(refusal("grass", Name{}) == TerrainTargetLayerRefusal::NameExists);
    CHECK(refusal("GRASS", grass) == TerrainTargetLayerRefusal::None);
    CHECK(refusal("Rock", grass) == TerrainTargetLayerRefusal::NameExists);

    // 수는 목록의 개수부터고 이미 있는 이름은 건너뛴다.
    auto made = MakeTerrainTargetLayerName(world, scene.owner);
    REQUIRE(made);
    CHECK(made.Value() == scene.fixture.Intern("Layer_2"));
    const TerrainCreateTargetLayer added[] = {{scene.fixture.Intern("Layer_3"), AssetId{}}};
    REQUIRE(AddTerrainTargetLayers(world, scene.owner, added));
    made = MakeTerrainTargetLayerName(world, scene.owner);
    REQUIRE(made);
    CHECK(made.Value() == scene.fixture.Intern("Layer_4"));
}

TEST(Terrain_TargetLayerAdd) {
    PaintScene scene(1, 1);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const Name grass = scene.fixture.Intern("Grass");
    const Name rock = scene.fixture.Intern("Rock");
    const Name snow = scene.fixture.Intern("Snow");
    const Name sand = scene.fixture.Intern("Sand");
    const TerrainCreateTargetLayer added[] = {{snow, AssetId{}}, {sand, OpsSand}};
    REQUIRE(AddTerrainTargetLayers(world, scene.owner, added));
    const TerrainCreateTargetLayer all[] = {
        {grass, OpsGrass}, {rock, OpsRock}, {snow, AssetId{}}, {sand, OpsSand}};
    CHECK(ListIs(scene, all));
    REQUIRE(AddTerrainTargetLayers(world, scene.owner, Span<const TerrainCreateTargetLayer>()));

    // 거부는 아무것도 바꾸지 않는다. 앞의 것이 되는 이름이어도 그렇다.
    const Name moss = scene.fixture.Intern("Moss");
    const Name hole = scene.fixture.Intern("Hole");
    const TerrainCreateTargetLayer refused[][2] = {
        {{moss, AssetId{}}, {Name{}, AssetId{}}}, {{moss, AssetId{}}, {hole, AssetId{}}},
        {{moss, AssetId{}}, {grass, AssetId{}}},  {{moss, AssetId{}}, {moss, AssetId{}}},
        {{moss, OtherInfo}, {hole, OtherInfo}},   {{moss, AssetId{}}, {snow, OtherInfo}},
        {{moss, EngineTerrainHoleLayerId}, {}},   {{moss, OpsSand}, {}},
    };
    uint32 warnings = scene.logs.ToolWarnings();
    for (const auto& layers : refused) {
        CHECK(Refused(AddTerrainTargetLayers(world, scene.owner, layers),
                      ErrorCode::InvalidArgument));
        CHECK(scene.logs.ToolWarnings() == ++warnings);
        CHECK(ListIs(scene, all));
    }
}

// 모든 edit layer에서 칠과 표시가 없어진다. 잠근 layer도 그렇다. 다른 칠 layer는 그대로다.
TEST(Terrain_TargetLayerRemove) {
    PaintScene scene(2, 1);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const Guid top = scene.AddLayer(1.0f);
    REQUIRE(top != Guid{});
    REQUIRE(scene.Fill(scene.base, OpsRock, scene.Whole(), 100));
    REQUIRE(scene.Fill(scene.base, OpsGrass, scene.Whole(), 50));
    // 두 component가 함께 쓰는 정점 줄(x = 7)은 뺀다. 넣으면 오른쪽에도 평면이 생긴다.
    REQUIRE(scene.Fill(top, OpsRock, LeftOnly, 200));
    REQUIRE(SetTerrainEditLayerSubtractive(world, scene.owner, scene.base, OpsRock, true));
    REQUIRE(SetTerrainEditLayerLocked(world, scene.owner, top, true));
    const ObjectHandle left[] = {PartsComponent(world, scene.guid, LeftKey)};
    TerrainDiscardChangeSink discard;
    REQUIRE(ChangeTerrainLayerAllowList(world, scene.guid, left, OpsRock, true, Guid{}, discard));
    REQUIRE(scene.AllowCount(LeftKey) == 1);

    const Name grass = scene.fixture.Intern("Grass");
    const Name rock = scene.fixture.Intern("Rock");
    UndoSink sink;
    REQUIRE(RemoveTerrainTargetLayer(world, scene.owner, rock, sink));
    const TerrainCreateTargetLayer kept[] = {{grass, OpsGrass}};
    CHECK(ListIs(scene, kept));
    for (const IntVec2 key : {LeftKey, RightKey}) {
        CHECK(LayerPlaneAt(scene, key, scene.base, OpsRock) == -1);
        CHECK(LayerPlaneAt(scene, key, top, OpsRock) == -1);
        CHECK(LayerPlaneAt(scene, key, scene.base, OpsGrass) == 50);
    }

    CHECK(!IsSubtractive(scene, OpsRock));
    CHECK(scene.AllowCount(LeftKey) == 0);
    REQUIRE(scene.MergeWeights());
    CHECK(scene.MergedWeight(OpsRock, 1, 1) == 0);

    // 평면은 있던 자리로 돌아온다.
    sink.Undo(world);
    CHECK(LayerPlaneAt(scene, LeftKey, scene.base, OpsRock) == 100);
    CHECK(LayerPlaneAt(scene, LeftKey, top, OpsRock) == 200);
    CHECK(LayerPlaneAt(scene, RightKey, top, OpsRock) == -1);

    CHECK(Refused(RemoveTerrainTargetLayer(world, scene.owner, rock, sink), ErrorCode::NotFound));
}

// 새 layer info로 평면과 표시를 옮긴다. 기록은 값을 담지 않는다.
TEST(Terrain_TargetLayerInfoMovesPaint) {
    PaintScene scene(2, 1);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const Name grass = scene.fixture.Intern("Grass");
    const Name rock = scene.fixture.Intern("Rock");
    REQUIRE(scene.Fill(scene.base, OpsRock, scene.Whole(), 100));
    REQUIRE(SetTerrainEditLayerSubtractive(world, scene.owner, scene.base, OpsRock, true));
    const ObjectHandle left[] = {PartsComponent(world, scene.guid, LeftKey)};
    TerrainDiscardChangeSink discard;
    REQUIRE(ChangeTerrainLayerAllowList(world, scene.guid, left, OpsRock, true, Guid{}, discard));

    UndoSink sink;
    auto changed = SetTerrainTargetLayerInfo(world, scene.owner, rock, NewInfo, sink);
    REQUIRE(changed);
    CHECK(changed.Value());
    const TerrainCreateTargetLayer moved[] = {{grass, OpsGrass}, {rock, NewInfo}};
    CHECK(ListIs(scene, moved));
    CHECK(LayerPlaneAt(scene, LeftKey, scene.base, OpsRock) == -1);
    CHECK(LayerPlaneAt(scene, RightKey, scene.base, NewInfo) == 100);
    CHECK(IsSubtractive(scene, NewInfo) && !IsSubtractive(scene, OpsRock));
    CHECK(scene.AllowCount(LeftKey) == 1);
    auto allowed = world.With<TerrainComponent>(left[0], [](TerrainComponent& value) noexcept {
        return value.layerAllowList[0].asset == NewInfo;
    });
    CHECK(allowed && allowed.Value());
    REQUIRE(sink.records.Size() == 2);
    CHECK(sink.records[0].isPlane && sink.records[0].removed.weights.IsEmpty());
    sink.Undo(world);
    CHECK(LayerPlaneAt(scene, RightKey, scene.base, OpsRock) == 100);
    CHECK(LayerPlaneAt(scene, RightKey, scene.base, NewInfo) == -1);

    // 같은 값은 아무것도 하지 않는다.
    changed = SetTerrainTargetLayerInfo(world, scene.owner, rock, NewInfo, sink);
    REQUIRE(changed);
    CHECK(!changed.Value() && sink.records.IsEmpty());
}

// 옮길 자리에 평면이 있으면 더해서 255에서 자른다. 되돌리면 두 평면이 모두 앞의 값이다.
TEST(Terrain_TargetLayerInfoAddsToExisting) {
    PaintScene scene(2, 1);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const Name rock = scene.fixture.Intern("Rock");
    REQUIRE(scene.Fill(scene.base, OpsRock, scene.Whole(), 100));
    REQUIRE(scene.Fill(scene.base, NewInfo, scene.Cell(LeftKey), 90));
    REQUIRE(scene.Fill(scene.base, NewInfo, {IntVec2(1, 1), IntVec2(1, 1)}, 200));
    UndoSink sink;
    REQUIRE(SetTerrainTargetLayerInfo(world, scene.owner, rock, NewInfo, sink));
    CHECK(scene.PlaneAt(LeftKey, NewInfo, IntVec2(1, 1)) == 255);
    CHECK(scene.PlaneAt(LeftKey, NewInfo, IntVec2(2, 2)) == 190);
    CHECK(!scene.HasPlane(LeftKey, OpsRock) && !scene.HasPlane(RightKey, OpsRock));
    CHECK(scene.PlaneAt(RightKey, NewInfo, IntVec2(3, 3)) == 100);
    sink.Undo(world);
    CHECK(scene.PlaneAt(LeftKey, NewInfo, IntVec2(1, 1)) == 200);
    CHECK(scene.PlaneAt(LeftKey, NewInfo, IntVec2(2, 2)) == 90);
    CHECK(scene.PlaneAt(LeftKey, OpsRock, IntVec2(1, 1)) == 100);
    CHECK(scene.PlaneAt(RightKey, OpsRock, IntVec2(3, 3)) == 100);
}

// 빼기 표시는 옮긴 칠을 따른다. 새 layer info에 남아 있던 표시가 더하기 칠을 빼기로 바꾸지 않는다.
TEST(Terrain_TargetLayerInfoSubtractive) {
    struct Case {
        bool hasTo;
        bool isFrom;
        bool isTo;
        bool expected;
    };

    for (const Case& test : {Case{false, false, true, false}, Case{false, true, false, true},
                             Case{true, false, true, true}, Case{true, true, false, true},
                             Case{true, false, false, false}}) {
        PaintScene scene(1, 1);
        REQUIRE(scene.ready);
        World& world = scene.GetWorld();
        REQUIRE(scene.Fill(scene.base, OpsRock, scene.Whole(), 30));
        if (test.hasTo) {
            REQUIRE(scene.Fill(scene.base, NewInfo, scene.Whole(), 40));
        }

        REQUIRE(
            SetTerrainEditLayerSubtractive(world, scene.owner, scene.base, OpsRock, test.isFrom));
        REQUIRE(SetTerrainEditLayerSubtractive(world, scene.owner, scene.base, NewInfo, test.isTo));
        TerrainDiscardChangeSink sink;
        REQUIRE(SetTerrainTargetLayerInfo(world, scene.owner, scene.fixture.Intern("Rock"), NewInfo,
                                          sink));
        CHECK(IsSubtractive(scene, NewInfo) == test.expected);
        CHECK(!IsSubtractive(scene, OpsRock));
        CHECK(scene.PlaneAt(LeftKey, NewInfo, IntVec2(1, 1)) == (test.hasTo ? 70 : 30));
    }
}

// 모든 edit layer에 미친다. 잠근 layer도 그렇다. 허용 목록에 이미 새 layer info가 있으면 하나만
// 남는다.
TEST(Terrain_TargetLayerInfoAllEditLayers) {
    PaintScene scene(2, 1);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const Name rock = scene.fixture.Intern("Rock");
    const Guid top = scene.AddLayer(1.0f);
    REQUIRE(top != Guid{});
    REQUIRE(scene.Fill(scene.base, OpsRock, scene.Whole(), 100));
    REQUIRE(scene.Fill(top, OpsRock, LeftOnly, 200));
    REQUIRE(SetTerrainEditLayerLocked(world, scene.owner, top, true));
    REQUIRE(SetTerrainEditLayerSubtractive(world, scene.owner, scene.base, OpsRock, true));
    const ObjectHandle left[] = {PartsComponent(world, scene.guid, LeftKey)};
    TerrainDiscardChangeSink discard;
    for (const AssetId& info : {OpsRock, NewInfo}) {
        REQUIRE(ChangeTerrainLayerAllowList(world, scene.guid, left, info, true, Guid{}, discard));
    }

    REQUIRE(scene.AllowCount(LeftKey) == 2);
    UndoSink sink;
    REQUIRE(SetTerrainTargetLayerInfo(world, scene.owner, rock, NewInfo, sink));
    CHECK(LayerPlaneAt(scene, LeftKey, top, NewInfo) == 200);
    CHECK(LayerPlaneAt(scene, LeftKey, top, OpsRock) == -1);
    CHECK(LayerPlaneAt(scene, RightKey, top, NewInfo) == -1);
    CHECK(LayerPlaneAt(scene, RightKey, scene.base, NewInfo) == 100);
    CHECK(IsSubtractive(scene, NewInfo) && !IsSubtractive(scene, NewInfo, 1));
    CHECK(scene.AllowCount(LeftKey) == 1);
    CHECK(sink.records.Size() == 3);
    sink.Undo(world);
    CHECK(LayerPlaneAt(scene, LeftKey, top, OpsRock) == 200);
    CHECK(LayerPlaneAt(scene, RightKey, scene.base, OpsRock) == 100);
    CHECK(LayerPlaneAt(scene, LeftKey, top, NewInfo) == -1);
}

// 두 칠 layer가 한 layer info를 함께 쓰던 지형이면 하나를 지우거나 바꿔도 칠이 남는다.
TEST(Terrain_TargetLayerSharedInfoKeepsPaint) {
    PaintScene scene(1, 1);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const Name rock = scene.fixture.Intern("Rock");
    const Name twin = scene.fixture.Intern("Twin");
    REQUIRE(scene.Fill(scene.base, OpsRock, scene.Whole(), 100));
    const auto share = [&]() noexcept {
        return world.With<TerrainProxy>(scene.owner, [&](TerrainProxy& proxy) noexcept {
            TerrainTargetLayerSettings settings(proxy.targetLayers.GetAllocator());
            return settings.layerInfo.TryAssign(OpsRock, StringView()).IsOk() &&
                   proxy.targetLayers.Insert(twin, Move(settings)).IsOk();
        });
    };
    auto shared = share();
    REQUIRE(shared && shared.Value());
    TerrainDiscardChangeSink sink;
    REQUIRE(RemoveTerrainTargetLayer(world, scene.owner, twin, sink));
    CHECK(scene.PlaneAt(LeftKey, OpsRock, IntVec2(1, 1)) == 100);
    shared = share();
    REQUIRE(shared && shared.Value());
    REQUIRE(SetTerrainTargetLayerInfo(world, scene.owner, rock, NewInfo, sink));
    CHECK(scene.PlaneAt(LeftKey, OpsRock, IntVec2(1, 1)) == 100);
    CHECK(!scene.HasPlane(LeftKey, NewInfo));
}

// sink가 중간에 실패하면 weight를 하나도 바꾸지 않는다. 평면 기록을 받지 않는 sink도 그렇다.
TEST(Terrain_TargetLayerSinkFails) {
    PaintScene scene(2, 1);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const Name rock = scene.fixture.Intern("Rock");
    REQUIRE(scene.Fill(scene.base, OpsRock, scene.Whole(), 100));
    for (uint32 accepted = 0; accepted < 2; ++accepted) {
        FailingPlaneSink sink(accepted);
        CHECK(Refused(SetTerrainTargetLayerInfo(world, scene.owner, rock, NewInfo, sink),
                      ErrorCode::OutOfMemory));
        CHECK(Refused(RemoveTerrainTargetLayer(world, scene.owner, rock, sink),
                      ErrorCode::OutOfMemory));
        for (const IntVec2 key : {LeftKey, RightKey}) {
            CHECK(scene.PlaneAt(key, OpsRock, IntVec2(1, 1)) == 100);
            CHECK(!scene.HasPlane(key, NewInfo));
        }
    }

    const TerrainCreateTargetLayer kept[] = {{scene.fixture.Intern("Grass"), OpsGrass},
                                             {rock, OpsRock}};
    CHECK(ListIs(scene, kept));
}

// null이면 칠을 지운다. 비어 있던 칸을 채우면 남아 있던 칠이 이어진다.
TEST(Terrain_TargetLayerInfoNullAndRefusals) {
    PaintScene scene(1, 1);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const Name grass = scene.fixture.Intern("Grass");
    const Name rock = scene.fixture.Intern("Rock");
    REQUIRE(scene.Fill(scene.base, OpsRock, scene.Whole(), 100));
    TerrainDiscardChangeSink sink;
    const uint32 warnings = scene.logs.ToolWarnings();
    CHECK(Refused(SetTerrainTargetLayerInfo(world, scene.owner, rock, OpsGrass, sink),
                  ErrorCode::InvalidArgument));
    CHECK(
        Refused(SetTerrainTargetLayerInfo(world, scene.owner, rock, EngineTerrainHoleLayerId, sink),
                ErrorCode::InvalidArgument));
    CHECK(scene.logs.ToolWarnings() == warnings + 2);
    CHECK(Refused(
        SetTerrainTargetLayerInfo(world, scene.owner, scene.fixture.Intern("None1"), NewInfo, sink),
        ErrorCode::NotFound));
    CHECK(scene.HasPlane(LeftKey, OpsRock));

    // 묻기만 하는 쪽도 같은 까닭이다. 로그는 남기지 않는다.
    const auto refusal = [&](Name name, const AssetId& layerInfo) noexcept {
        auto checked = CheckTerrainTargetLayerInfo(world, scene.owner, name, layerInfo);
        CHECK(checked);
        return checked ? checked.Value() : TerrainTargetLayerRefusal::EmptyName;
    };
    CHECK(refusal(rock, OpsGrass) == TerrainTargetLayerRefusal::LayerInfoInUse);
    CHECK(refusal(rock, EngineTerrainHoleLayerId) == TerrainTargetLayerRefusal::ReservedLayerInfo);
    CHECK(refusal(rock, OpsRock) == TerrainTargetLayerRefusal::None);
    CHECK(refusal(rock, NewInfo) == TerrainTargetLayerRefusal::None);
    CHECK(refusal(rock, AssetId{}) == TerrainTargetLayerRefusal::None);
    CHECK(CheckTerrainTargetLayerInfo(world, scene.owner, scene.fixture.Intern("None1"), NewInfo)
              .Error() == ErrorCode::NotFound);
    CHECK(scene.logs.ToolWarnings() == warnings + 2);

    REQUIRE(SetTerrainTargetLayerInfo(world, scene.owner, rock, AssetId{}, sink));
    const TerrainCreateTargetLayer empty[] = {{grass, OpsGrass}, {rock, AssetId{}}};
    CHECK(ListIs(scene, empty));
    CHECK(!scene.HasPlane(LeftKey, OpsRock));

    REQUIRE(scene.Fill(scene.base, NewInfo, scene.Whole(), 70));
    REQUIRE(SetTerrainTargetLayerInfo(world, scene.owner, rock, NewInfo, sink));
    const TerrainCreateTargetLayer filled[] = {{grass, OpsGrass}, {rock, NewInfo}};
    CHECK(ListIs(scene, filled));
    CHECK(scene.PlaneAt(LeftKey, NewInfo, IntVec2(1, 1)) == 70);
}

// 이름만 바뀌고 자리는 그대로다. layer info는 떨어지고 칠은 남는다.
TEST(Terrain_TargetLayerRename) {
    PaintScene scene(1, 1);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const Name grass = scene.fixture.Intern("Grass");
    const Name rock = scene.fixture.Intern("Rock");
    const Name moss = scene.fixture.Intern("Moss");
    REQUIRE(scene.Fill(scene.base, OpsGrass, scene.Whole(), 100));
    auto renamed = RenameTerrainTargetLayer(world, scene.owner, grass, moss);
    REQUIRE(renamed);
    CHECK(renamed.Value());
    const TerrainCreateTargetLayer after[] = {{moss, AssetId{}}, {rock, OpsRock}};
    CHECK(ListIs(scene, after));
    CHECK(PartsInfo(world, scene.guid)->FindLayer(grass) == nullptr);
    CHECK(scene.PlaneAt(LeftKey, OpsGrass, IntVec2(1, 1)) == 100);

    // 떼어 낸 layer info를 다시 고르면 칠이 이어진다.
    TerrainDiscardChangeSink sink;
    REQUIRE(SetTerrainTargetLayerInfo(world, scene.owner, moss, OpsGrass, sink));
    CHECK(scene.PlaneAt(LeftKey, OpsGrass, IntVec2(1, 1)) == 100);
    REQUIRE(RenameTerrainTargetLayer(world, scene.owner, moss, grass));
    REQUIRE(RenameTerrainTargetLayer(world, scene.owner, grass, moss));

    // 대소문자만 다른 이름은 같은 이름이라 layer info를 떼지 않는다.
    renamed = RenameTerrainTargetLayer(world, scene.owner, rock, scene.fixture.Intern("ROCK"));
    REQUIRE(renamed);
    CHECK(!renamed.Value());
    CHECK(ListIs(scene, after));
    for (const Name name : {Name{}, rock, scene.fixture.Intern("Hole")}) {
        CHECK(Refused(RenameTerrainTargetLayer(world, scene.owner, moss, name),
                      ErrorCode::InvalidArgument));
    }

    CHECK(Refused(RenameTerrainTargetLayer(world, scene.owner, grass, moss), ErrorCode::NotFound));
    CHECK(ListIs(scene, after));
}

// 보이는 차례는 지형에 남고, 이름 바꾸기와 지우기를 따라간다. 목록의 차례는 그대로다.
TEST(Terrain_TargetLayerOrdering) {
    PaintScene scene(1, 1);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const Name grass = scene.fixture.Intern("Grass");
    const Name rock = scene.fixture.Intern("Rock");
    const Name moss = scene.fixture.Intern("Moss");
    TerrainTargetLayerOrdering ordering;
    REQUIRE(ReadTerrainTargetLayerOrdering(world, scene.owner, ordering));
    CHECK(ordering.order == TerrainTargetLayerOrder::Default && !ordering.isDescending);
    CHECK(ordering.names.IsEmpty());

    ordering.order = TerrainTargetLayerOrder::Custom;
    ordering.isDescending = true;
    REQUIRE(ordering.names.TryPushBack(rock) && ordering.names.TryPushBack(grass));
    auto changed = SetTerrainTargetLayerOrdering(world, scene.owner, ordering);
    REQUIRE(changed);
    CHECK(changed.Value());
    changed = SetTerrainTargetLayerOrdering(world, scene.owner, ordering);
    REQUIRE(changed);
    CHECK(!changed.Value());

    TerrainTargetLayerOrdering read;
    REQUIRE(RenameTerrainTargetLayer(world, scene.owner, rock, moss));
    REQUIRE(ReadTerrainTargetLayerOrdering(world, scene.owner, read));
    CHECK(read.order == TerrainTargetLayerOrder::Custom && read.isDescending);
    REQUIRE(read.names.Size() == 2);
    CHECK(read.names[0] == moss && read.names[1] == grass);

    TerrainDiscardChangeSink sink;
    REQUIRE(RemoveTerrainTargetLayer(world, scene.owner, moss, sink));
    REQUIRE(ReadTerrainTargetLayerOrdering(world, scene.owner, read));
    REQUIRE(read.names.Size() == 1);
    CHECK(read.names[0] == grass);
    const TerrainCreateTargetLayer left[] = {{grass, OpsGrass}};
    CHECK(ListIs(scene, left));
    CHECK(!ReadTerrainTargetLayerOrdering(world, ObjectHandle{}, read));
}

// 고른 edit layer에서만 255다. 이미 가득 찬 component는 기록하지 않는다.
TEST(Terrain_FillPaintLayer) {
    PaintScene scene(2, 1);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const Guid top = scene.AddLayer(1.0f);
    REQUIRE(top != Guid{});
    REQUIRE(scene.Fill(top, OpsRock, LeftOnly, 40));
    REQUIRE(scene.Fill(top, OpsGrass, scene.Whole(), 60));
    UndoSink sink;
    auto filled = FillTerrainEditLayerPaintLayer(world, scene.owner, top, OpsRock, sink);
    REQUIRE(filled);
    CHECK(filled.Value() && sink.records.Size() == 2);
    CHECK(LayerPlaneAt(scene, LeftKey, top, OpsRock) == 255);
    CHECK(LayerPlaneAt(scene, RightKey, top, OpsRock) == 255);
    CHECK(LayerPlaneAt(scene, LeftKey, top, OpsGrass) == 60);
    CHECK(!scene.HasPlane(LeftKey, OpsRock));
    REQUIRE(scene.MergeWeights());

    UndoSink again;
    filled = FillTerrainEditLayerPaintLayer(world, scene.owner, top, OpsRock, again);
    REQUIRE(filled);
    CHECK(!filled.Value() && again.records.IsEmpty());
    sink.Undo(world);
    CHECK(LayerPlaneAt(scene, LeftKey, top, OpsRock) == 40);
    CHECK(LayerPlaneAt(scene, RightKey, top, OpsRock) == -1);

    // 거부는 비우기와 같다.
    CHECK(Refused(FillTerrainEditLayerPaintLayer(world, scene.owner, top, AssetId{}, again),
                  ErrorCode::InvalidArgument));
    REQUIRE(SetTerrainEditLayerLocked(world, scene.owner, top, true));
    CHECK(Refused(FillTerrainEditLayerPaintLayer(world, scene.owner, top, OpsRock, again),
                  ErrorCode::InvalidArgument));
    CHECK(again.records.IsEmpty() && LayerPlaneAt(scene, LeftKey, top, OpsRock) == 40);
}

} // namespace rocks::test::terrain_paint_world::target_layer_ops_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
