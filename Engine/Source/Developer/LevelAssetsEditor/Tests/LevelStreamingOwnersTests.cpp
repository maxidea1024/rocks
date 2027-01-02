#include "CookedStreamingLevelTestSupport.h"
#include "LevelCellCookTestSupport.h"
#include "LevelEmbedTestSupport.h"
#include "LevelNavigationTestSupport.h"
#include "LevelStreamingTestSupport.h"
#include "RecordingNavigation.h"

#include <Base/NumericLimits.h>
#include <ContentHashing/DeriveGuid.h>
#include <LevelAssets/LevelInstanceActor.generated.h>
#include <LevelAssets/LevelInstanceSubsystem.h>
#include <LevelAssetsEditor/LevelStreamingOwners.h>
#include <World/Actor.generated.h>
#include <World/World.h>
#include <WorldStreamingEditor/StreamingCellId.h>
#include <WorldTestFixtures/SaveFixture.generated.h>

// 굽기가 atlas를 셀마다 나눌 때 쓰는 셀 목록의 시험이다(Docs/Design/Ignis 14.17.8절): 저장하지 않은
// 편집에서 낸 셀 번호가 저장한 뒤의 쿠킹과 같고, 스트리밍하지 않는 레벨은 비고, 나눌 수 없는 레벨은
// 쿠킹과 같은 오류다.
namespace rocks::level_streaming_owners_tests_file {

using namespace cooked_streaming_level_test;
using namespace level_embed_test;
using world_fixture::SaveActor;
using world_fixture::SaveComponent;
using world_fixture::SavePlacement;

namespace {

constexpr Vec3d NearPoint{100.0, 100.0, 0.0};
constexpr double InstanceAt = 3000.0;
constexpr double PlacementAt = 9100.0;
constexpr int32 NightPriority = 10;

// 배치 하나를 펼친 Actor다.
struct PlacedActor {
    static LevelPlacementMember Of(World&, ObjectHandle actor, void* user) noexcept {
        const PlacedActor& self = *static_cast<const PlacedActor*>(user);
        LevelPlacementMember member;
        if (actor == self.actor) {
            member.instance = self.instance;
            member.first = true;
        }

        return member;
    }

