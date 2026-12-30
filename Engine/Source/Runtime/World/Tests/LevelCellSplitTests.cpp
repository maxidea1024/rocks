#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Level.generated.h>
#include <World/LevelCellSplit.h>
#include <World/LevelSaveChecks.h>
#include <World/LevelScript.generated.h>
#include <World/Private/LevelStripAccess.h>
#include <World/World.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>
#include <WorldTestFixtures/SaveFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// 스트리밍 셀 나누기 시험이다(Docs/Design/WorldStreaming 3.6절): SplitLevelForCells가 Actor·배치·
// 펼친 노드 참조 행을 셀마다의 새 Level로 순서대로 옮기고, 옮길 수 없는 입력이면 level을 그대로
// 두며, 셀 본문 검증 지점(LevelCheckPoint::CookedCell)이 WorldSettings와 레벨 스크립트를 거절한다.
namespace rocks::level_cell_split_tests_file {

using world_fixture::SaveActor;
using world_fixture::SaveComponent;
using world_fixture::SavePlacement;

namespace {

// 시험 레벨의 SaveActor 수와 배치 수다.
constexpr usize ActorCount = 4;
constexpr usize PlacementCount = 3;

// 편입한 원본 레벨과, 그 그래프를 편입하지 않은 채 읽은 사본(쿠커의 임시 Registry 자리)이다.
struct SplitFixture {
    SplitFixture() noexcept
        : types(allocator), modules(types, allocator),
          scratch(allocator, types, ContextId{0x4c435354ull, 2}), access(scratch.OwnerAccess()),
          actors(allocator), cells(allocator) {
        ready = RegisterWorldTypes(modules).IsOk() &&
                generated::WorldTestFixtures::RegisterModuleTypes(modules).IsOk() && Author() &&
                Detach();
    }

    ~SplitFixture() {
        cells.Clear();
        root.Reset();
        CHECK(scratch.Shutdown(access));
        if (world.Get() != nullptr) {
            CHECK(world->Shutdown());
        }

        world.Reset();
        CHECK(modules.Unregister().IsOk());
    }

    // 점수가 1부터인 SaveActor들(Component 하나씩), 레벨 스크립트, 값이 1부터인 배치들이다.
    bool Author() noexcept {
        WorldDesc desc;
        desc.name = "LevelCellSplit";
        desc.kind = WorldKind::Editor;
        desc.context = {0x4c435354ull, 1};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        auto made = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (!made || !made.Value()->Initialize()) {
            return false;
        }

        world = Move(made.Value());
        auto created = world->CreateLevel("Source");
        if (!created) {
            return false;
        }

        source = created.Value();
        SpawnParams params;
        params.level = source;
        for (usize index = 0; index < ActorCount; ++index) {
            auto actor = world->SpawnActor<SaveActor>(params);
            if (!actor || !world->AddComponent<SaveComponent>(actor.Value()) ||
                !world->With<SaveActor>(actor.Value(), [&](SaveActor& value) noexcept {
                    value.score = static_cast<int32>(index + 1);
                })) {
                return false;
            }
        }

        Array<InstancedStruct<>> placements(allocator);
        for (usize index = 0; index < PlacementCount; ++index) {
            InstancedStruct<> element;
            if (!element.Emplace<SavePlacement>(types, allocator)) {
                return false;
            }

            element.Get<SavePlacement>()->value = static_cast<int32>(index + 1);
            if (!placements.TryPushBack(Move(element))) {
                return false;
            }
        }

        return world->SetLevelScript(source, ClassRef<LevelScript>::Of<LevelScript>()).IsOk() &&
               world->SetLevelPlacements(source, Move(placements)).IsOk();
    }

    bool Detach() noexcept {
        auto bytes = SaveObjectGraph(allocator, world->Objects(), world->Access(), source);
        if (!bytes) {
            return false;
        }

        auto loaded = LoadObjectGraph(allocator, scratch, types, access, bytes.Value().View());
        if (!loaded) {
            return false;
        }

        root = Move(loaded.Value());
        ObjectAccessScope scope(access);
        Level* level = Get(root.Handle());
        return level != nullptr && actors.TryAppend(level->Actors()).IsOk();
    }

    // 사본 Registry의 Level이다. access scope 안에서 부른다.
    Level* Get(ObjectHandle handle) noexcept {
        auto borrowed = scratch.Resolve<Level>(access, handle);
        if (!borrowed) {
            return nullptr;
        }

        auto value = borrowed.Value().Get();
        return value ? value.Value() : nullptr;
    }

