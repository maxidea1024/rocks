// 지형 component 지우기 시험이다(Docs/Design/Terrain 7.9.8절 — 에디터 데이터 빌드): 충돌 짝과 이웃
// 병합 예약, 남은 지형의 병합 결과, 모두 지우기, 바로 다시 더하기, 입력 거부, sink 실패, 기록 예산
// Warning.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <TerrainTools/World/TerrainComponentOps.h>
#include <TestSupport/Test.h>

#include "TerrainComponentOpsTestSupport.h"

namespace rocks::test::terrain_component_ops::component_remove_tests_file {

namespace {

constexpr int32 RemoveCountX = 3;
constexpr int32 RemoveCountY = 2;
constexpr usize RemoveCount = 6;
constexpr IntVec2 RemoveMiddle{1, 0};
constexpr Guid RemoveMissingTerrain{0x6d697373696e6721ull, 3};

struct RemoveScene {
    TerrainTestLogs logs;
    TerrainTestWorld fixture{WorldKind::Editor, true, true};
    bool ready = fixture.Ready();

    World& GetWorld() noexcept {
        return *fixture.world;
    }

    TerrainWorldSubsystem& Subsystem() noexcept {
        return *fixture.Subsystem();
    }
};

// 없애기를 세고, fail이면 실패시키며, 기록 예산을 정하는 sink다.
class RemoveProbeSink final : public TerrainChangeSink {
public:
    Result<void> RecordChange(const TerrainChangeRecord& change) noexcept override {
        (void)change;
        return Result<void>::Success();
    }

    Result<void> RecordLayerEntry(const TerrainLayerEntryRecord& entry) noexcept override {
        (void)entry;
        return Result<void>::Success();
    }

    usize SnapshotBudgetBytes() const noexcept override {
        return budget;
    }

    Result<void> DestroyComponents(World& world,
                                   Span<const ObjectHandle> components) noexcept override {
        ++calls;
        return fail ? Result<void>::Failure(ErrorCode::Cancelled)
                    : TerrainChangeSink::DestroyComponents(world, components);
    }

