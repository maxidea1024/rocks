// 지형 에디터 sink 구조 함수 SpawnActor·DestroyActor 시험이다(Docs/Design/Terrain 5.7절 TN2d4d —
// 에디터 데이터 빌드): 새 지형 만들기의 생성 단계 기록과 undo·redo 되풀이(같은 handle·색인 등록·
// 병합 높이), 처리기 없이 만든 지형(낡은 병합 결과)의 redo 뒤 다시 병합, 지형 아닌 Actor 되살림은
// 예약 없음, 만든 뒤 쓰기는 새 단계, 준비 실패는 기록 없음, 등록 확인 실패의 기록 파괴와 Cancel,
// 기록 파괴와 그 undo·Cancel의 다시 병합.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <EditorBackend/Transactions/TransactionScope.h>
#include <EditorBackend/WorldEditing/StructuralEdits.h>
#include <Terrain/World/TerrainInfo.h>
#include <TerrainEditor/TerrainEditorMerge.h>
#include <TerrainTools/Edit/TerrainSpawnPrepare.h>
#include <TerrainTools/World/TerrainCreate.h>
#include <TerrainTools/World/TerrainCreateParams.h>
#include <TerrainTools/World/TerrainPaintLayerSource.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>

#include "TerrainEditorTestSupport.h"

namespace rocks::test::terrain_editor::spawn_tests_file {

using editor::TransactionScope;

namespace {

// 만들 지형 크기다(한 변 component 둘, component 7 quad — 정점 15×15).
constexpr int32 SpawnSubsectionQuads = 7;
constexpr int32 SpawnComponentsPerSide = 2;
constexpr usize SpawnComponentCount = 4;
// 가져올 높이 무늬다(정점마다 다르다 — 기본 높이와 다르다).
constexpr uint16 SpawnHeightBase = 31000;
constexpr uint16 SpawnHeightStepX = 29;
constexpr uint16 SpawnHeightStepY = 311;
// 만든 뒤 쓰는 높이와 그 사각형이다(첫 component 안).
constexpr uint16 SpawnWrittenHeight = 45000;
constexpr TerrainVertexRect SpawnCorner{IntVec2{0, 0}, IntVec2{3, 3}};
constexpr usize SpawnCornerVertices = 16;
// 일부러 실패하는 준비의 오류다.
constexpr ErrorCode SpawnPrepareError = ErrorCode::Cancelled;

TerrainCreateParams SpawnParams2x2() noexcept {
    TerrainCreateParams params;
    params.sizing.subsectionSizeQuads = SpawnSubsectionQuads;
    params.sizing.numSubsections = 1;
    params.sizing.componentCountX = SpawnComponentsPerSide;
    params.sizing.componentCountY = SpawnComponentsPerSide;
    return params;
}

// 지형 전체 높이 무늬다(행 우선).
void SpawnHeights(const TerrainSizing& sizing, Array<uint16>& out) noexcept {
    const usize width = static_cast<usize>(sizing.VertexCountX());
    const usize height = static_cast<usize>(sizing.VertexCountY());
    REQUIRE(out.TryResize(width * height));
    for (usize y = 0; y < height; ++y) {
        for (usize x = 0; x < width; ++x) {
            out[y * width + x] =
                static_cast<uint16>(SpawnHeightBase + x * SpawnHeightStepX + y * SpawnHeightStepY);
        }
    }
}

TerrainVertexRect SpawnWhole(const TerrainSizing& sizing) noexcept {
    return TerrainVertexRect{IntVec2{0, 0}, IntVec2{sizing.QuadCountX(), sizing.QuadCountY()}};
}

// guid 지형의 rect 병합 높이를 out에 읽는다.
bool SpawnReadMerged(World& world, const Guid& guid, const TerrainVertexRect& rect,
                     Array<uint16>& out) noexcept {
    const usize count = static_cast<usize>(rect.max.x - rect.min.x + 1) *
                        static_cast<usize>(rect.max.y - rect.min.y + 1);
    if (!out.TryResize(count)) {
        return false;
    }

    TerrainDiscardChangeSink discard;
    auto edit = TerrainWorldEdit::Open(world, guid, discard);
    return edit && edit.Value().Data().ReadMergedHeights(rect, out.View());
}

bool SpawnAllEqual(const Array<uint16>& values, uint16 expected) noexcept {
    for (const uint16 value : values) {
        if (value != expected) {
            return false;
        }
    }

    return !values.IsEmpty();
}

// handle이 살아 있는(파괴 요청 전) T 객체인지다.
template <class T>
bool SpawnLive(World& world, ObjectHandle object) noexcept {
    return world.With<T>(object, [](T&) noexcept {}).IsOk();
}

bool SpawnAlive(World& world, ObjectHandle actor) noexcept {
    return SpawnLive<Actor>(world, actor);
}

Guid SpawnGuidOf(World& world, ObjectHandle terrain) noexcept {
    Guid guid;
    CHECK(world.With<Terrain>(terrain, [&](Terrain& owner) noexcept { guid = owner.terrainGuid; }));
    return guid;
}

// 지형의 첫 edit layer(기본 layer) guid다.
Guid SpawnDefaultLayerGuid(World& world, ObjectHandle terrain) noexcept {
    ObjectHandle layer{};
    CHECK(world.With<Terrain>(terrain, [&](Terrain& owner) noexcept {
        if (!owner.editLayers.IsEmpty()) {
            layer = owner.editLayers[0];
        }
    }));
    Guid guid;
    CHECK(world.With<TerrainEditLayer>(
        layer, [&](TerrainEditLayer& value) noexcept { guid = value.guid; }));
    return guid;
}

// 지형의 기본 layer 객체다(없으면 null).
ObjectHandle SpawnDefaultLayer(World& world, ObjectHandle terrain) noexcept {
    ObjectHandle layer{};
    CHECK(world.With<Terrain>(terrain, [&](Terrain& owner) noexcept {
        if (!owner.editLayers.IsEmpty()) {
            layer = owner.editLayers[0];
        }
    }));
    return layer;
}

// 색인에 guid 지형이 주인 terrain과 component 넷으로 등록되었는지다.
bool SpawnRegistered(TerrainWorldSubsystem& subsystem, const Guid& guid,
                     ObjectHandle terrain) noexcept {
    const TerrainInfo* info = subsystem.FindInfo(guid);
    return info != nullptr && info->Owner() == terrain &&
           info->ComponentCount() == SpawnComponentCount;
}

// 처리기와 에디터 sink를 둔 만들기 장면이다(처리기는 attach일 때만 단다).
struct SpawnScene {
    explicit SpawnScene(bool attach) noexcept
        : merge(editor.GetWorld(), editor.History(), paint, TerrainTestCollision(),
                TerrainTestSplineModulation(), TerrainTestSplineMeshes()) {
        ready = editor.ready && (!attach || merge.Attach().IsOk());
        SpawnHeights(params.sizing, heights);
    }