    // 점수가 score인 SaveActor다.
    ObjectHandle ActorOf(int32 score) noexcept {
        for (const ObjectHandle actor : actors) {
            if (ScoreOf(actor) == score) {
                return actor;
            }
        }

        return {};
    }

    // SaveActor의 점수다. 다른 Actor는 0이다.
    int32 ScoreOf(ObjectHandle actor) noexcept {
        ObjectAccessScope scope(access);
        auto borrowed = scratch.Resolve<SaveActor>(access, actor);
        if (!borrowed) {
            return 0;
        }

        auto value = borrowed.Value().Get();
        return value ? value.Value()->score : 0;
    }

    // SaveActor의 Component다.
    ObjectHandle ComponentOf(ObjectHandle actor) noexcept {
        ObjectAccessScope scope(access);
        auto borrowed = scratch.Resolve<Actor>(access, actor);
        if (!borrowed) {
            return {};
        }

        auto value = borrowed.Value().Get();
        return value && value.Value()->Components().Size() == 1 ? value.Value()->Components()[0]
                                                                : ObjectHandle{};
    }

    // 점수 i + 1인 Actor를 byScore[i]로, 나머지는 주 본문으로 보내는 번호 배열이다.
    Array<uint32> ActorCells(Span<const uint32> byScore) noexcept {
        Array<uint32> values(allocator);
        for (const ObjectHandle actor : actors) {
            const int32 score = ScoreOf(actor);
            CHECK(values.TryPushBack(score == 0 ? LevelMainBodyCell
                                                : byScore[static_cast<usize>(score - 1)]));
        }

        return values;
    }

    // level의 SaveActor 점수가 순서대로 expected인지다.
    bool HasScores(ObjectHandle level, Span<const int32> expected) noexcept {
        Array<int32> scores(allocator);
        {
            ObjectAccessScope scope(access);
            const Level* value = Get(level);
            if (value == nullptr) {
                return false;
            }

            for (const ObjectHandle actor : value->Actors()) {
                const int32 score = ScoreOf(actor);
                if (score != 0 && !scores.TryPushBack(score)) {
                    return false;
                }
            }
        }

        return Same(scores.View(), expected);
    }

    bool HasPlacements(ObjectHandle level, Span<const int32> expected) noexcept {
        Array<int32> values(allocator);
        {
            ObjectAccessScope scope(access);
            const Level* value = Get(level);
            if (value == nullptr) {
                return false;
            }

            for (const InstancedStruct<>& element : value->Placements()) {
                if (!values.TryPushBack(element.Get<SavePlacement>()->value)) {
                    return false;
                }
            }
        }

        return Same(values.View(), expected);
    }

    // level의 펼친 노드 참조 행의 참조하는 객체가 순서대로 expected인지다.
    bool HasReferrers(ObjectHandle level, Span<const ObjectHandle> expected) noexcept {
        ObjectAccessScope scope(access);
        const Level* value = Get(level);
        if (value == nullptr || value->ExpandedReferences().Size() != expected.Size()) {
            return false;
        }

        for (usize index = 0; index < expected.Size(); ++index) {
            if (!(value->ExpandedReferences()[index].referrer.Handle() == expected[index])) {
                return false;
            }
        }

        return true;
    }

    bool AddReferenceRow(ObjectHandle referrer) noexcept {
        ObjectAccessScope scope(access);
        Level* level = Get(root.Handle());
        LevelExpandedReference row(allocator);
        row.referrer = WeakObjectRef<Object>(referrer);
        return level != nullptr &&
               detail::LevelStripAccess::References(*level).TryPushBack(Move(row)).IsOk();
    }

    static bool Same(Span<const int32> left, Span<const int32> right) noexcept {
        if (left.Size() != right.Size()) {
            return false;
        }

        for (usize index = 0; index < left.Size(); ++index) {
            if (left[index] != right[index]) {
                return false;
            }
        }

        return true;
    }

    Result<void> Split(uint32 cellCount, Span<const uint32> actorCells,
                       Span<const uint32> placementCells) noexcept {
        const LevelCellSplit split{cellCount, actorCells, placementCells};
        return SplitLevelForCells(scratch, access, root.Handle(), split, cells);
    }