    usize calls = 0;
    usize budget = OpsNeverFail;
    bool fail = false;
};

// 거부는 InvalidArgument와 Warning 하나이고 sink를 부르지 않는다.
void RemoveRefused(RemoveScene& scene, const Guid& guid, Span<const ObjectHandle> components,
                   const char* reason) noexcept {
    const uint32 warnings = scene.logs.ToolWarnings();
    RemoveProbeSink sink;
    const auto result = RemoveTerrainComponents(scene.GetWorld(), guid, components, sink);
    REQUIRE(!result);
    CHECK(result.Error() == ErrorCode::InvalidArgument);
    CHECK(sink.calls == 0);
    CHECK(scene.logs.ToolWarnings() == warnings + 1);
    CHECK(scene.logs.LastToolWarning().Contains(StringView(reason)));
    CHECK(scene.logs.ToolErrors() == 0);
}

} // namespace

TEST(TerrainComponentOps_RemoveMiddle) {
    RemoveScene scene;
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const Guid guid = PartsCreatePattern(world, RemoveCountX, RemoveCountY);
    REQUIRE(guid != Guid{});
    Array<PartsValues> before(TerrainAllocator());
    REQUIRE(PartsRead(world, guid, before));

    const TerrainInfo* info = PartsInfo(world, guid);
    REQUIRE(info != nullptr);
    const ObjectHandle doomed[] = {info->FindComponent(RemoveMiddle)};
    const ObjectHandle pair = info->FindCollisionComponent(RemoveMiddle);
    TerrainDiscardChangeSink sink;
    REQUIRE(RemoveTerrainComponents(world, guid, doomed, sink));
    CHECK(info->ComponentCount() == RemoveCount - 1);
    CHECK(info->CollisionComponentCount() == RemoveCount - 1);
    CHECK(info->FindComponent(RemoveMiddle).IsNull());
    CHECK(info->FindCollisionComponent(RemoveMiddle).IsNull());
    CHECK(!world.With<TerrainComponent>(doomed[0], [](TerrainComponent&) noexcept {}));
    CHECK(!world.With<TerrainCollisionComponent>(pair, [](TerrainCollisionComponent&) noexcept {}));

    // 남은 다섯은 모두 지운 칸의 이웃이다. 높이만 다시 합친다.
    Array<ObjectHandle> requests(TerrainAllocator());
    REQUIRE(PartsTakeRequests(world, guid, TerrainMergeKind::Heightmap, requests));
    CHECK(requests.Size() == RemoveCount - 1);
    for (const ObjectHandle neighbor : requests) {
        REQUIRE(scene.Subsystem().RequestMerge(guid, neighbor, TerrainMergeKind::Heightmap));
    }

    // 왼쪽 이웃은 지운 칸과 닿던 마지막 열의 법선만 달라진다.
    REQUIRE(PartsMerge(world, guid));
    Array<PartsValues> after(TerrainAllocator());
    REQUIRE(PartsRead(world, guid, after));
    REQUIRE(before[0].key == after[0].key);
    CHECK(PartsSameArray(before[0].heights, after[0].heights));
    bool borderChanged = false;
    for (usize vertex = 0; vertex < before[0].normalX.Size(); ++vertex) {
        const bool same = before[0].normalX[vertex] == after[0].normalX[vertex] &&
                          before[0].normalY[vertex] == after[0].normalY[vertex];
        if (vertex % PartsVerts == PartsVerts - 1) {
            borderChanged = borderChanged || !same;
        } else {
            CHECK(same);
        }
    }

    CHECK(borderChanged);
    CHECK(scene.logs.ToolWarnings() == 0);
    CHECK(scene.logs.ToolErrors() == 0);
}

TEST(TerrainComponentOps_RemoveEnd) {
    RemoveScene scene;
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const Guid guid = PartsCreatePattern(world, RemoveCountX, RemoveCountY);
    REQUIRE(guid != Guid{});
    const ObjectHandle doomed[] = {PartsComponent(world, guid, IntVec2{RemoveCountX - 1, 1}),
                                   PartsComponent(world, guid, IntVec2{RemoveCountX - 1, 0})};
    TerrainDiscardChangeSink sink;
    REQUIRE(RemoveTerrainComponents(world, guid, doomed, sink));

    // 첫 열은 지운 칸과 닿지 않는다.
    Array<ObjectHandle> requests(TerrainAllocator());
    REQUIRE(PartsTakeRequests(world, guid, TerrainMergeKind::Heightmap, requests));
    REQUIRE(requests.Size() == 2);
    for (usize index = 0; index < requests.Size(); ++index) {
        const IntVec2 key{1, static_cast<int32>(index)};
        CHECK(requests[index] == PartsComponent(world, guid, key));
        REQUIRE(scene.Subsystem().RequestMerge(guid, requests[index], TerrainMergeKind::Heightmap));
    }

    REQUIRE(PartsMerge(world, guid));
    CHECK(PartsMatchesFresh(world, guid, RemoveCountX - 1, RemoveCountY));
}

// 마지막 component까지 지워도 주인은 남고, 이어 갈 이웃이 없어 더하기는 거부된다.
TEST(TerrainComponentOps_RemoveAll) {
    RemoveScene scene;
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const Guid guid = PartsCreatePattern(world, RemoveCountX, RemoveCountY);
    REQUIRE(guid != Guid{});
    Array<ObjectHandle> doomed(TerrainAllocator());
    REQUIRE(PartsInfo(world, guid)->ComponentsInRowMajorOrder(doomed));
    TerrainDiscardChangeSink sink;
    REQUIRE(RemoveTerrainComponents(world, guid, doomed.View(), sink));
    const TerrainInfo* info = PartsInfo(world, guid);
    REQUIRE(info != nullptr);
    CHECK(!info->Owner().IsNull());
    CHECK(info->ComponentCount() == 0);
    CHECK(info->CollisionComponentCount() == 0);
    CHECK(!scene.Subsystem().HasMergeRequests(guid));
    CHECK(scene.logs.ToolWarnings() == 0);

    const IntVec2 keys[] = {{0, 0}};
    Array<ObjectHandle> added(TerrainAllocator());
    const auto result = AddTerrainComponents(world, guid, keys, sink, added);
    REQUIRE(!result);
    CHECK(result.Error() == ErrorCode::InvalidArgument);
    CHECK(scene.logs.LastToolWarning().Contains(StringView("no component to continue from")));
}

// 지운 칸은 병합을 기다리지 않고 바로 다시 채울 수 있다.
TEST(TerrainComponentOps_RemoveThenAdd) {
    RemoveScene scene;
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const Guid guid = PartsCreatePattern(world, RemoveCountX, RemoveCountY);
    REQUIRE(guid != Guid{});
    const ObjectHandle doomed[] = {PartsComponent(world, guid, RemoveMiddle)};
    TerrainDiscardChangeSink sink;
    REQUIRE(RemoveTerrainComponents(world, guid, doomed, sink));
    const IntVec2 keys[] = {RemoveMiddle};
    Array<ObjectHandle> added(TerrainAllocator());
    REQUIRE(AddTerrainComponents(world, guid, keys, sink, added));
    REQUIRE(added.Size() == 1);
    CHECK(added[0] != doomed[0]);
    CHECK(PartsComponent(world, guid, RemoveMiddle) == added[0]);

    REQUIRE(PartsMerge(world, guid));
    CHECK(PartsMatchesFresh(world, guid, RemoveCountX, RemoveCountY));
    CHECK(scene.logs.ToolWarnings() == 0);
    CHECK(scene.logs.ToolErrors() == 0);
}

TEST(TerrainComponentOps_RemoveRefusals) {
    RemoveScene scene;
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const Guid guid = PartsCreatePattern(world, RemoveCountX, RemoveCountY);
    const Guid other = PartsCreatePattern(world, 1, 1);
    REQUIRE(guid != Guid{} && other != Guid{});
    const ObjectHandle own = PartsComponent(world, guid, RemoveMiddle);
    const ObjectHandle foreign = PartsComponent(world, other, IntVec2{0, 0});
    const ObjectHandle pair = PartsInfo(world, guid)->FindCollisionComponent(RemoveMiddle);

    const ObjectHandle good[] = {own};
    RemoveRefused(scene, RemoveMissingTerrain, good, "no such terrain");
    const ObjectHandle mixed[] = {own, foreign};
    RemoveRefused(scene, guid, mixed, "not a component of this terrain");
    const ObjectHandle collision[] = {pair};
    RemoveRefused(scene, guid, collision, "not a component of this terrain");
    const ObjectHandle empty[] = {ObjectHandle{}};
    RemoveRefused(scene, guid, empty, "not a component of this terrain");
    const ObjectHandle twice[] = {own, own};
    RemoveRefused(scene, guid, twice, "listed twice");
    CHECK(PartsInfo(world, guid)->ComponentCount() == RemoveCount);
    CHECK(!scene.Subsystem().HasMergeRequests(guid));

    // 빈 목록은 거부가 아니다.
    const uint32 warnings = scene.logs.ToolWarnings();
    RemoveProbeSink sink;
    CHECK(RemoveTerrainComponents(world, guid, {}, sink));
    CHECK(sink.calls == 0);
    CHECK(scene.logs.ToolWarnings() == warnings);

    // sink 실패는 그 오류와 Error 하나다.
    sink.fail = true;
    const auto failed = RemoveTerrainComponents(world, guid, good, sink);
    REQUIRE(!failed);
    CHECK(failed.Error() == ErrorCode::Cancelled);
    CHECK(scene.logs.ToolErrors() == 1);
    CHECK(PartsInfo(world, guid)->ComponentCount() == RemoveCount);
    CHECK(!scene.Subsystem().HasMergeRequests(guid));
}

// 기록 예산보다 큰 지우기는 하되, 되돌릴 수 없다고 알린다.
TEST(TerrainComponentOps_RemoveOverBudget) {
    RemoveScene scene;
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const Guid guid = PartsCreatePattern(world, RemoveCountX, RemoveCountY);
    REQUIRE(guid != Guid{});
    RemoveProbeSink sink;
    sink.budget = 1;
    const ObjectHandle doomed[] = {PartsComponent(world, guid, RemoveMiddle)};
    CHECK(RemoveTerrainComponents(world, guid, doomed, sink));
    CHECK(PartsInfo(world, guid)->ComponentCount() == RemoveCount - 1);
    CHECK(scene.logs.ToolWarnings() == 1);
    CHECK(scene.logs.LastToolWarning().Contains(StringView("cannot be undone")));
    CHECK(scene.logs.ToolErrors() == 0);
}

} // namespace rocks::test::terrain_component_ops::component_remove_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