    // 조작 범위 안에서 새 지형을 만든다(열린 Transaction 안에서 부른다).
    Result<ObjectHandle> Create() noexcept {
        if (auto begun = sink.BeginOperation(); !begun) {
            return Result<ObjectHandle>::Failure(begun.Error());
        }

        auto created = CreateTerrain(editor.GetWorld(), params, heights.View(), sink);
        sink.EndOperation();
        return created;
    }

    // 기본 layer의 편집 소스 높이가 가져온 높이와 같은지다.
    bool SourceIsImported(const Guid& guid, const Guid& layerGuid) noexcept {
        Array<uint16> source(TerrainAllocator());
        if (!source.TryResize(heights.Size())) {
            return false;
        }

        TerrainDiscardChangeSink discard;
        auto edit = TerrainWorldEdit::Open(editor.GetWorld(), guid, discard);
        return edit &&
               edit.Value().Data().ReadHeights(layerGuid, SpawnWhole(params.sizing),
                                               source.View()) &&
               OpsSameHeights(source, heights);
    }

    bool MergedIsImported(const Guid& guid) noexcept {
        Array<uint16> merged(TerrainAllocator());
        return SpawnReadMerged(editor.GetWorld(), guid, SpawnWhole(params.sizing), merged) &&
               OpsSameHeights(merged, heights);
    }

    TerrainWorldSubsystem& Subsystem() noexcept {
        return editor.scene.Subsystem();
    }

    EditorScene editor;
    OpsNoPaintLayers paint;
    TerrainEditorMerge merge;
    TerrainEditorChangeSink sink{editor.History(), editor.GetWorld()};
    TerrainCreateParams params = SpawnParams2x2();
    Array<uint16> heights{TerrainAllocator()};
    bool ready = false;
};

// 준비 뒤 지형 GUID를 stolen으로 바꿔 등록이 거부되게 하는 준비다(크기가 다른 지형의 GUID —
// 등록 hook이 Error로 거부하고 FinishSpawning은 성공한다).
class SpawnStealGuidPrepare final : public TerrainSpawnPrepare {
public:
    Result<void> Prepare(World& world, ObjectHandle actor) noexcept override {
        spawned = actor;
        if (auto prepared = inner->Prepare(world, actor); !prepared) {
            return prepared;
        }

        return world.With<Terrain>(actor,
                                   [this](Terrain& owner) noexcept { owner.terrainGuid = stolen; });
    }