    ObjectHandle actor;
    Guid instance;
};

// scene의 레벨에 배치 하나를 두고, placed.actor를 그 배치가 펼친 Actor로 만든다.
bool Place(DescriptorScene& scene, PlacedActor& placed) noexcept {
    World& world = *scene.world;
    LevelPlacementHooks table;
    table.spawn = &SpawnNone;
    table.memberOf = &PlacedActor::Of;
    table.user = &placed;
    InstancedStruct<> element;
    if (!world.UnbindLevelPlacementHooks(GeneratedType<SavePlacement>::Id()) ||
        !world.BindLevelPlacementHooks(GeneratedType<SavePlacement>::Id(), table) ||
        !element.Emplace<SavePlacement>(scene.env.types, scene.env.allocator)) {
        return false;
    }

    element.Get<SavePlacement>()->instance = placed.instance;
    Array<InstancedStruct<>> placements(scene.env.allocator);
    return placements.TryPushBack(Move(element)) &&
           world.SetLevelPlacements(scene.level, Move(placements)) &&
           world.MoveActorsToList(Span<const ObjectHandle>(&placed.actor, 1),
                                  ActorAdoptList::Spawned);
}

// 편집 World의 주 Level을 나눈 셀이다.
Result<void> List(DescriptorScene& scene, LevelStreamingOwners& owners,
                  LevelStreamingRowSource source = LevelStreamingRowSource::World) noexcept {
    return ListLevelStreamingOwners(scene.env.allocator, *scene.world, scene.level, scene.set,
                                    source, owners);
}

// 쿠킹한 셀 record의 id다. 굽기가 낸 id와 따로, 쿠킹한 값만으로 구한다.
Guid CookedCellId(DescriptorScene& scene, const StreamingCellRecord& record) noexcept {
    Guid id;
    auto read =
        scene.world->WithWorldSettings<WorldSettings>([&](WorldSettings& settings) noexcept {
            StreamingCellPlan plan(scene.env.allocator);
            plan.grid = record.grid;
            plan.spatial = record.spatial;
            plan.placement.hierarchyLevel = record.hierarchyLevel;
            plan.placement.x = record.x;
            plan.placement.y = record.y;
            plan.placement.z = record.z;
            CHECK(plan.layers.TryAppend(record.layers.View()));
            auto made = StreamingCellPlanId(scene.env.allocator, *scene.world->Objects().Names(),
                                            settings.streaming, plan, SourceCellHlodStage);
            CHECK(made);
            if (made) {
                id = made.Value();
            }
        });
    CHECK((read && !(id == Guid{})));
    return id;
}

// 셀 표가 쿠킹한 셀과 칸마다 같은지다.
void CheckSameCells(DescriptorScene& scene, CookedStreamingLevel& level,
                    const LevelStreamingOwners& owners) noexcept {
    REQUIRE(owners.cells.Size() == level.cells.Size());
    usize rows = 0;
    for (usize index = 0; index < owners.cells.Size(); ++index) {
        const LevelStreamingCell& cell = owners.cells[index];
        const StreamingCellRecord& record = level.cells[index];
        CHECK(cell.id == CookedCellId(scene, record));
        CHECK(cell.name.View() == record.name.View());
        CHECK((cell.grid == record.grid && cell.spatial == record.spatial));
        CHECK((cell.cellBounds.min == record.cellMin && cell.cellBounds.max == record.cellMax));
        CHECK((cell.contentBounds.min == record.contentMin &&
               cell.contentBounds.max == record.contentMax));
        REQUIRE(cell.layers.Size() == record.layers.Size());
        for (usize layer = 0; layer < cell.layers.Size(); ++layer) {
            CHECK(cell.layers[layer] == record.layers[layer]);
        }

        rows += cell.rowCount;
    }

    // 셀에 든 행은 모두 Actor 하나나 배치 하나다.
    CHECK(rows == owners.actors.Count() + owners.placements.Count());
}

// owners가 쿠킹한 셀 본문과 정확히 같은지다.
void CheckSameAsCook(CookedStreamingLevel& level, const LevelStreamingOwners& owners) noexcept {
    usize actors = 0;
    usize placements = 0;
    const Array<StreamingCellRecord>& cells = level.cells;
    for (uint32 cell = 0; cell < cells.Size(); ++cell) {
        CellBody body(level.env.allocator);
        CHECK(level.Body(cells[cell], body));
        for (const Guid& actor : body.actors) {
            const uint32* found = owners.actors.Find(actor);
            CHECK((found != nullptr && *found == cell));
        }

        for (const Guid& placement : body.placements) {
            const uint32* found = owners.placements.Find(placement);
            CHECK((found != nullptr && *found == cell));
        }

        actors += body.actors.Size();
        placements += body.placements.Size();
    }

    CHECK((owners.actors.Count() == actors && owners.placements.Count() == placements));
}

} // namespace

TEST(LevelStreamingOwners_MatchTheCook) {
    const Array<uint8> navigationBytes = level_navigation_test::StripNavigation(0.0);
    REQUIRE(!navigationBytes.IsEmpty());
    level_navigation_test::RecordingNavigation navigation;
    PlacedActor placed;
    DescriptorScene scene("level-streaming-owners");
    REQUIRE(scene.ready);
    REQUIRE(EnableStreaming(scene));
    REQUIRE(AddMapLayer(scene, NightId, NightPriority));
    const InnerLevel inner = NewInner(scene, InnerId, "/Game/Maps/Inner");
    REQUIRE(!inner.level.IsNull());
    const ObjectHandle innerActor = SpawnIn<Actor>(scene, inner.level);
    REQUIRE((!innerActor.IsNull() &&
             !scene.AddScene<SaveComponent>(innerActor, NearPoint, true).IsNull() &&
             SaveInner(scene, inner)));
    const Guid innerEntity = scene.world->GetEntityId(innerActor);
    const ObjectHandle nearby = PointActor<SaveActor>(scene, NearPoint);
    const ObjectHandle distant = PointActor<Actor>(scene, Vec3d(5100.0, 200.0, 0.0));
    const ObjectHandle night = PointActor<Actor>(scene, NearPoint);
    const ObjectHandle always = scene.Spawn<Actor>();
    placed.actor = PointActor<Actor>(scene, Vec3d(PlacementAt, 0.0, 0.0));
    REQUIRE((!nearby.IsNull() && !distant.IsNull() && !night.IsNull() && !always.IsNull() &&
             !placed.actor.IsNull()));
    const uint64 layers[] = {NightId};
    REQUIRE(SetLayers(scene, night, layers));
    Transform at;
    at.translation = Vec3d(InstanceAt, 0.0, 0.0);
    const ObjectHandle instance = EmbedAt(scene, scene.level, InnerId, at);
    REQUIRE(!instance.IsNull());
    // Actor와 배치의 Guid가 같아도 섞이지 않는다.
    World& world = *scene.world;
    placed.instance = world.GetEntityId(nearby);
    REQUIRE(Place(scene, placed));
    REQUIRE(level_navigation_test::ExportBytes(navigation, navigationBytes.View()));
    REQUIRE(world.SetNavigationSystem(&navigation));

    LevelStreamingOwners owners(scene.env.allocator);
    REQUIRE(List(scene, owners));
    REQUIRE(scene.Save());
    CellCook cooked(scene.env.allocator);
    REQUIRE(CookMain(scene, cooked, {}));
    CookedStreamingLevel level(scene, cooked, 1);
    REQUIRE(level.asset != nullptr);
    CheckSameAsCook(level, owners);
    CheckSameCells(scene, level, owners);
    CHECK((owners.layerTypes.Size() == 1 && owners.layerTypes[0] == WorldLayerType::Runtime));

    // near·night·embedded·distant의 Actor 넷과 배치 하나다.
    CHECK((owners.actors.Count() == 4 && owners.placements.Count() == 1));
    CHECK(owners.actors.Find(world.GetEntityId(always)) == nullptr);
    CHECK(owners.actors.Find(world.GetEntityId(instance)) == nullptr);
    // 구운 레벨의 Actor는 편집 World에 펼친 인스턴스 안 Actor와 같은 Guid다. 굽기가 이 Guid로
    // 찾는다.
    const Guid embeddedActor = DeriveGuid(
        World::LevelInstanceEntityDomain,
        LevelInstanceSubsystem::DeriveLevelInstanceGuid(world.GetEntityId(instance)), innerEntity);
    const uint32* embeddedCell = owners.actors.Find(embeddedActor);
    REQUIRE(embeddedCell != nullptr);
    CHECK(level.cells[*embeddedCell].x == 3);
    CHECK(owners.actors.Find(world.GetEntityId(placed.actor)) == nullptr);
    const uint32* placement = owners.placements.Find(placed.instance);
    const uint32* actor = owners.actors.Find(placed.instance);
    REQUIRE((placement != nullptr && actor != nullptr));
    CHECK((level.cells[*placement].x == 9 && level.cells[*actor].x == 0));

    // 다시 부르면 지금 상태다.
    REQUIRE(SetSpatial(scene, distant, false));
    REQUIRE(List(scene, owners));
    CHECK(owners.actors.Find(world.GetEntityId(distant)) == nullptr);
    CHECK(owners.actors.Count() == 3);
    REQUIRE(world.SetNavigationSystem(nullptr));
}

// 저장된 행을 쓰면 World의 bounds를 보지 않고 저장한 레벨의 쿠킹과 같은 셀이다. 행을 만들 때 메시를
// 읽지 않은 World(bake-lighting 명령)도 이렇게 쿠킹과 맞는다.
TEST(LevelStreamingOwners_SavedRowsMatchTheCookAfterEdits) {
    DescriptorScene scene("level-streaming-owners-saved");
    REQUIRE(scene.ready);
    REQUIRE(EnableStreaming(scene));
    World& world = *scene.world;
    const ObjectHandle nearby = PointActor<Actor>(scene, NearPoint);
    const ObjectHandle moved = PointActor<Actor>(scene, NearPoint);
    REQUIRE((!nearby.IsNull() && !moved.IsNull()));
    // 안쪽 레벨의 행과 인스턴스 행도 저장된 것을 쓴다.
    const InnerLevel inner = NewInner(scene, InnerId, "/Game/Maps/Inner");
    REQUIRE(!inner.level.IsNull());
    const ObjectHandle innerActor = SpawnIn<Actor>(scene, inner.level);
    REQUIRE((!innerActor.IsNull() &&
             !scene.AddScene<SaveComponent>(innerActor, NearPoint, true).IsNull() &&
             SaveInner(scene, inner)));
    Transform at;
    at.translation = Vec3d(InstanceAt, 0.0, 0.0);
    REQUIRE(!EmbedAt(scene, scene.level, InnerId, at).IsNull());
    REQUIRE(scene.Save());
    CellCook cooked(scene.env.allocator);
    REQUIRE(CookMain(scene, cooked, {}));
    CookedStreamingLevel level(scene, cooked, 1);
    REQUIRE(level.asset != nullptr);

    // 저장하지 않고 옮긴다. World의 행은 새 자리를 보고, 저장된 행은 그대로다.
    auto placed = world.With<Actor>(moved, [](Actor& actor) noexcept {
        return actor.SetActorLocation(Vec3d(5100.0, 200.0, 0.0));
    });
    REQUIRE(placed);
    LevelStreamingOwners edited(scene.env.allocator);
    REQUIRE(List(scene, edited));
    LevelStreamingOwners saved(scene.env.allocator);
    REQUIRE(List(scene, saved, LevelStreamingRowSource::SavedLevel));
    CheckSameAsCook(level, saved);
    CheckSameCells(scene, level, saved);
    CHECK(saved.actors.Count() == 3);
    const auto cellOf = [&world](const LevelStreamingOwners& owners, ObjectHandle actor) noexcept {
        const uint32* cell = owners.actors.Find(world.GetEntityId(actor));
        CHECK(cell != nullptr);
        return cell != nullptr ? *cell : NumericLimits<uint32>::Max();
    };
    CHECK(cellOf(saved, moved) == cellOf(saved, nearby));
    CHECK(cellOf(edited, moved) != cellOf(edited, nearby));

    // 행이 없는 Actor가 생기면 쿠킹처럼 낡은 저장이다.
    REQUIRE(!PointActor<Actor>(scene, NearPoint).IsNull());
    auto stale = List(scene, saved, LevelStreamingRowSource::SavedLevel);
    CHECK((!stale && stale.Error() == ErrorCode::CorruptData && saved.actors.Count() == 0));
    CHECK((List(scene, edited) && edited.actors.Count() == 4));
}

// 셀 id는 든 것이 바뀌거나 다른 셀이 생겨 번호가 밀려도 그대로이고, 행의 해시는 든 것을 따른다.
TEST(LevelStreamingOwners_CellIdsOutliveTheirContents) {
    DescriptorScene scene("level-streaming-owners-ids");
    REQUIRE(scene.ready);
    REQUIRE(EnableStreaming(scene));
    World& world = *scene.world;
    const ObjectHandle middle = PointActor<Actor>(scene, Vec3d(5100.0, 200.0, 0.0));
    REQUIRE(!middle.IsNull());
    const auto cellOf = [&](const LevelStreamingOwners& owners) noexcept {
        const uint32* cell = owners.actors.Find(world.GetEntityId(middle));
        CHECK((cell != nullptr && *cell < owners.cells.Size()));
        return cell != nullptr ? *cell : 0u;
    };
    LevelStreamingOwners before(scene.env.allocator);
    REQUIRE(List(scene, before));
    LevelStreamingOwners again(scene.env.allocator);
    REQUIRE(List(scene, again));
    REQUIRE((before.cells.Size() == 1 && again.cells.Size() == 1));
    CHECK((again.cells[0].id == before.cells[0].id && again.cells[0].rows == before.cells[0].rows));

    // 앞 칸에 Actor가 생겨 번호가 밀린다.
    REQUIRE(!PointActor<Actor>(scene, NearPoint).IsNull());
    LevelStreamingOwners shifted(scene.env.allocator);
    REQUIRE(List(scene, shifted));
    REQUIRE(shifted.cells.Size() == 2);
    CHECK(cellOf(shifted) != cellOf(before));
    CHECK(shifted.cells[cellOf(shifted)].id == before.cells[0].id);
    CHECK(shifted.cells[cellOf(shifted)].rows == before.cells[0].rows);
    CHECK(!(shifted.cells[0].id == shifted.cells[1].id));

    // 같은 칸 안에서 옮긴다.
    REQUIRE(world.With<Actor>(middle, [](Actor& actor) noexcept {
        return actor.SetActorLocation(Vec3d(5200.0, 200.0, 0.0));
    }));
    LevelStreamingOwners moved(scene.env.allocator);
    REQUIRE(List(scene, moved));
    REQUIRE(moved.cells.Size() == 2);
    CHECK(moved.cells[cellOf(moved)].id == before.cells[0].id);
    CHECK(!(moved.cells[cellOf(moved)].rows == before.cells[0].rows));
}

TEST(LevelStreamingOwners_RefusalsAndPlainLevels) {
    DescriptorScene scene("level-streaming-owners-refusals");
    REQUIRE(scene.ready);
    World& world = *scene.world;
    const InnerLevel other = NewInner(scene, InnerId, "/Game/Maps/Inner");
    REQUIRE(!other.level.IsNull());
    const ObjectHandle nearby = PointActor<Actor>(scene, NearPoint);
    REQUIRE(!nearby.IsNull());
    LevelStreamingOwners owners(scene.env.allocator);
    const auto list = [&](ObjectHandle level) noexcept {
        const Guid old{1, 1};
        CHECK((owners.actors.InsertOrAssign(old, 7) && owners.placements.InsertOrAssign(old, 7)));
        LevelStreamingCell oldCell(scene.env.allocator);
        oldCell.id = old;
        CHECK((owners.cells.TryPushBack(Move(oldCell)) &&
               owners.layerTypes.TryPushBack(WorldLayerType::Editor)));
        auto listed = ListLevelStreamingOwners(scene.env.allocator, world, level, scene.set,
                                               LevelStreamingRowSource::World, owners);
        // 앞 결과는 성공해도 실패해도 남지 않는다.
        CHECK((owners.actors.Find(old) == nullptr && owners.placements.Count() == 0));
        CHECK(owners.layerTypes.IsEmpty());
        for (const LevelStreamingCell& cell : owners.cells) {
            CHECK(!(cell.id == old));
        }

        return listed ? ErrorCode::None : listed.Error();
    };

    // 스트리밍을 켜지 않았다.
    CHECK((list(scene.level) == ErrorCode::None && owners.actors.Count() == 0));
    REQUIRE(EnableStreaming(scene));
    CHECK((list(scene.level) == ErrorCode::None && owners.actors.Count() == 1));
    CHECK((list(other.level) == ErrorCode::InvalidArgument && owners.actors.Count() == 0));
    CHECK((list({}) == ErrorCode::InvalidArgument && owners.actors.Count() == 0));
    // 층이 아닌 에셋을 층으로 쓴다.
    REQUIRE(AddMapLayer(scene, InnerId, NightPriority));
    CHECK((list(scene.level) == ErrorCode::TypeMismatch && owners.actors.Count() == 0));
}

} // namespace rocks::level_streaming_owners_tests_file