    usize CountDiagnostics(ObjectHandle level, LevelDiagnosticCode code, bool& passed) noexcept {
        Array<LevelDiagnostic> found(allocator);
        ObjectAccessScope scope(access);
        passed =
            ValidateLevelForSave(scratch, types, access, level, LevelCheckPoint::CookedCell, found)
                .IsOk();
        usize count = 0;
        for (const LevelDiagnostic& diagnostic : found) {
            count += diagnostic.code == code ? 1 : 0;
        }

        return count;
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    UniquePtr<World> world;
    ObjectHandle source;
    ObjectRegistry scratch;
    const ObjectAccessContext access;
    // 편입하지 않은 사본 Level이다.
    RootRef<Object> root;
    // 나누기 전 사본 Level의 Actor다.
    Array<ObjectHandle> actors;
    Array<RootRef<Level>> cells;
    bool ready = false;
};

} // namespace

// Actor·배치·행이 셀 번호대로 원래 순서를 지켜 옮겨진다. 행은 참조하는 객체의 Actor를 따라가고,
// Level 자신의 행은 남는다. 빈 셀도 Level을 만든다. 다시 나누면 cells 끝에 더한다.
TEST(LevelCellSplit_MovesActorsPlacementsAndRows) {
    SplitFixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(fixture.actors.Size() == ActorCount + 2);
    const ObjectHandle main = fixture.root.Handle();
    const ObjectHandle first = fixture.ActorOf(1);
    const ObjectHandle second = fixture.ActorOf(2);
    const ObjectHandle firstPart = fixture.ComponentOf(first);
    REQUIRE(!first.IsNull() && !second.IsNull() && !firstPart.IsNull());
    for (const ObjectHandle referrer : {second, firstPart, main, first}) {
        REQUIRE(fixture.AddReferenceRow(referrer));
    }

    const uint32 byScore[] = {1, LevelMainBodyCell, 0, 1};
    const uint32 placements[] = {0, LevelMainBodyCell, 1};
    const Array<uint32> actorCells = fixture.ActorCells(byScore);
    REQUIRE(fixture.Split(3, actorCells.View(), placements));
    REQUIRE(fixture.cells.Size() == 3);
    const int32 mainScores[] = {2};
    const int32 zeroScores[] = {3};
    const int32 oneScores[] = {1, 4};
    CHECK(fixture.HasScores(main, mainScores));
    CHECK(fixture.HasScores(fixture.cells[0].Handle(), zeroScores));
    CHECK(fixture.HasScores(fixture.cells[1].Handle(), oneScores));
    CHECK(fixture.HasScores(fixture.cells[2].Handle(), {}));
    const int32 mainPlacements[] = {2};
    const int32 zeroPlacements[] = {1};
    const int32 onePlacements[] = {3};
    CHECK(fixture.HasPlacements(main, mainPlacements));
    CHECK(fixture.HasPlacements(fixture.cells[0].Handle(), zeroPlacements));
    CHECK(fixture.HasPlacements(fixture.cells[1].Handle(), onePlacements));
    CHECK(fixture.HasPlacements(fixture.cells[2].Handle(), {}));
    const ObjectHandle mainRows[] = {second, main};
    const ObjectHandle oneRows[] = {firstPart, first};
    CHECK(fixture.HasReferrers(main, mainRows));
    CHECK(fixture.HasReferrers(fixture.cells[0].Handle(), {}));
    CHECK(fixture.HasReferrers(fixture.cells[1].Handle(), oneRows));
    {
        ObjectAccessScope scope(fixture.access);
        const Level* level = fixture.Get(main);
        REQUIRE(level != nullptr);
        // WorldSettings(0번)·점수 2·레벨 스크립트가 남는다.
        CHECK(level->Actors().Size() == 3 && level->Actors()[0] == fixture.actors[0]);
        CHECK(!level->LevelScriptActor().IsNull());
        const Level* cell = fixture.Get(fixture.cells[1].Handle());
        REQUIRE(cell != nullptr);
        CHECK(!cell->IsAdopted() && cell->LevelScriptActor().IsNull() &&
              cell->Name().ByteCount() == 0);
    }

    // 셀로 옮긴 Actor는 셀 Level이 붙잡는다.
    CHECK(fixture.ScoreOf(first) == 1);

    // 남은 것을 다시 나눈다.
    fixture.actors.Clear();
    {
        ObjectAccessScope scope(fixture.access);
        REQUIRE(fixture.actors.TryAppend(fixture.Get(main)->Actors()));
    }

    const uint32 again[] = {0, 0, 0, 0};
    const uint32 stays[] = {LevelMainBodyCell};
    const Array<uint32> rest = fixture.ActorCells(again);
    REQUIRE(fixture.Split(1, rest.View(), stays));
    REQUIRE(fixture.cells.Size() == 4);
    CHECK(fixture.HasScores(main, {}));
    CHECK(fixture.HasScores(fixture.cells[3].Handle(), mainScores));
    CHECK(fixture.HasScores(fixture.cells[1].Handle(), oneScores));
    const ObjectHandle lastRows[] = {second};
    const ObjectHandle keptRows[] = {main};
    CHECK(fixture.HasReferrers(fixture.cells[3].Handle(), lastRows));
    CHECK(fixture.HasReferrers(main, keptRows));
    CHECK(fixture.HasPlacements(main, mainPlacements));
}

// 옮길 수 없는 입력은 InvalidArgument이고 level과 cells가 그대로다.
TEST(LevelCellSplit_RefusesBadInput) {
    SplitFixture fixture;
    REQUIRE(fixture.ready);
    const uint32 stay[] = {LevelMainBodyCell, LevelMainBodyCell, LevelMainBodyCell,
                           LevelMainBodyCell};
    const uint32 toCell[] = {0, 0, 0, 0};
    const uint32 beyond[] = {0, 1, 0, 0};
    const uint32 placements[] = {LevelMainBodyCell, LevelMainBodyCell, LevelMainBodyCell};
    const uint32 placedBeyond[] = {LevelMainBodyCell, 1, LevelMainBodyCell};
    const Array<uint32> stayCells = fixture.ActorCells(stay);
    const Array<uint32> moveCells = fixture.ActorCells(toCell);
    const Array<uint32> beyondCells = fixture.ActorCells(beyond);
    const auto refused = [&](Span<const uint32> actors, Span<const uint32> placed) noexcept {
        const int32 scores[] = {1, 2, 3, 4};
        const int32 values[] = {1, 2, 3};
        return fixture.Split(1, actors, placed).Error() == ErrorCode::InvalidArgument &&
               fixture.cells.IsEmpty() && fixture.HasScores(fixture.root.Handle(), scores) &&
               fixture.HasPlacements(fixture.root.Handle(), values);
    };
    CHECK(refused(moveCells.View().Slice(0, moveCells.Size() - 1), placements));
    CHECK(refused(moveCells.View(), Span<const uint32>(placements, PlacementCount - 1)));
    CHECK(refused(beyondCells.View(), placements));
    CHECK(refused(moveCells.View(), placedBeyond));

    // WorldSettings(0번)와 레벨 스크립트는 셀로 갈 수 없다.
    ObjectHandle script;
    {
        ObjectAccessScope scope(fixture.access);
        const Level* level = fixture.Get(fixture.root.Handle());
        REQUIRE(level != nullptr);
        script = level->LevelScriptActor();
    }

    REQUIRE(!script.IsNull());
    for (const ObjectHandle fixed : {fixture.actors[0], script}) {
        Array<uint32> cells = fixture.ActorCells(stay);
        for (usize index = 0; index < cells.Size(); ++index) {
            if (fixture.actors[index] == fixed) {
                cells[index] = 0;
            }
        }

        CHECK(refused(cells.View(), placements));
    }

    // 편입한 Level과 Level이 아닌 객체다.
    Array<RootRef<Level>> cells(fixture.allocator);
    const LevelCellSplit split{1, stayCells.View(), Span<const uint32>(placements)};
    CHECK(SplitLevelForCells(fixture.world->Objects(), fixture.world->Access(), fixture.source,
                             split, cells)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(SplitLevelForCells(fixture.scratch, fixture.access, fixture.actors[1], split, cells)
              .Error() == ErrorCode::TypeMismatch);
    CHECK(cells.IsEmpty());

    // 옮길 것이 없어도 셀 Level은 만든다.
    CHECK(fixture.Split(1, stayCells.View(), placements));
    CHECK(fixture.cells.Size() == 1);
}

// 셀 본문 검증: 셀 Level은 통과하고, WorldSettings와 레벨 스크립트가 있는 Level은 진단마다
// 거절이다.
TEST(LevelCellSplit_CookedCellCheck) {
    SplitFixture fixture;
    REQUIRE(fixture.ready);
    const uint32 toCell[] = {0, 0, LevelMainBodyCell, LevelMainBodyCell};
    const uint32 placements[] = {0, 0, 0};
    const Array<uint32> actorCells = fixture.ActorCells(toCell);
    REQUIRE(fixture.Split(1, actorCells.View(), placements));
    bool passed = false;
    CHECK(fixture.CountDiagnostics(fixture.cells[0].Handle(),
                                   LevelDiagnosticCode::DuplicateWorldSettings, passed) == 0);
    CHECK(passed);
    CHECK(fixture.CountDiagnostics(fixture.root.Handle(),
                                   LevelDiagnosticCode::DuplicateWorldSettings, passed) == 1);
    CHECK(!passed);
    // levelScript 필드와 그 Actor다.
    CHECK(fixture.CountDiagnostics(fixture.root.Handle(), LevelDiagnosticCode::DuplicateLevelScript,
                                   passed) == 2);
    CHECK(!passed);
}

} // namespace rocks::level_cell_split_tests_file