    TerrainSpawnPrepare* inner = nullptr;
    Guid stolen;
    ObjectHandle spawned{};
};

// 에디터 sink에 넘기되 SpawnActors의 준비만 SpawnStealGuidPrepare로 감싸는 sink다(에디터 sink는
// final이라 감싼다).
class SpawnStealGuidSink final : public TerrainChangeSink {
public:
    explicit SpawnStealGuidSink(TerrainEditorChangeSink& target) noexcept : inner(target) {
    }

    Result<void> RecordChange(const TerrainChangeRecord& change) noexcept override {
        return inner.RecordChange(change);
    }

    Result<void> RecordLayerEntry(const TerrainLayerEntryRecord& entry) noexcept override {
        return inner.RecordLayerEntry(entry);
    }

    Result<void> SpawnActors(World& world, Span<const TerrainActorSpawn> spawns,
                             Span<ObjectHandle> spawned) noexcept override {
        CHECK(spawns.Size() == 1);
        steal.inner = spawns[0].prepare;
        const TerrainActorSpawn wrapped[] = {{spawns[0].type, spawns[0].params, &steal}};
        return inner.SpawnActors(world, wrapped, spawned);
    }

    Result<void> DestroyActors(World& world, Span<const ObjectHandle> actors) noexcept override {
        destroyed += static_cast<uint32>(actors.Size());
        return inner.DestroyActors(world, actors);
    }

    TerrainEditorChangeSink& inner;
    SpawnStealGuidPrepare steal;
    uint32 destroyed = 0;
};

// 늘 실패하는 준비다(부른 수를 센다).
class SpawnFailingPrepare final : public TerrainSpawnPrepare {
public:
    Result<void> Prepare(World& world, ObjectHandle actor) noexcept override {
        (void)world;
        spawned = actor;
        ++calls;
        return Result<void>::Failure(SpawnPrepareError);
    }

