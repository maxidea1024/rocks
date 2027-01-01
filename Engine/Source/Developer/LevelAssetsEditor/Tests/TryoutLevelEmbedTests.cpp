#include "CookedLevelTestSupport.h"
#include "CookedStreamingLevelTestSupport.h"
#include "LevelCellCookTestSupport.h"
#include "LevelEmbedTestSupport.h"
#include "LevelStreamingTestSupport.h"
#include "TryoutCellsTestSupport.h"

#include <Base/InitializerList.h>
#include <ContentHashing/DeriveGuid.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssets/LevelInstanceActor.generated.h>
#include <LevelAssets/LevelInstanceSubsystem.h>
#include <LevelAssetsEditor/TryoutLevelCells.h>
#include <LevelAssetsEditor/TryoutLevelCopy.h>
#include <Object/NativeEditData.h>
#include <World/Actor.generated.h>
#include <World/LevelScript.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <WorldTestFixtures/LevelScriptFixture.generated.h>
#include <WorldTestFixtures/NativeEditDataFixture.generated.h>
#include <WorldTestFixtures/SaveFixture.generated.h>
#include <string.h>

// Tryout 셀이 Embedded 레벨 인스턴스의 안쪽 레벨을 굽는 시험이다(Docs/Design/WorldStreaming 3.8절
// 11): 나눈 셀이 쿠킹과 같고, 안쪽 Actor가 자기 셀에서 쿠킹과 같은 Entity ID로 나오고, 안쪽 레벨의
// native 데이터가 따라가고, 뜬 뒤에 저장한 안쪽 레벨은 섞이지 않고, 구울 수 없는 레벨은 쿠킹과 같은
// 오류로 멈추고, 스트리밍을 켜지 않은 레벨은 굽지 않는다.
namespace rocks::tryout_level_embed_tests_file {

using namespace cooked_streaming_level_test;
using namespace level_cell_cook_test;
using namespace level_embed_test;
using namespace level_streaming_test;
using namespace tryout_cells_test;
using world_fixture::LinkedLevelScript;
using world_fixture::NativePayloadComponent;
using world_fixture::NativePayloadPoison;
using world_fixture::SaveActor;
using world_fixture::SaveComponent;

namespace {

constexpr int32 SavedScore = 7;
constexpr int32 LaterScore = 8;
constexpr uint8 InnerPayload[] = {4, 2};
constexpr uint8 MainPayload[] = {9};
constexpr uint8 PoisonPayload[] = {NativePayloadPoison, 1};
constexpr Vec3d InnerPoint{100.0, 100.0, 0.0};
constexpr Vec3d StandaloneExtent{10.0, 20.0, 30.0};
// 안쪽 레벨에 없는 Entity다.
constexpr Guid MissingEntity{0x54525945ull, 0x1ull};

Transform MoveTo(double x) noexcept {
    Transform at;
    at.translation = Vec3d(x, 0.0, 0.0);
    return at;
}

Guid Wrapped(const Guid& instance, const Guid& local) noexcept {
    return DeriveGuid(World::LevelInstanceEntityDomain,
                      LevelInstanceSubsystem::DeriveLevelInstanceGuid(instance), local);
}

template <class T>
ObjectHandle PointIn(DescriptorScene& scene, ObjectHandle level, const Vec3d& location) noexcept {
    const ObjectHandle actor = SpawnIn<T>(scene, level);
    return !actor.IsNull() && !scene.AddScene<SaveComponent>(actor, location, true).IsNull()
               ? actor
               : ObjectHandle{};
}

// Tryout World에서 instance로 구운 edit Actor다.
ObjectHandle Embedded(TryoutCellsScene& tryout, ObjectHandle instance,
                      ObjectHandle actor) noexcept {
    World& edit = *tryout.scene.world;
    return tryout.host.world->FindActorByEntityId(
        Wrapped(edit.GetEntityId(instance), edit.GetEntityId(actor)));
}

// actor의 NativePayloadComponent가 Tryout 용도로 한 번 읽은 payload가 expected인지다.
bool HasActorPayload(World& world, ObjectHandle actor, Span<const uint8> expected) noexcept {
    ObjectHandle found;
    (void)world.With<Actor>(actor, [&](Actor& value) noexcept {
        for (const ObjectHandle component : value.Components()) {
            if (world.With<NativePayloadComponent>(component,
                                                   [](NativePayloadComponent&) noexcept {})) {
                found = component;
            }
        }
    });
    return Done(
        world.With<NativePayloadComponent>(found, [&](NativePayloadComponent& value) noexcept {
            return value.reads == 1 && value.readPurpose == NativeEditDataPurpose::Tryout &&
                   value.payload.Size() == expected.Size() &&
                   (expected.Size() == 0 ||
                    memcmp(value.payload.Data(), expected.Data(), expected.Size()) == 0);
        }));
}

} // namespace

// 저장하지 않은 바깥 편집까지 뜬 셀이, 저장한 뒤의 쿠킹과 같다(중첩과 두 인스턴스). 안쪽 Actor는
// 셀을 편입하면 쿠킹과 같은 Entity ID와 자리로 나온다. 인스턴스 Actor는 없다.
TEST(TryoutLevelEmbed_MatchesTheCook) {
    TryoutCellsScene tryout("tryout-embed-cook");
    REQUIRE(tryout.ready);
    DescriptorScene& scene = tryout.scene;
    REQUIRE(EnableStreaming(scene));
    const InnerLevel nested = NewInner(scene, NestedId, "/Game/Maps/Nested");
    const InnerLevel inner = NewInner(scene, InnerId, "/Game/Maps/Inner");
    REQUIRE(!nested.level.IsNull() && !inner.level.IsNull());
    REQUIRE(!PointIn<Actor>(scene, nested.level, InnerPoint).IsNull() && SaveInner(scene, nested));
    const ObjectHandle actor = PointIn<SaveActor>(scene, inner.level, InnerPoint);
    const ObjectHandle always = SpawnIn<SaveActor>(scene, inner.level);
    const ObjectHandle innerInstance = EmbedAt(scene, inner.level, NestedId, MoveTo(1000.0));
    REQUIRE(!actor.IsNull() && !always.IsNull() && !innerInstance.IsNull() &&
            SaveInner(scene, inner));
    const ObjectHandle own = PointActor<Actor>(scene, InnerPoint);
    const ObjectHandle first = EmbedAt(scene, scene.level, InnerId, MoveTo(3000.0));
    const ObjectHandle second = EmbedAt(scene, scene.level, InnerId, MoveTo(6000.0));
    REQUIRE(!own.IsNull() && !first.IsNull() && !second.IsNull());

    REQUIRE(tryout.Encode());
    // 안쪽 레벨에만 있는 타입도 클래스 목록에 든다.
    CHECK(tryout.body.classTypes.Contains(GeneratedType<SaveActor>::Id()));
    CHECK(tryout.body.classTypes.Contains(GeneratedType<SaveComponent>::Id()));
    // 합친 인스턴스는 중첩까지 넷이다. 구운 볼륨을 이 Guid로 찾는다.
    const Array<Guid>& embedded = tryout.body.streaming.embeddedInstances;
    CHECK(embedded.Size() == 4);
    for (const ObjectHandle instance : {first, second}) {
        const Guid entity = scene.world->GetEntityId(instance);
        const Guid nestedEntity = Wrapped(entity, scene.world->GetEntityId(innerInstance));
        CHECK(embedded.Contains(LevelInstanceSubsystem::DeriveLevelInstanceGuid(entity)));
        CHECK(embedded.Contains(LevelInstanceSubsystem::DeriveLevelInstanceGuid(nestedEntity)));
    }

    REQUIRE(tryout.OpenMap());
    REQUIRE(scene.Save());
    CellCook cooked(scene.env.allocator);
    REQUIRE(CookMain(scene, cooked, {}));
    const CookedStreamingLevel level(scene, cooked, 1);
    REQUIRE(level.asset != nullptr);
    // own, 인스턴스마다 안쪽 셀과 중첩 셀이다.
    REQUIRE(level.asset->streamingCells.Size() == 5);
    REQUIRE(tryout.cells.records.Size() == 5);
    for (usize index = 0; index < 5; ++index) {
        CHECK(SameCell(tryout.cells.records[index], level.asset->streamingCells[index]));
    }

    World& world = *tryout.host.world;
    CHECK(tryout.report.adopted.failedActors == 0);
    for (const ObjectHandle instance : {first, second}) {
        CHECK(!Embedded(tryout, instance, always).IsNull());
        CHECK(Embedded(tryout, instance, actor).IsNull());
        CHECK(tryout.Copied(instance).IsNull());
    }

    REQUIRE(!tryout.OpenCell(tryout.CellAt(6)).IsNull());
    const ObjectHandle moved = Embedded(tryout, second, actor);
    REQUIRE(!moved.IsNull());
    CHECK(Embedded(tryout, first, actor).IsNull());
    CHECK(Done(world.With<Actor>(moved, [&](Actor& value) noexcept {
        return Done(
            world.With<SceneComponent>(value.RootComponent(), [](SceneComponent& root) noexcept {
                return root.RelativeTransform().translation == Vec3d(6100.0, 100.0, 0.0);
            }));
    })));
}

// 안쪽 레벨의 저장한 native 데이터가 Tryout 용도로 자기 본문과 함께 읽힌다. 바깥 노드는 그대로이고,
// 인스턴스 Actor의 노드는 사라진다. 읽지 못한 행은 셀을 막지 않는다.
TEST(TryoutLevelEmbed_NativeData) {
    TryoutCellsScene tryout("tryout-embed-native");
    REQUIRE(tryout.ready);
    DescriptorScene& scene = tryout.scene;
    REQUIRE(EnableStreaming(scene));
    World& edit = *scene.world;
    const InnerLevel inner = NewInner(scene, InnerId, "/Game/Maps/Inner");
    REQUIRE(!inner.level.IsNull());
    const ObjectHandle streamed = PointIn<Actor>(scene, inner.level, InnerPoint);
    const ObjectHandle resident = SpawnIn<Actor>(scene, inner.level);
    const ObjectHandle broken = PointIn<Actor>(scene, inner.level, InnerPoint);
    REQUIRE(!streamed.IsNull() && !resident.IsNull() && !broken.IsNull());
    REQUIRE(!AddPayloadTo(edit, streamed, InnerPayload).IsNull() &&
            !AddPayloadTo(edit, resident, InnerPayload).IsNull() &&
            !AddPayloadTo(edit, broken, PoisonPayload).IsNull());
    REQUIRE(SaveInner(scene, inner));
    const ObjectHandle always = scene.Spawn<Actor>();
    const ObjectHandle instance = EmbedAt(scene, scene.level, InnerId, MoveTo(1000.0));
    REQUIRE(!always.IsNull() && !instance.IsNull());
    const ObjectHandle mainPayload = AddPayloadTo(edit, always, MainPayload);
    REQUIRE(!mainPayload.IsNull() && !AddPayloadTo(edit, instance, MainPayload).IsNull());

    REQUIRE(tryout.Encode());
    // always, streamed, resident다.
    REQUIRE(tryout.body.nativeNodes.Size() == 3 && tryout.body.nativeData.Size() == 3);
    REQUIRE(tryout.OpenMap());
    CHECK(tryout.report.nativeDataNodes == 2);
    CHECK(tryout.report.nativeDataError == ErrorCode::None);
    CHECK(HasPayload(tryout, mainPayload, tryout.report.adopted.level, MainPayload));
    World& world = *tryout.host.world;
    CHECK(HasActorPayload(world, Embedded(tryout, instance, resident), InnerPayload));
    REQUIRE(tryout.cells.records.Size() == 1);
    REQUIRE(!tryout.OpenCell(0).IsNull());
    CHECK(HasActorPayload(world, Embedded(tryout, instance, streamed), InnerPayload));
    CHECK(!Embedded(tryout, instance, broken).IsNull());
}

// 안쪽 레벨은 뜰 때의 저장 상태다. 저장하지 않은 안쪽 편집은 보이지 않고, 뜬 뒤에 저장해도 셀은
// 그대로다. 다시 떠야 바뀐다. 다시 나눠도(Sparks reload) 셀이 같다.
TEST(TryoutLevelEmbed_UsesSavedInnerLevel) {
    TryoutCellsScene tryout("tryout-embed-snapshot");
    REQUIRE(tryout.ready);
    DescriptorScene& scene = tryout.scene;
    REQUIRE(EnableStreaming(scene));
    const InnerLevel inner = NewInner(scene, InnerId, "/Game/Maps/Inner");
    REQUIRE(!inner.level.IsNull());
    const ObjectHandle actor = PointIn<SaveActor>(scene, inner.level, InnerPoint);
    REQUIRE(!actor.IsNull() && SetScore(*scene.world, actor, SavedScore) &&
            SaveInner(scene, inner));
    REQUIRE(SetScore(*scene.world, actor, LaterScore));
    const ObjectHandle instance = EmbedAt(scene, scene.level, InnerId, MoveTo(1000.0));
    REQUIRE(!instance.IsNull());
    REQUIRE(tryout.Encode());
    REQUIRE(SaveInner(scene, inner));

    REQUIRE(tryout.OpenMap());
    REQUIRE(tryout.cells.records.Size() == 1);
    World& world = *tryout.host.world;
    for (uint32 round = 0; round < 2; ++round) {
        const ObjectHandle level = tryout.OpenCell(0);
        REQUIRE(!level.IsNull());
        CHECK(ScoreOf(world, Embedded(tryout, instance, actor)) == SavedScore);
        REQUIRE(world.DestroyLevel(level));
        REQUIRE(world.Settle());
        REQUIRE(RefreshTryoutCells(tryout.host.allocator, world, tryout.body, tryout.cells));
    }

    REQUIRE(tryout.Encode());
    REQUIRE(RefreshTryoutCells(tryout.host.allocator, world, tryout.body, tryout.cells));
    REQUIRE(!tryout.OpenCell(0).IsNull());
    CHECK(ScoreOf(world, Embedded(tryout, instance, actor)) == LaterScore);
}

// 바깥 레벨 스크립트와 Actor가 굽는 인스턴스를 SoftEntityId로 가리키면 쿠킹처럼 비운다. 다른
// Actor를 가리키는 값은 그대로다.
TEST(TryoutLevelEmbed_ClearsLinksToInstances) {
    TryoutCellsScene tryout("tryout-embed-links");
    REQUIRE(tryout.ready);
    DescriptorScene& scene = tryout.scene;
    REQUIRE(EnableStreaming(scene));
    World& edit = *scene.world;
    const InnerLevel inner = NewInner(scene, InnerId, "/Game/Maps/Inner");
    REQUIRE(!inner.level.IsNull());
    REQUIRE(!PointIn<Actor>(scene, inner.level, InnerPoint).IsNull() && SaveInner(scene, inner));
    const ObjectHandle instance = EmbedAt(scene, scene.level, InnerId, MoveTo(1000.0));
    const ObjectHandle toInstance = scene.Spawn<SaveActor>();
    const ObjectHandle toActor = scene.Spawn<SaveActor>();
    REQUIRE(!instance.IsNull() && !toInstance.IsNull() && !toActor.IsNull());
    const auto link = [&edit](ObjectHandle from, ObjectHandle to) noexcept {
        const Guid entity = edit.GetEntityId(to);
        return edit
            .With<SaveActor>(from, [&](SaveActor& value) noexcept { value.target.entity = entity; })
            .IsOk();
    };
    REQUIRE(link(toInstance, instance) && link(toActor, toInstance));
    auto script = edit.SetLevelScript(scene.level, ClassRef<LevelScript>::Of<LinkedLevelScript>());
    REQUIRE(script);
    const Guid linked = edit.GetEntityId(instance);
    REQUIRE(edit.With<LinkedLevelScript>(
        script.Value(), [&](LinkedLevelScript& value) noexcept { value.target.entity = linked; }));

    REQUIRE(tryout.Encode());
    REQUIRE(tryout.OpenMap());
    World& world = *tryout.host.world;
    const auto targetOf = [&world](ObjectHandle actor) noexcept {
        auto target = world.With<SaveActor>(
            actor, [](SaveActor& value) noexcept { return value.target.entity; });
        return target ? target.Value() : MissingEntity;
    };
    CHECK(targetOf(tryout.Copied(toInstance)) == Guid{});
    CHECK(targetOf(tryout.Copied(toActor)) == edit.GetEntityId(toInstance));
    auto scripted = world.With<LinkedLevelScript>(
        world.GetLevelScript(world.MainLevel()),
        [](LinkedLevelScript& value) noexcept { return value.target.entity; });
    REQUIRE(scripted);
    CHECK(scripted.Value() == Guid{});

    // 쿠킹도 멈추지 않는다.
    REQUIRE(scene.Save());
    CellCook cooked(scene.env.allocator);
    CHECK(CookMain(scene, cooked, {}));
}

// 대상 객체가 없는 안쪽 componentData 행은 쿠킹을 멈추지만 Tryout은 그 행만 뺀다.
TEST(TryoutLevelEmbed_SkipsOrphanRows) {
    TryoutCellsScene tryout("tryout-embed-orphan");
    REQUIRE(tryout.ready);
    DescriptorScene& scene = tryout.scene;
    REQUIRE(EnableStreaming(scene));
    const InnerLevel inner = NewInner(scene, InnerId, "/Game/Maps/Inner");
    REQUIRE(!inner.level.IsNull());
    const ObjectHandle resident = SpawnIn<Actor>(scene, inner.level);
    REQUIRE(!resident.IsNull() && !AddPayloadTo(*scene.world, resident, InnerPayload).IsNull() &&
            SaveInner(scene, inner));
    {
        auto borrowed = scene.set.Registry().ResolveForWrite<LevelAsset>(
            scene.set.Access(), RepresentativeOf(scene.set, InnerId));
        REQUIRE(borrowed);
        auto level = borrowed.Value().Get();
        REQUIRE(level && level.Value()->componentData.Size() == 1);
        level.Value()->componentData[0].entity = MissingEntity;
    }

    const ObjectHandle instance = EmbedAt(scene, scene.level, InnerId, MoveTo(1000.0));
    REQUIRE(!instance.IsNull());
    REQUIRE(tryout.Encode());
    CHECK(tryout.body.nativeNodes.IsEmpty() && tryout.body.nativeData.IsEmpty());
    REQUIRE(tryout.OpenMap());
    CHECK(!Embedded(tryout, instance, resident).IsNull());
}

// 안쪽 레벨을 읽으려고 연 패키지는 뜬 뒤 닫혀 있다. 그래서 다음에 뜰 때 새 저장을 읽는다.
TEST(TryoutLevelEmbed_ClosesWhatItOpened) {
    TryoutCellsScene tryout("tryout-embed-close");
    REQUIRE(tryout.ready);
    DescriptorScene& scene = tryout.scene;
    REQUIRE(EnableStreaming(scene));
    const InnerLevel inner = NewInner(scene, InnerId, "/Game/Maps/Inner");
    REQUIRE(!inner.level.IsNull());
    const ObjectHandle resident = SpawnIn<Actor>(scene, inner.level);
    const ObjectHandle instance = EmbedAt(scene, scene.level, InnerId, MoveTo(1000.0));
    REQUIRE(!resident.IsNull() && !instance.IsNull() && SaveInner(scene, inner));
    REQUIRE(scene.set.Close(FixedId(InnerId)));
    const usize before = scene.set.Count();
    REQUIRE(tryout.Encode());
    CHECK(scene.set.Count() == before);
    CHECK(scene.set.Find(FixedId(InnerId)) == nullptr);
    REQUIRE(tryout.OpenMap());
    CHECK(!Embedded(tryout, instance, resident).IsNull());
}

// 따로 읽는 인스턴스만 있는 레벨도 행 상자를 안쪽 레벨의 크기로 바꾼다. 굽는 인스턴스가 함께 있어도
// 같고, 인스턴스 Actor는 남는다.
TEST(TryoutLevelEmbed_WidensStandaloneInstances) {
    TryoutCellsScene tryout("tryout-embed-standalone");
    REQUIRE(tryout.ready);
    DescriptorScene& scene = tryout.scene;
    REQUIRE(EnableStreaming(scene));
    const InnerLevel inner = NewInner(scene, InnerId, "/Game/Maps/Inner");
    REQUIRE(!inner.level.IsNull());
    const ObjectHandle resident = SpawnIn<Actor>(scene, inner.level);
    REQUIRE(!resident.IsNull() &&
            !scene.AddBox(resident, InnerPoint, StandaloneExtent, true).IsNull() &&
            SaveInner(scene, inner));
    const ObjectHandle instance = StandaloneAt(scene, scene.level, InnerId, MoveTo(3000.0));
    REQUIRE(!instance.IsNull());
    const Guid entity = scene.world->GetEntityId(instance);
    const auto widened = [&tryout, &entity]() noexcept {
        const Vec3d low = Vec3d(3000.0, 0.0, 0.0) + InnerPoint - StandaloneExtent;
        const Vec3d high = Vec3d(3000.0, 0.0, 0.0) + InnerPoint + StandaloneExtent;
        usize count = 0;
        for (const StreamingActorDescriptor& row : tryout.body.streaming.descriptors) {
            count += row.entity == entity && row.boundsMin == low && row.boundsMax == high ? 1 : 0;
        }

        return count == 1;
    };
    REQUIRE(tryout.Encode());
    CHECK(widened());
    REQUIRE(!EmbedAt(scene, scene.level, InnerId, MoveTo(6000.0)).IsNull());
    REQUIRE(tryout.Encode());
    CHECK(widened());
    REQUIRE(tryout.OpenMap());
    const uint32 cell = tryout.CellAt(3);
    REQUIRE(cell < tryout.cells.records.Size() && !tryout.OpenCell(cell).IsNull());
    CHECK(!tryout.Copied(instance).IsNull());
}

// 구울 수 없는 레벨은 쿠킹과 같은 오류로 멈추고 본문을 바꾸지 않는다. 스트리밍을 켜지 않은 레벨은
// 인스턴스 Actor를 그대로 둔다.
TEST(TryoutLevelEmbed_RefusalsAndOtherLevels) {
    TryoutCellsScene tryout("tryout-embed-refusals");
    REQUIRE(tryout.ready);
    DescriptorScene& scene = tryout.scene;
    const InnerLevel inner = NewInner(scene, InnerId, "/Game/Maps/Inner");
    REQUIRE(!inner.level.IsNull() && Embed(scene, inner.level, MainId) && SaveInner(scene, inner));
    const ObjectHandle instance = EmbedAt(scene, scene.level, InnerId, MoveTo(1000.0));
    REQUIRE(!instance.IsNull());
    REQUIRE(tryout.Encode());
    CHECK(!tryout.body.streaming.enabled);
    REQUIRE(AdoptTryoutLevel(tryout.host.allocator, *tryout.host.world, tryout.body, nullptr));
    CHECK(!tryout.Copied(instance).IsNull());

    REQUIRE(EnableStreaming(scene));
    TryoutLevelBody plain(scene.env.allocator);
    REQUIRE(SyncLevelsForTryout(*scene.world));
    REQUIRE(EncodeLevelForTryout(scene.env.allocator, *scene.world, scene.level, plain));
    CHECK(tryout.Encode().Error() == ErrorCode::InvalidArgument);
    CHECK(!tryout.body.streaming.enabled && tryout.body.streaming.descriptors.IsEmpty());
    REQUIRE(tryout.body.bytes.Size() == plain.bytes.Size());
    CHECK(memcmp(tryout.body.bytes.Data(), plain.bytes.Data(), plain.bytes.Size()) == 0);
    CHECK(tryout.body.actorCount == plain.actorCount);
    CHECK(tryout.body.types.Size() == plain.types.Size());
    CHECK(tryout.body.nativeNodes.Size() == plain.nativeNodes.Size());
    REQUIRE(scene.Save());
    CellCook cooked(scene.env.allocator);
    CHECK(CookMain(scene, cooked, {}).Error() == ErrorCode::InvalidArgument);
}

} // namespace rocks::tryout_level_embed_tests_file