    ObjectHandle spawned{};
    uint32 calls = 0;
};

} // namespace

// 만들기 기록(5.7절 TN2d4d): 조작 범위 안 CreateTerrain이 생성 단계 하나를 기록하고 닫기 직전
// 처리가 병합한다(병합 높이 = 가져온 높이). undo는 Actor를 없애 색인에서 빼고, redo는 같은 handle로
// 되살려 다시 등록하고 병합 결과도 같다. 되풀이해도 같다(기록부 Warning·Error 0).
TEST(TerrainEditor_SpawnRecorded) {
    SpawnScene setup(true);
    REQUIRE(setup.ready);
    World& world = setup.editor.GetWorld();
    const usize undoBefore = setup.editor.History().UndoCount();
    ObjectHandle terrain{};
    {
        TransactionScope scope(setup.editor.History(), "New Terrain");
        auto created = setup.Create();
        REQUIRE(created);
        terrain = created.Value();
    }

    const Guid guid = SpawnGuidOf(world, terrain);
    CHECK(setup.editor.History().UndoCount() == undoBefore + 1);
    CHECK(SpawnRegistered(setup.Subsystem(), guid, terrain));
    CHECK(!setup.Subsystem().HasMergeRequests(guid));
    CHECK(setup.MergedIsImported(guid));
    const ObjectHandle layer = SpawnDefaultLayer(world, terrain);
    const Guid layerGuid = SpawnDefaultLayerGuid(world, terrain);
    CHECK(setup.SourceIsImported(guid, layerGuid));
    Array<ObjectHandle> components(TerrainAllocator());
    REQUIRE(setup.Subsystem().FindInfo(guid) != nullptr);
    REQUIRE(setup.Subsystem().FindInfo(guid)->ComponentsInRowMajorOrder(components));
    REQUIRE(components.Size() == SpawnComponentCount);

    for (uint32 round = 0; round < 2; ++round) {
        REQUIRE(setup.editor.History().Undo());
        CHECK(!SpawnAlive(world, terrain));
        CHECK(!SpawnLive<TerrainEditLayer>(world, layer));
        for (const ObjectHandle component : components) {
            CHECK(!SpawnLive<TerrainComponent>(world, component));
        }

        CHECK(setup.Subsystem().FindInfo(guid) == nullptr);

        REQUIRE(setup.editor.History().Redo());
        CHECK(SpawnAlive(world, terrain));
        CHECK(SpawnLive<TerrainEditLayer>(world, layer));
        for (const ObjectHandle component : components) {
            CHECK(SpawnLive<TerrainComponent>(world, component));
        }

        CHECK(SpawnRegistered(setup.Subsystem(), guid, terrain));
        CHECK(!setup.Subsystem().HasMergeRequests(guid));
        CHECK(setup.MergedIsImported(guid));
        CHECK(setup.SourceIsImported(guid, layerGuid));
        CHECK(!setup.merge.HasNewRequests());
    }

    CHECK(setup.editor.BackendWarnings() == 0);
    CHECK(setup.editor.EditorWarnings() == 0);
    CHECK(setup.editor.EditorErrors() == 0);
    CHECK(setup.editor.scene.logs.ToolErrors() == 0);
}

// 되살린 지형 다시 병합(5.7절 TN2d4d): 처리기 없이 만든 지형은 병합 예약이 남고 병합 결과가
// 없다. 처리기를 단 뒤 undo(해제가 예약을 지움 — 스냅샷의 병합 결과는 낡음)·redo하면 통지의
// revived로 지형 전체를 예약해 같은 통지 뒤 처리가 다시 병합한다. 같은 Transaction에 기록한 지형
// 아닌 Actor의 되살림은 예약하지 않는다(처리기 Warning 0).
TEST(TerrainEditor_SpawnRedoMergesStale) {
    SpawnScene setup(false);
    REQUIRE(setup.ready);
    World& world = setup.editor.GetWorld();
    ObjectHandle terrain{};
    ObjectHandle plain{};
    {
        TransactionScope scope(setup.editor.History(), "New Terrain");
        auto created = setup.Create();
        REQUIRE(created);
        terrain = created.Value();
        auto spawned = editor::SpawnActorRecorded<Actor>(setup.editor.History(), world);
        REQUIRE(spawned);
        plain = spawned.Value();
    }

    const Guid guid = SpawnGuidOf(world, terrain);
    CHECK(setup.Subsystem().HasMergeRequests(guid));
    CHECK(!setup.MergedIsImported(guid));

    REQUIRE(setup.merge.Attach());
    REQUIRE(setup.editor.History().Undo());
    CHECK(!SpawnAlive(world, terrain) && !SpawnAlive(world, plain));
    CHECK(setup.Subsystem().FindInfo(guid) == nullptr);

    REQUIRE(setup.editor.History().Redo());
    CHECK(SpawnAlive(world, terrain) && SpawnAlive(world, plain));
    CHECK(SpawnRegistered(setup.Subsystem(), guid, terrain));
    CHECK(!setup.Subsystem().HasMergeRequests(guid));
    CHECK(!setup.Subsystem().HasMergeRequests(OpsTerrainGuid()));
    CHECK(!setup.merge.HasNewRequests());
    CHECK(setup.MergedIsImported(guid));
    CHECK(setup.editor.BackendWarnings() == 0);
    CHECK(setup.editor.EditorWarnings() == 0);
    CHECK(setup.editor.EditorErrors() == 0);
}

// 만든 뒤 쓰기(5.7절 TN2d4d): 같은 Transaction에서 만든 지형에 쓴 높이는 생성 단계가 아니라 새
// 사각형 차이 단계에 든다. undo는 쓰기와 생성을 차례로 되돌리고 redo는 둘 다 돌려놓는다(병합
// 높이에 쓴 값).
TEST(TerrainEditor_SpawnThenWrite) {
    SpawnScene setup(true);
    REQUIRE(setup.ready);
    World& world = setup.editor.GetWorld();
    ObjectHandle terrain{};
    Guid guid;
    {
        TransactionScope scope(setup.editor.History(), "New Terrain");
        REQUIRE(setup.sink.BeginOperation());
        auto created = CreateTerrain(world, setup.params, setup.heights.View(), setup.sink);
        REQUIRE(created);
        terrain = created.Value();
        guid = SpawnGuidOf(world, terrain);
        const editor::StructuralStep* spawnStep = setup.editor.History().LastOpenStep();
        REQUIRE(spawnStep != nullptr);
        CHECK(setup.sink.CurrentStep() == nullptr);

        Array<uint16> values(TerrainAllocator());
        REQUIRE(values.TryResize(SpawnCornerVertices));
        for (uint16& value : values) {
            value = SpawnWrittenHeight;
        }

        {
            auto edit = TerrainWorldEdit::Open(world, guid, setup.sink);
            REQUIRE(edit);
            REQUIRE(edit.Value().Data().WriteHeights(SpawnDefaultLayerGuid(world, terrain),
                                                     SpawnCorner, values.View()));
        }

        const TerrainRectChangeStep* written = setup.sink.CurrentStep();
        REQUIRE(written != nullptr);
        CHECK(static_cast<const editor::StructuralStep*>(written) != spawnStep);
        CHECK(setup.editor.History().LastOpenStep() == written);
        CHECK(written->Owner() == terrain);
        setup.sink.EndOperation();
    }

    Array<uint16> corner(TerrainAllocator());
    REQUIRE(SpawnReadMerged(world, guid, SpawnCorner, corner));
    CHECK(SpawnAllEqual(corner, SpawnWrittenHeight));

    REQUIRE(setup.editor.History().Undo());
    CHECK(!SpawnAlive(world, terrain));
    CHECK(setup.Subsystem().FindInfo(guid) == nullptr);
    REQUIRE(setup.editor.History().Redo());
    CHECK(SpawnRegistered(setup.Subsystem(), guid, terrain));
    CHECK(!setup.Subsystem().HasMergeRequests(guid));
    REQUIRE(SpawnReadMerged(world, guid, SpawnCorner, corner));
    CHECK(SpawnAllEqual(corner, SpawnWrittenHeight));
    CHECK(setup.editor.BackendWarnings() == 0);
    CHECK(setup.editor.EditorWarnings() == 0);
    CHECK(setup.editor.EditorErrors() == 0);
}

// 준비 실패(5.7절 TN2d4d): 준비가 실패하면 그 오류이고 Actor를 남기지 않으며 기록 단계가 늘지
// 않는다(지형 색인 그대로 — Actor는 Settle·수집 뒤 없다).
TEST(TerrainEditor_SpawnPrepareFailure) {
    SpawnScene setup(true);
    REQUIRE(setup.ready);
    World& world = setup.editor.GetWorld();
    const usize infos = setup.Subsystem().InfoCount();
    SpawnFailingPrepare prepare;
    {
        TransactionScope scope(setup.editor.History(), "New Terrain");
        REQUIRE(setup.sink.BeginOperation());
        auto spawned =
            setup.sink.SpawnActor(world, ObjectTypeIdOf<Terrain>(), SpawnParams{}, prepare);
        REQUIRE(!spawned);
        CHECK(spawned.Error() == SpawnPrepareError);
        CHECK(setup.editor.History().LastOpenStep() == nullptr);
        setup.sink.EndOperation();
    }

    CHECK(prepare.calls == 1);
    // 파괴 큐는 Settle이 정리하고 회수는 수집이 한다.
    REQUIRE(world.Settle());
    REQUIRE(TerrainTestCollect(world));
    CHECK(!SpawnAlive(world, prepare.spawned));
    CHECK(setup.Subsystem().InfoCount() == infos);
    CHECK(setup.editor.EditorErrors() == 0);
}

// 등록 확인 실패(5.7절 TN2d4d·8.5절 TN2d3): 만든 지형이 색인에 들지 못하면 CreateTerrain이 sink
// DestroyActor로 기록하며 없애고 InvalidArgument다. 호출자가 Transaction을 Cancel하면 생성·파괴
// 기록이 모두 되돌려져 기록부 Warning이 없고(기록 밖 파괴면 lost Warning) 있던 지형은 그대로다.
TEST(TerrainEditor_SpawnRegistrationFailureCancel) {
    SpawnScene setup(true);
    REQUIRE(setup.ready);
    World& world = setup.editor.GetWorld();
    OpsScene& scene = setup.editor.scene;
    const usize undoBefore = setup.editor.History().UndoCount();
    SpawnStealGuidSink sink(setup.sink);
    sink.steal.stolen = OpsTerrainGuid();
    {
        TransactionScope scope(setup.editor.History(), "New Terrain");
        REQUIRE(setup.sink.BeginOperation());
        auto created = CreateTerrain(world, setup.params, setup.heights.View(), sink);
        setup.sink.EndOperation();
        REQUIRE(!created);
        CHECK(created.Error() == ErrorCode::InvalidArgument);
        CHECK(sink.destroyed == 1);
        CHECK(!SpawnAlive(world, sink.steal.spawned));
        REQUIRE(scope.Cancel());
    }

    CHECK(setup.editor.History().UndoCount() == undoBefore);
    CHECK(!SpawnAlive(world, sink.steal.spawned));
    const TerrainInfo* info = setup.Subsystem().FindInfo(OpsTerrainGuid());
    CHECK(info != nullptr && info->Owner() == scene.owner);
    CHECK(setup.Subsystem().InfoCount() == 1);
    CHECK(setup.editor.BackendWarnings() == 0);
    CHECK(setup.editor.EditorWarnings() == 0);
    CHECK(setup.editor.EditorErrors() == 0);
}

// 기록 파괴(5.7절 TN2d4d): sink DestroyActor가 지형을 기록하며 없애 색인에서 빠지고, undo가 같은
// handle로 되살리면 revived로 지형 전체를 예약해 다시 병합한다(병합 높이가 없애기 전과 같다).
// Transaction Cancel(Canceled 통지)도 같다. 다른 World는 InvalidArgument다.
TEST(TerrainEditor_SpawnDestroyRecorded) {
    SpawnScene setup(true);
    REQUIRE(setup.ready);
    World& world = setup.editor.GetWorld();
    OpsScene& scene = setup.editor.scene;
    REQUIRE(scene.Subsystem().RequestFullMerge(OpsTerrainGuid(), TerrainMergeKind::Heightmap |
                                                                     TerrainMergeKind::Weightmap));
    {
        auto unrecorded = setup.editor.History().BeginUnrecorded();
        REQUIRE(unrecorded);
        REQUIRE(setup.merge.ProcessPending());
    }

    const TerrainVertexRect whole{IntVec2{0, 0}, IntVec2{OpsQuads, OpsQuads}};
    Array<uint16> before(TerrainAllocator());
    REQUIRE(SpawnReadMerged(world, OpsTerrainGuid(), whole, before));
    {
        TransactionScope scope(setup.editor.History(), "Delete Terrain");
        REQUIRE(setup.sink.BeginOperation());
        TerrainTestWorld other(WorldKind::Editor, false);
        REQUIRE(other.world);
        auto elsewhere = setup.sink.DestroyActor(*other.world, scene.owner);
        CHECK(!elsewhere && elsewhere.Error() == ErrorCode::InvalidArgument);
        REQUIRE(setup.sink.DestroyActor(world, scene.owner));
        setup.sink.EndOperation();
    }

    CHECK(setup.Subsystem().FindInfo(OpsTerrainGuid()) == nullptr);
    REQUIRE(setup.editor.History().Undo());
    CHECK(SpawnAlive(world, scene.owner));
    const TerrainInfo* info = setup.Subsystem().FindInfo(OpsTerrainGuid());
    CHECK(info != nullptr && info->Owner() == scene.owner);
    CHECK(!setup.Subsystem().HasMergeRequests(OpsTerrainGuid()));
    CHECK(!setup.merge.HasNewRequests());
    Array<uint16> after(TerrainAllocator());
    REQUIRE(SpawnReadMerged(world, OpsTerrainGuid(), whole, after));
    CHECK(OpsSameHeights(before, after));

    {
        TransactionScope scope(setup.editor.History(), "Delete Terrain Again");
        REQUIRE(setup.sink.BeginOperation());
        REQUIRE(setup.sink.DestroyActor(world, scene.owner));
        setup.sink.EndOperation();
        CHECK(setup.Subsystem().FindInfo(OpsTerrainGuid()) == nullptr);
        REQUIRE(scope.Cancel());
    }

    CHECK(SpawnAlive(world, scene.owner));
    CHECK(setup.Subsystem().FindInfo(OpsTerrainGuid()) != nullptr);
    CHECK(!setup.Subsystem().HasMergeRequests(OpsTerrainGuid()));
    CHECK(!setup.merge.HasNewRequests());
    Array<uint16> canceled(TerrainAllocator());
    REQUIRE(SpawnReadMerged(world, OpsTerrainGuid(), whole, canceled));
    CHECK(OpsSameHeights(before, canceled));
    CHECK(setup.editor.BackendWarnings() == 0);
    CHECK(setup.editor.EditorWarnings() == 0);
    // 다른 World 거부 Error 하나뿐이다.
    CHECK(setup.editor.EditorErrors() == 1);
}

} // namespace rocks::test::terrain_editor::spawn_tests_file

#endif
