#include "SmartObjectParameterSeatScene.h"

#include <AiTestFixtures/AiTestFixtures.module.generated.h>
#include <AiTestFixtures/TestTagOwnerActor.generated.h>
#include <AiTestFixtures/TestTagOwnerActor.h>
#include <Ai/AiModule.h>
#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Object/TypeRegistry.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <SmartObjects/Conditions/MatchActorTagsCondition.generated.h>
#include <SmartObjects/Conditions/MatchActorTagsCondition.h>
#include <SmartObjects/SmartObjectCollection.generated.h>
#include <SmartObjects/SmartObjectCollection.h>
#include <SmartObjects/SmartObjectCollectionComponent.generated.h>
#include <SmartObjects/SmartObjectCollectionComponent.h>
#include <SmartObjects/SmartObjectsModule.h>
#include <SmartObjectsTestFixtures/SmartObjectsTestFixtures.module.generated.h>
#include <SmartObjectsTestFixtures/TestEditorSmartObjectComponent.generated.h>
#include <SmartObjectsTestFixtures/TestEditorSmartObjectComponent.h>
#include <World/Level.generated.h>
#include <World/Level.h>
#include <World/World.h>
#include <World/WorldCreationPermit.h>
#include <WorldConditionsTestFixtures/WorldConditionsTestFixtures.module.generated.h>
#include <WorldTestFixtures/EditorOnlyFixture.generated.h>
#include <WorldTestFixtures/EditorOnlyFixture.h>
#include <WorldTestFixtures/SaveFixture.generated.h>
#include <WorldTestFixtures/SaveFixture.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

#if ROCKS_WITH_EDITOR_DATA

// 레벨이 언로드돼도 남는 객체다(Docs/Design/SmartObject 7.4절). 레벨 본문을 저장해 두고 편입하고
// 없애는 것으로 스트리밍을 흉내 낸다.
namespace rocks::test {

namespace smart_object_collection_tests_file {

namespace {

using namespace smart_object_test;
using ai_fixture::TestTagOwnerActor;
using Change = SmartObjectChangeReason;

constexpr uint64 MissingDefinition = 0x534d4fff;
constexpr double Around = 10000.0;
constexpr double PlaceTolerance = 1.0e-6;
const Vec3d BenchPlace(300.0, 20.0, 0.0);
const Vec3d MovedPlace(400.0, -20.0, 5.0);

constexpr Guid EntityOf(uint64 number) noexcept {
    constexpr uint64 High = 0x534d4f454e54; // "SMOENT"
    return Guid{High, number};
}

constexpr uint64 CollectionNumber = 100;

// 레벨에 놓을 벤치 하나다.
struct Bench {
    uint64 number = 1;
    Vec3d place;
    bool collected = true;
    uint64 definition = DefinitionScene::DefinitionId;
    // 0이 아니면 매개변수 Marker를 이 값으로 바꾼다.
    int64 marker = 0;
    // 정의 에셋 안의 하위 객체 경로다.
    StringView part = {};
};

bool SamePlace(const Transform& value, const Vec3d& place) noexcept {
    return DistanceSquared(value.translation, place) <= PlaceTolerance * PlaceTolerance;
}

Result<void> RegisterTagOwner(ModuleRegistration& modules) noexcept {
    return generated::AiTestFixtures::RegisterModuleTypes(modules);
}

// body를 target의 레벨로 편입한다. 실패하면 빈 값이다.
ObjectHandle AdoptBody(World& target, Allocator& allocator, const Array<uint8>& body,
                       LevelAdoptOptions options = {}) noexcept {
    auto permit = target.BeginExternalCreation();
    if (!permit) {
        return {};
    }

    ObjectGraphLoadOptions load;
    load.worldOnlyCreationKey = permit.Value().CreationKey();
    auto root = LoadObjectGraph(allocator, target.Objects(), target.Objects().Types(),
                                target.Access(), body.View(), load);
    if (!root) {
        return {};
    }

    auto adopted = target.AdoptLevel(Move(root.Value()), Move(options));
    return adopted && adopted.Value().failedActors == 0 ? adopted.Value().level : ObjectHandle{};
}

// 두 Actor를 배치 하나로 묶는다. 첫 Actor가 배치를 나타낸다.
struct PlacementOfTwo {
    static LevelPlacementMember Of(World&, ObjectHandle actor, void* user) noexcept {
        const auto& placed = *static_cast<const PlacementOfTwo*>(user);
        LevelPlacementMember member;
        if (actor == placed.first || actor == placed.second) {
            member.instance = Guid{0x534d4f504c41, 1}; // "SMOPLA"
            member.first = actor == placed.first;
        }

        return member;
    }

    static Result<uint32> Spawn(World&, ObjectHandle, Span<const uint32>, void*) noexcept {
        return Result<uint32>::Success(0);
    }

    ObjectHandle first;
    ObjectHandle second;
};

// 레벨을 만들어 저장하는 편집 World다. 놀이 중인 World에 놓은 Actor는 저장에서 빠진다.
struct EditScene {
    EditScene() noexcept : types(allocator), modules(types, allocator) {
        WorldDesc desc;
        desc.name = "CollectionEdit";
        desc.context = {0x534d4f45444954ull, 1}; // "SMOEDIT"
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        desc.kind = WorldKind::Editor;
        if (!RegisterSmartObjectsTypes(modules) || !RegisterAiTypes(modules) ||
            !generated::AiTestFixtures::RegisterModuleTypes(modules) ||
            !generated::WorldTestFixtures::RegisterModuleTypes(modules) ||
            !generated::WorldConditionsTestFixtures::RegisterModuleTypes(modules) ||
            !generated::SmartObjectsTestFixtures::RegisterModuleTypes(modules)) {
            return;
        }

        auto made = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (made && made.Value()->Initialize()) {
            world = Move(made.Value());
        }
    }

    ~EditScene() {
        if (world) {
            CHECK(world->Shutdown());
        }

        world.Reset();
        CHECK(modules.Unregister().IsOk());
    }

    EditScene(const EditScene&) = delete;
    EditScene& operator=(const EditScene&) = delete;

    // bench를 level에 놓는다. 실패하면 빈 값이다.
    template <class T = TestTagOwnerActor, class Seat = SmartObjectComponent>
    ObjectHandle Put(ObjectHandle level, const Bench& bench) noexcept {
        SpawnParams params;
        params.level = level;
        params.entityGuid = EntityOf(bench.number);
        auto actor = world->SpawnActorDeferred<T>(params);
        if (!actor) {
            return {};
        }

        auto seat = world->AddComponent<Seat>(actor.Value());
        if (!seat) {
            return {};
        }

        const auto set = world->With<SmartObjectComponent>(seat.Value(), [&](SmartObjectComponent&
                                                                                 value) noexcept {
            SoftObjectRef<SmartObjectDefinition> asset(allocator);
            return value.SetCanBePartOfCollection(bench.collected).IsOk() &&
                   value.SetRelativeLocation(bench.place).IsOk() &&
                   (bench.definition == 0 ||
                    (asset.TryAssign(asset_test::FixedId(bench.definition), bench.part).IsOk() &&
                     value.SetDefinitionAsset(asset).IsOk())) &&
                   (bench.marker == 0 ||
                    value.SetDefinitionParameters(MarkerChange(types, allocator, bench.marker))
                        .IsOk());
        });
        const bool ready = set && set.Value() &&
                           world
                               ->With<Actor>(actor.Value(),
                                             [&](Actor& value) noexcept {
                                                 return value.SetRootComponent(seat.Value());
                                             })
                               .IsOk() &&
                           world->FinishSpawning(actor.Value()).IsOk();
        return ready ? actor.Value() : ObjectHandle{};
    }

    // benches를 놓은 새 레벨이다. 실패하면 빈 값이다.
    template <class T = TestTagOwnerActor>
    ObjectHandle PutLevel(std::initializer_list<Bench> benches) noexcept {
        if (!world) {
            return {};
        }

        auto level = world->CreateLevel("Edit");
        if (!level) {
            return {};
        }

        for (const Bench& bench : benches) {
            if (Put<T>(level.Value(), bench).IsNull()) {
                return {};
            }
        }

        return world->Settle() ? level.Value() : ObjectHandle{};
    }

    // level에 모음 Actor를 놓는다. 실패하면 빈 값이다.
    ObjectHandle PutCollection(ObjectHandle level, uint64 number = CollectionNumber) noexcept {
        SpawnParams params;
        params.level = level;
        params.entityGuid = EntityOf(number);
        auto actor = world->SpawnActor<SmartObjectCollection>(params);
        return actor ? actor.Value() : ObjectHandle{};
    }

    // actor를 월드 층 layers에 넣는다.
    bool SetLayers(ObjectHandle actor, std::initializer_list<uint64> layers) noexcept {
        Array<SoftObjectRef<Object>> assets(allocator);
        for (const uint64 layer : layers) {
            SoftObjectRef<Object> asset(allocator);
            if (!asset.TryAssign(asset_test::FixedId(layer), StringView()) ||
                !assets.TryPushBack(Move(asset))) {
                return false;
            }
        }

        const auto set = world->With<Actor>(
            actor, [&](Actor& value) noexcept { return value.SetWorldLayers(assets.View()); });
        return set.IsOk();
    }

    // actor의 모음이 benches의 번호를 순서대로 담았는지다.
    bool Collects(ObjectHandle actor, std::initializer_list<uint64> benches) noexcept {
        bool same = false;
        (void)OnCollection(actor, [&](SmartObjectCollectionComponent& value) noexcept {
            const auto entries = value.Entries();
            same = entries.Size() == benches.size();
            usize index = 0;
            for (const uint64 number : benches) {
                same = same && entries[index].component.entity == EntityOf(number);
                ++index;
            }
        });
        return same;
    }

    // actor의 모음으로 action(SmartObjectCollectionComponent&)을 부른다.
    template <class Action>
    bool OnCollection(ObjectHandle actor, Action&& action) noexcept {
        auto component =
            world->With<SmartObjectCollection>(actor, [](SmartObjectCollection& value) noexcept {
                return value.CollectionComponentHandle();
            });
        return component &&
               world->With<SmartObjectCollectionComponent>(component.Value(), action).IsOk();
    }

    // level의 본문을 out에 복사한다.
    bool Save(ObjectHandle level, Array<uint8>& out) noexcept {
        out.Clear();
        const auto bytes = SaveObjectGraph(allocator, world->Objects(), world->Access(), level);
        return bytes && out.TryAppend(bytes.Value().View()).IsOk();
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    UniquePtr<World> world;
};

struct CollectionScene : ParameterSeatScene {
    CollectionScene() noexcept : collectionBody(world.allocator), cellBody(world.allocator) {
        world.config.registerModuleTypes = &RegisterTagOwner;
    }

    // 자리가 둘이다. ownerTag가 있으면 벤치 Actor에 그 태그가 있어야 찾는다.
    bool PrepareDefinition() noexcept override {
        if (!ParameterSeatScene::PrepareDefinition() || definitions.Slot(2).IsNull()) {
            return false;
        }

        if (ownerTag.IsEmpty()) {
            return true;
        }

        const ObjectHandle made = definitions.Sub<MatchActorTagsCondition>();
        auto* const condition = definitions.Get<MatchActorTagsCondition>(made);
        return condition != nullptr && definitions.Require(condition->query, ownerTag) &&
               definitions.AddSchema() &&
               definitions.Add(definitions.definition, &SmartObjectDefinition::preconditions, made);
    }

    World& Now() noexcept {
        return world.Current();
    }

    bool Drop(ObjectHandle level) noexcept {
        return Now().DestroyLevel(level).IsOk() && Settle();
    }

    // benches를 놓은 레벨의 본문이 cellBody다.
    template <class T = TestTagOwnerActor>
    bool SaveCell(std::initializer_list<Bench> benches) noexcept {
        EditScene edit;
        const ObjectHandle level = edit.PutLevel<T>(benches);
        return !level.IsNull() && edit.Save(level, cellBody);
    }

    // benches를 cellBody로, 그 벤치들을 모은 모음만 collectionBody로 저장한다. 둘은 다른 레벨이다.
    // 같은 레벨을 두 번 저장하면 WorldSettings의 Entity가 같아 함께 넣을 수 없다.
    template <class T = TestTagOwnerActor>
    bool SaveBodies(std::initializer_list<Bench> benches) noexcept {
        if (!SaveCell<T>(benches)) {
            return false;
        }

        EditScene edit;
        const ObjectHandle level = edit.PutLevel<T>(benches);
        if (level.IsNull() || edit.PutCollection(level).IsNull() || !edit.world->Settle() ||
            !edit.world->NotifyLevelSaving(level)) {
            return false;
        }

        for (const Bench& bench : benches) {
            if (!edit.world->DestroyActor(
                    edit.world->FindActorByEntityId(EntityOf(bench.number)))) {
                return false;
            }
        }

        return edit.world->Settle() && edit.Save(level, collectionBody);
    }

    // body를 레벨로 편입하고 로드를 끝낸다. 실패하면 빈 값이다.
    ObjectHandle Load(const Array<uint8>& body, LevelAdoptOptions options = {}) noexcept {
        const ObjectHandle level = AdoptBody(Now(), world.allocator, body, Move(options));
        return !level.IsNull() && Settle() ? level : ObjectHandle{};
    }

    // level에 놓은 첫 Actor다(WorldSettings 제외).
    ObjectHandle FirstActor(ObjectHandle level) noexcept {
        const ObjectHandle settings = Now().LevelWorldSettings(level);
        ObjectHandle actor;
        (void)Now().With<Level>(level, [&](Level& value) noexcept {
            for (const ObjectHandle placed : value.Actors()) {
                if (actor.IsNull() && placed != settings) {
                    actor = placed;
                }
            }
        });
        return actor;
    }

    // level의 첫 Actor의 SmartObjectComponent다.
    ObjectHandle SeatOf(ObjectHandle level) noexcept {
        auto root = Now().With<Actor>(FirstActor(level),
                                      [](Actor& value) noexcept { return value.RootComponent(); });
        return root ? root.Value() : ObjectHandle{};
    }

    // 찾을 수 있는 첫 자리의 객체다.
    SmartObjectHandle Found(bool evaluateConditions = true) noexcept {
        SmartObjectRequestFilter filter(world.allocator);
        filter.evaluateConditions = evaluateConditions;
        const auto slot = Objects().FindSmartObject(Cube(Around), filter, {});
        return slot ? slot.Value().object : SmartObjectHandle{};
    }

    // place 바로 둘레에서 찾은 객체다.
    SmartObjectHandle FoundNear(const Vec3d& place) noexcept {
        constexpr double Near = 5.0;
        const Vec3d reach(Near, Near, Near);
        const auto slot = Objects().FindSmartObject(Box<double>{place - reach, place + reach},
                                                    SmartObjectRequestFilter(world.allocator), {});
        return slot ? slot.Value().object : SmartObjectHandle{};
    }

    // actor의 모음을 subsystem에 다시 등록한다.
    bool RegisterCollection(ObjectHandle actor) noexcept {
        const auto component =
            Now().With<SmartObjectCollection>(actor, [](SmartObjectCollection& value) noexcept {
                return value.CollectionComponentHandle();
            });
        const auto done = component ? Now().With<SmartObjectCollectionComponent>(
                                          component.Value(),
                                          [&](SmartObjectCollectionComponent& value) noexcept {
                                              return Objects().Register(value).IsOk();
                                          })
                                    : Result<bool>::Failure(component.Error());
        return done && done.Value();
    }

    // actor의 모음을 subsystem에서 푼다.
    bool UnregisterCollection(ObjectHandle actor) noexcept {
        const auto component =
            Now().With<SmartObjectCollection>(actor, [](SmartObjectCollection& value) noexcept {
                return value.CollectionComponentHandle();
            });
        const auto done = component ? Now().With<SmartObjectCollectionComponent>(
                                          component.Value(),
                                          [&](SmartObjectCollectionComponent& value) noexcept {
                                              return Objects().Unregister(value).IsOk();
                                          })
                                    : Result<bool>::Failure(component.Error());
        return done && done.Value();
    }

    SmartObjectClaimHandle Claim(SmartObjectHandle object, uint16 slot) noexcept {
        auto claim = Objects().ClaimSlot(SlotAt(object, slot), SmartObjectClaimPriority::Normal);
        return claim ? claim.Value() : SmartObjectClaimHandle{};
    }

    ErrorCode Occupy(const SmartObjectClaimHandle& claim) noexcept {
        const auto used = Objects().OccupySlot(claim, TypeIdOf<TestSlotBehavior>());
        return used ? ErrorCode::None : used.Error();
    }

    // claim이 밖에서 끊긴 횟수를 count에 센다.
    bool CountInterrupts(const SmartObjectClaimHandle& claim, uint32& count) noexcept {
        return Objects()
            .SetSlotInvalidated(claim, SmartObjectSubsystem::InvalidatedDelegate::CreateLambda(
                                           [&count](const SmartObjectClaimHandle&,
                                                    SmartObjectSlotState) noexcept { ++count; }))
            .IsOk();
    }

    bool IsAt(SmartObjectHandle object, const Vec3d& place) noexcept {
        const auto transform = Objects().ObjectTransform(object);
        return transform && SamePlace(transform.Value(), place);
    }

    StringView ownerTag;
    Array<uint8> collectionBody;
    Array<uint8> cellBody;
};

// 레벨을 먼저 넣고 나중에 시작하는 World다. 정의는 source의 것을 로드한다.
struct ColdWorld {
    explicit ColdWorld(CollectionScene& source) noexcept : scene(source) {
        const WorldSubsystemType subsystems[] = {ComponentAssetLoader::Type(),
                                                 SmartObjectSubsystem::Type()};
        WorldDesc desc;
        desc.name = "CollectionStart";
        desc.context = {0x534d4f434f4c44ull, 1}; // "SMOCOLD"
        desc.timeStep = {FrameSeconds, 0.25, 8};
        desc.kind = WorldKind::Game;
        desc.objects.names = &scene.definitions.env.names;
        desc.tags = &scene.definitions.tags.dictionary;
        desc.subsystems = subsystems;
        auto made = UniquePtr<World>::TryMake(allocator, scene.definitions.env.allocator,
                                              scene.definitions.env.types, desc);
        if (!made || !made.Value()->Initialize() ||
            !made.Value()->GetSubsystem<ComponentAssetLoader>()->BindManager(
                *scene.cooked.manager)) {
            return;
        }

        world = Move(made.Value());
    }

    ~ColdWorld() {
        if (world) {
            CHECK(world->Shutdown());
        }
    }

    ColdWorld(const ColdWorld&) = delete;
    ColdWorld& operator=(const ColdWorld&) = delete;

    ObjectHandle Load(const Array<uint8>& body) noexcept {
        const ObjectHandle level = AdoptBody(*world, scene.definitions.env.allocator, body);
        return !level.IsNull() && scene.cooked.Settle() ? level : ObjectHandle{};
    }

    // number번 벤치의 객체다.
    SmartObjectHandle ObjectOf(uint64 number) noexcept {
        const auto seat =
            world->With<Actor>(world->FindActorByEntityId(EntityOf(number)),
                               [](Actor& value) noexcept { return value.RootComponent(); });
        const auto object =
            seat ? world->With<SmartObjectComponent>(
                       seat.Value(),
                       [](SmartObjectComponent& value) noexcept { return value.SmartObject(); })
                 : Result<SmartObjectHandle>::Failure(seat.Error());
        return object ? object.Value() : SmartObjectHandle{};
    }

    SmartObjectSubsystem& Objects() noexcept {
        return *world->GetSubsystem<SmartObjectSubsystem>();
    }

    CollectionScene& scene;
    SystemAllocator allocator;
    UniquePtr<World> world;
};

} // namespace

// --- 저장할 때 모으기 ---

TEST(SmartObjectCollection_SavesMarkedComponents) {
    ConditionLogs logs;
    EditScene edit;
    // 켜지 않은 것과 정의가 없는 것은 들지 않는다.
    const ObjectHandle level =
        edit.PutLevel({{7, BenchPlace, true, DefinitionScene::DefinitionId, GivenMarker},
                       {3, MovedPlace},
                       {4, BenchPlace, false},
                       {5, BenchPlace, true, 0}});
    REQUIRE(!level.IsNull());
    World& world = *edit.world;
    // 다른 레벨의 것과 쿠킹이 빼는 Actor의 것도 들지 않는다.
    REQUIRE(!edit.PutLevel({{6, BenchPlace}}).IsNull());
    REQUIRE(!edit.Put<world_fixture::EditorMarkerActor>(level, {8, BenchPlace}).IsNull());
    // 펼친 prefab의 Actor는 다른 목록에 있다. 그것도 든다.
    const ObjectHandle expanded = edit.Put(level, {2, BenchPlace});
    REQUIRE(!expanded.IsNull());
    REQUIRE(
        world.MoveActorsToList(Span<const ObjectHandle>(&expanded, 1), ActorAdoptList::Spawned));
    const ObjectHandle collection = edit.PutCollection(level);
    REQUIRE(!collection.IsNull() && world.Settle() && world.NotifyLevelSaving(level));
    CHECK(edit.OnCollection(collection, [&](SmartObjectCollectionComponent& value) noexcept {
        const auto entries = value.Entries();
        REQUIRE(entries.Size() == 3);
        CHECK(entries[0].component.entity == EntityOf(2) &&
              entries[1].component.entity == EntityOf(3) &&
              entries[2].component.entity == EntityOf(7));
        CHECK(!entries[1].component.subPath.View().IsEmpty());
        CHECK(entries[1].definitionAsset.asset ==
              asset_test::FixedId(DefinitionScene::DefinitionId));
        CHECK(SamePlace(entries[1].transform, MovedPlace) &&
              SamePlace(entries[2].transform, BenchPlace));
        CHECK(entries[1].definitionParameters.overrides.IsEmpty() &&
              entries[2].definitionParameters.overrides.Size() == 1);
    }));

    // 다시 저장해도 byte가 같다.
    Array<uint8> first(edit.allocator);
    Array<uint8> second(edit.allocator);
    REQUIRE(edit.Save(level, first) && world.NotifyLevelSaving(level) && edit.Save(level, second));
    CHECK(second.Size() == first.Size() &&
          platform::MemoryCompare(second.Data(), first.Data(), first.Size()) == 0);
    CHECK(logs.Total() == 0);

    // 둘째 모음은 비운다. Entity GUID가 가장 작은 것이 모은다.
    const ObjectHandle earlier = edit.PutCollection(level, CollectionNumber - 1);
    REQUIRE(!earlier.IsNull() && world.Settle() && world.NotifyLevelSaving(level));
    const auto count = [&](ObjectHandle actor) noexcept {
        usize entries = IndexNone;
        (void)edit.OnCollection(actor, [&](SmartObjectCollectionComponent& value) noexcept {
            entries = value.Entries().Size();
        });
        return entries;
    };
    CHECK(count(earlier) == 3 && count(collection) == 0);
    CHECK(logs.Count(LogLevel::Warning, "already collects the smart objects") == 1);
}

// 쿠킹이 빼는 컴포넌트와 로드할 수 없는 정의는 들지 않는다. 한 Actor에 모음이 둘이면 하나만
// 채운다.
TEST(SmartObjectCollection_SkipsWhatTheGameCannotBind) {
    ConditionLogs logs;
    EditScene edit;
    Bench inside{2, BenchPlace};
    inside.part = "Part";
    const ObjectHandle level = edit.PutLevel({{1, BenchPlace}, inside});
    REQUIRE(!level.IsNull());
    const ObjectHandle stripped =
        edit.Put<Actor, smart_object_fixture::TestEditorSmartObjectComponent>(level,
                                                                              {3, BenchPlace});
    REQUIRE(!stripped.IsNull());
    const ObjectHandle collection = edit.PutCollection(level);
    const auto extra = edit.world->AddComponent<SmartObjectCollectionComponent>(collection);
    REQUIRE(extra && edit.world->Settle() && edit.world->NotifyLevelSaving(level));
    CHECK(edit.Collects(collection, {1}));
    const auto left = edit.world->With<SmartObjectCollectionComponent>(
        extra.Value(),
        [](SmartObjectCollectionComponent& value) noexcept { return value.Entries().Size(); });
    CHECK(left && left.Value() == 0);
    CHECK(logs.Count(LogLevel::Warning, "sub-object paths of definition") == 2);
    CHECK(logs.Count(LogLevel::Warning, "already collects the smart objects") == 1);
}

// 월드 층이 같은 것만 모은다. 순서와 겹침은 보지 않는다. 배치에서 펼친 것은 첫 Actor의 층을 쓴다.
TEST(SmartObjectCollection_FollowsWorldLayers) {
    constexpr uint64 Night = 0x534d4f10;
    constexpr uint64 Market = 0x534d4f11;
    ConditionLogs logs;
    PlacementOfTwo placed;
    EditScene edit;
    const ObjectHandle level = edit.PutLevel({{1, BenchPlace},
                                              {2, BenchPlace},
                                              {3, BenchPlace},
                                              {4, BenchPlace},
                                              {5, BenchPlace},
                                              {6, BenchPlace}});
    REQUIRE(!level.IsNull());
    World& world = *edit.world;
    const auto actor = [&](uint64 number) noexcept {
        return world.FindActorByEntityId(EntityOf(number));
    };
    REQUIRE(edit.SetLayers(actor(2), {Night}) && edit.SetLayers(actor(3), {Night, Market}) &&
            edit.SetLayers(actor(4), {Market, Night, Market}));
    placed.first = actor(5);
    placed.second = actor(6);
    REQUIRE(edit.SetLayers(placed.first, {Night}));
    const ObjectHandle expanded[] = {placed.first, placed.second};
    REQUIRE(world.MoveActorsToList(expanded, ActorAdoptList::Spawned));
    LevelPlacementHooks hooks;
    hooks.spawn = &PlacementOfTwo::Spawn;
    hooks.memberOf = &PlacementOfTwo::Of;
    hooks.user = &placed;
    REQUIRE(
        world.BindLevelPlacementHooks(GeneratedType<world_fixture::SavePlacement>::Id(), hooks));

    const ObjectHandle plain = edit.PutCollection(level, CollectionNumber);
    const ObjectHandle night = edit.PutCollection(level, CollectionNumber + 1);
    const ObjectHandle both = edit.PutCollection(level, CollectionNumber + 2);
    REQUIRE(edit.SetLayers(night, {Night}) && edit.SetLayers(both, {Market, Night}));
    REQUIRE(world.Settle() && world.NotifyLevelSaving(level));
    CHECK(edit.Collects(plain, {1}) && edit.Collects(night, {2, 5, 6}) &&
          edit.Collects(both, {3, 4}));
    CHECK(logs.Total() == 0);
}

// 옮겨 편입한 레벨에서 모아도 목록의 위치는 레벨 좌표다.
TEST(SmartObjectCollection_SavesLevelPlaces) {
    EditScene edit;
    Array<uint8> body(edit.allocator);
    const ObjectHandle level = edit.PutLevel({{1, BenchPlace}});
    REQUIRE(!level.IsNull() && !edit.PutCollection(level).IsNull() && edit.world->Settle() &&
            edit.Save(level, body));
    REQUIRE(edit.world->DestroyLevel(level) && edit.world->Settle());
    LevelAdoptOptions options;
    options.levelTransform =
        Transform(Quatd(0.0, 0.0, 0.6, 0.8), Vec3d(500.0, -200.0, 30.0), Vec3d(1.0, 1.0, 1.0));
    const ObjectHandle moved = AdoptBody(*edit.world, edit.allocator, body, Move(options));
    REQUIRE(!moved.IsNull() && edit.world->Settle() && edit.world->NotifyLevelSaving(moved));
    const auto seat =
        edit.world->With<Actor>(edit.world->FindActorByEntityId(EntityOf(1)),
                                [](Actor& value) noexcept { return value.RootComponent(); });
    REQUIRE(seat);
    const auto place = edit.world->With<SmartObjectComponent>(
        seat.Value(), [](SmartObjectComponent& value) noexcept { return value.WorldLocation(); });
    REQUIRE(place && DistanceSquared(place.Value(), BenchPlace) > 1.0);
    CHECK(edit.OnCollection(edit.world->FindActorByEntityId(EntityOf(CollectionNumber)),
                            [](SmartObjectCollectionComponent& value) noexcept {
                                REQUIRE(value.Entries().Size() == 1);
                                const Transform& saved = value.Entries()[0].transform;
                                CHECK(SamePlace(saved, BenchPlace));
                                CHECK(saved.rotation.Equals(Quatd::Identity(), PlaceTolerance));
                            }));
}

// --- 묶기와 풀기 ---

TEST(SmartObjectCollection_KeepsObjectAcrossUnload) {
    EventLog log;
    uint32 occupiedCut = 0;
    uint32 claimedCut = 0;
    CollectionScene scene;
    REQUIRE(scene.Open() && scene.SaveBodies({{1, BenchPlace}}));
    const ObjectHandle collection = scene.Load(scene.collectionBody);
    REQUIRE(!collection.IsNull());

    // 벤치의 레벨이 없어도 찾고 예약한다. 점유는 하지 못한다.
    const SmartObjectHandle object = scene.Found();
    REQUIRE(object.IsSet() && scene.Objects().ObjectCount() == 1);
    CHECK(scene.Objects().IsInCollection(object) && scene.IsAt(object, BenchPlace));
    CHECK(scene.Objects().CollectionEntryCount() == 1 &&
          scene.Objects().RegisteredComponentCount() == 0);
    REQUIRE(scene.Objects().Subscribe(object, log.Listener()));
    const SmartObjectClaimHandle used = scene.Claim(object, 0);
    const SmartObjectClaimHandle waiting = scene.Claim(object, 1);
    REQUIRE(scene.CountInterrupts(used, occupiedCut) && scene.CountInterrupts(waiting, claimedCut));
    CHECK(scene.Occupy(used) == ErrorCode::NotReady);

    // 레벨이 들어오면 같은 객체에 묶인다.
    ObjectHandle cell = scene.Load(scene.cellBody);
    REQUIRE(!cell.IsNull());
    CHECK(scene.ObjectOf(scene.SeatOf(cell)) == object && scene.Objects().ObjectCount() == 1);
    CHECK(scene.Objects().CollectionEntryCount() == 1 &&
          scene.Objects().RegisteredComponentCount() == 1);
    CHECK(scene.Objects().IsClaimValid(used) && scene.Objects().IsClaimValid(waiting));
    CHECK(scene.Occupy(used) == ErrorCode::None);
    REQUIRE(scene.On(scene.SeatOf(cell), [](SmartObjectComponent& value) noexcept {
        return value.SetRelativeLocation(MovedPlace).IsOk();
    }));

    // 레벨이 나가면 점유만 끊긴다. 예약과 마지막 위치는 남는다.
    REQUIRE(scene.Drop(cell));
    CHECK(occupiedCut == 1 && claimedCut == 0);
    CHECK(!scene.Objects().IsClaimValid(used) && scene.Objects().IsClaimValid(waiting));
    CHECK(scene.Objects().IsInCollection(object) && scene.IsAt(object, MovedPlace));
    // 옮긴 뒤 바로 언로드돼도 옮긴 곳에서 찾는다.
    CHECK(scene.FoundNear(MovedPlace) == object && !scene.FoundNear(BenchPlace).IsSet());
    CHECK(log.Is({Change::SlotClaimed, Change::SlotClaimed, Change::ComponentBound,
                  Change::SlotOccupied, Change::ComponentUnbound, Change::SlotReleased}));
    CHECK(scene.Occupy(waiting) == ErrorCode::NotReady);

    // 다시 들어오면 이어서 쓴다. 위치는 컴포넌트의 것이다.
    cell = scene.Load(scene.cellBody);
    REQUIRE(!cell.IsNull());
    CHECK(scene.ObjectOf(scene.SeatOf(cell)) == object && scene.IsAt(object, BenchPlace));
    CHECK(scene.Occupy(waiting) == ErrorCode::None);

    // 모음이 없어지면 보통 객체다.
    REQUIRE(scene.Drop(collection));
    CHECK(!scene.Objects().IsInCollection(object) && scene.Objects().IsClaimValid(waiting));
    REQUIRE(scene.Drop(cell));
    CHECK(claimedCut == 1 && scene.Objects().ObjectCount() == 0 && scene.logs.Total() == 0);
}

// 묶이지 않은 객체는 모음과 함께 없어진다.
TEST(SmartObjectCollection_UnloadedCollectionDestroysUnbound) {
    uint32 cut = 0;
    CollectionScene scene;
    REQUIRE(scene.Open() && scene.SaveBodies({{1, BenchPlace}, {2, MovedPlace}}));
    const ObjectHandle collection = scene.Load(scene.collectionBody);
    REQUIRE(!collection.IsNull() && scene.Objects().ObjectCount() == 2);
    const SmartObjectClaimHandle claim = scene.Claim(scene.Found(), 0);
    REQUIRE(scene.CountInterrupts(claim, cut) && scene.Drop(collection));
    CHECK(cut == 1 && scene.Objects().ObjectCount() == 0 && scene.logs.Total() == 0);
}

TEST(SmartObjectCollection_ComponentFirst) {
    CollectionScene scene;
    REQUIRE(scene.Open() && scene.SaveBodies({{1, BenchPlace}}));
    const ObjectHandle cell = scene.Load(scene.cellBody);
    const SmartObjectHandle object = scene.ObjectOf(scene.SeatOf(cell));
    REQUIRE(object.IsSet() && !scene.Objects().IsInCollection(object));
    const SmartObjectClaimHandle claim = scene.Claim(object, 0);
    REQUIRE(!scene.Load(scene.collectionBody).IsNull());
    CHECK(scene.Objects().IsInCollection(object) && scene.Objects().ObjectCount() == 1);
    REQUIRE(scene.Drop(cell));
    CHECK(scene.Objects().IsClaimValid(claim) && scene.Found() == object);
    CHECK(scene.logs.Total() == 0);
}

// 파괴한 것은 모음에도 남지 않는다. 다시 로드한 것은 보통 객체다.
TEST(SmartObjectCollection_DestroyedComponentLeaves) {
    uint32 cut = 0;
    CollectionScene scene;
    REQUIRE(scene.Open() && scene.SaveBodies({{1, BenchPlace}}));
    REQUIRE(!scene.Load(scene.collectionBody).IsNull());
    ObjectHandle cell = scene.Load(scene.cellBody);
    const SmartObjectClaimHandle claim = scene.Claim(scene.Found(), 0);
    REQUIRE(scene.CountInterrupts(claim, cut));
    REQUIRE(scene.Now().DestroyActor(scene.FirstActor(cell)) && scene.Settle());
    CHECK(cut == 1 && scene.Objects().ObjectCount() == 0);
    REQUIRE(scene.Drop(cell));

    cell = scene.Load(scene.cellBody);
    const SmartObjectHandle object = scene.ObjectOf(scene.SeatOf(cell));
    CHECK(object.IsSet() && !scene.Objects().IsInCollection(object));
    REQUIRE(scene.Drop(cell));
    CHECK(scene.Objects().ObjectCount() == 0 && scene.logs.Total() == 0);
}

// 정의를 기다리다 묶이기 전에 파괴된 것도 모음에 남지 않는다.
TEST(SmartObjectCollection_DestroyedWhileLoadingLeaves) {
    CollectionScene scene;
    REQUIRE(scene.Open() && scene.SaveBodies({{1, BenchPlace}, {2, MovedPlace}}));
    REQUIRE(!scene.Load(scene.collectionBody).IsNull());
    const ObjectHandle cell = AdoptBody(scene.Now(), scene.world.allocator, scene.cellBody);
    REQUIRE(!cell.IsNull());
    CHECK(scene.Pending(scene.SeatOf(cell)) && scene.Objects().ObjectCount() == 2);
    REQUIRE(scene.Now().DestroyActor(scene.FirstActor(cell)) && scene.Settle());
    CHECK(scene.Objects().ObjectCount() == 1 && !scene.FoundNear(BenchPlace).IsSet());
    REQUIRE(scene.Drop(cell));
    CHECK(scene.FoundNear(MovedPlace).IsSet() && scene.logs.Total() == 0);
}

// 시작 전에 넣은 모음을 컴포넌트보다 먼저 만든다. 시작에 실패하면 다음 시작에 다시 만든다.
TEST(SmartObjectCollection_WorldStartAddsCollectionsFirst) {
    FailingStart start(1);
    CollectionScene scene;
    REQUIRE(scene.Open() && scene.SaveBodies<Actor>({{1, BenchPlace}, {2, MovedPlace}}));
    {
        // 셀에는 1번만 있다.
        EditScene edit;
        const ObjectHandle level = edit.PutLevel<Actor>({{1, BenchPlace}});
        REQUIRE(!level.IsNull() && edit.Save(level, scene.cellBody));
    }

    ColdWorld cold(scene);
    REQUIRE(cold.world.Get() != nullptr && cold.world->SetBeginPlayDispatcher(&start));
    REQUIRE(!cold.Load(scene.cellBody).IsNull() && !cold.Load(scene.collectionBody).IsNull());
    CHECK(cold.Objects().ObjectCount() == 0);
    CHECK(!cold.world->BeginPlay());
    CHECK(cold.Objects().ObjectCount() == 0 && !cold.ObjectOf(1).IsSet());
    REQUIRE(cold.world->BeginPlay());
    CHECK(cold.Objects().ObjectCount() == 2);
    const SmartObjectHandle bound = cold.ObjectOf(1);
    REQUIRE(bound.IsSet());
    CHECK(cold.Objects().IsInCollection(bound));
    CHECK(scene.logs.Total() == 0);
}

// 매개변수를 바꾼 채 모은 것은 그대로 묶인다. 저장한 뒤에 값이 바뀌었으면 새로 만든다.
// 모음에 등록한 객체도 쓰던 정의를 지키고, 다시 등록할 때 다시 저장된 정의로 만든다.
TEST(SmartObjectCollection_NextRegistrationUsesTheNewDefinition) {
    const SeatVersion broken(0);
    const SeatVersion next(1);
    CollectionScene scene;
    scene.cooked.refreshable = true;
    REQUIRE(scene.Open() && scene.SaveBodies({{1, BenchPlace}}));
    const ObjectHandle collection = scene.FirstActor(scene.Load(scene.collectionBody));
    const auto slots = [&](SmartObjectHandle object) noexcept {
        const auto definition = scene.Objects().Definition(object);
        return definition ? definition->Slots().Size() : 0;
    };
    const SmartObjectHandle object = scene.Found();
    CHECK(slots(object) == 2);
    REQUIRE(scene.Refresh(next));
    CHECK(scene.Found() == object && slots(object) == 2);

    // 읽지 못하는 판은 앞의 새 판을 버리지 않는다.
    const auto held = [&]() noexcept {
        ObjectHandle asset;
        const auto component = scene.Now().With<SmartObjectCollection>(
            collection, [](SmartObjectCollection& value) noexcept {
                return value.CollectionComponentHandle();
            });
        // 첫 항목의 정의다.
        const AssetLease* const lease =
            component ? scene.world.Loader()->FindLease(component.Value(), 0) : nullptr;
        return lease != nullptr ? lease->Object() : asset;
    };
    const ObjectHandle good = held();
    REQUIRE(!good.IsNull() && scene.Refresh(broken));
    CHECK(held() == good);
    REQUIRE(scene.UnregisterCollection(collection));
    CHECK(scene.Objects().ObjectCount() == 0);
    REQUIRE(scene.RegisterCollection(collection));
    CHECK(slots(scene.Found()) == 1);
}

// 시작하기 전에 다시 저장된 정의는 시작할 때 쓴다. 시작에 실패하고 다시 시작해도 같다.
TEST(SmartObjectCollection_RestartUsesTheNewDefinition) {
    const SeatVersion next(1);
    FailingStart start(1);
    CollectionScene scene;
    scene.cooked.refreshable = true;
    REQUIRE(scene.Open() && scene.SaveBodies<Actor>({{1, BenchPlace}, {2, MovedPlace}}) &&
            scene.SaveCell<Actor>({{1, BenchPlace}}));
    ColdWorld cold(scene);
    REQUIRE(cold.world.Get() != nullptr && cold.world->SetBeginPlayDispatcher(&start));
    REQUIRE(!cold.Load(scene.cellBody).IsNull() && !cold.Load(scene.collectionBody).IsNull());
    REQUIRE(next.ready && scene.cooked.Save(next.cooked, DefinitionScene::DefinitionId));
    cold.world->GetSubsystem<ComponentAssetLoader>()->RequestChangedAssets();
    REQUIRE(scene.cooked.Settle() &&
            cold.world->GetSubsystem<ComponentAssetLoader>()->Stats().refreshing == 0);
    CHECK(!cold.world->BeginPlay());
    REQUIRE(cold.world->BeginPlay());
    CHECK(cold.Objects().ObjectCount() == 2);
    const auto definition = cold.Objects().Definition(cold.ObjectOf(1));
    REQUIRE(definition);
    CHECK(definition->Slots().Size() == 1 && cold.Objects().IsInCollection(cold.ObjectOf(1)));
    CHECK(scene.logs.Total() == 0);
}

TEST(SmartObjectCollection_ChangedDefinitionReplaces) {
    uint32 cut = 0;
    CollectionScene scene;
    REQUIRE(scene.Open() &&
            scene.SaveBodies({{1, BenchPlace, true, DefinitionScene::DefinitionId, GivenMarker}}));
    REQUIRE(!scene.Load(scene.collectionBody).IsNull());
    const SmartObjectHandle object = scene.Found();
    ObjectHandle cell = scene.Load(scene.cellBody);
    CHECK(scene.ObjectOf(scene.SeatOf(cell)) == object && scene.logs.Total() == 0);
    CHECK(scene.MarkerAt(scene.SeatOf(cell)) == GivenMarker);
    REQUIRE(scene.Drop(cell));

    const SmartObjectClaimHandle claim = scene.Claim(object, 0);
    REQUIRE(scene.CountInterrupts(claim, cut));
    // 같은 Entity의 매개변수만 바뀐 레벨이다.
    REQUIRE(scene.SaveCell({{1, BenchPlace}}));
    cell = scene.Load(scene.cellBody);
    CHECK(cut == 1);
    CHECK(scene.logs.Count(LogLevel::Warning, "replaces the one in its collection") == 1);
    const SmartObjectHandle replaced = scene.Found();
    CHECK(replaced.IsSet() && replaced != object && scene.Objects().IsInCollection(replaced));
    CHECK(scene.ObjectOf(scene.SeatOf(cell)) == replaced);
    CHECK(scene.MarkerAt(scene.SeatOf(cell)) == DefaultMarker);
    CHECK(scene.Objects().ObjectCount() == 1);
}

// 같은 레벨을 옮겨 두 번 편입하면 객체도 따로다.
TEST(SmartObjectCollection_LevelInstances) {
    CollectionScene scene;
    REQUIRE(scene.Open() && scene.SaveBodies({{1, BenchPlace}}));
    const auto options = [](uint64 number) noexcept {
        LevelAdoptOptions made;
        made.levelInstanceGuid = Guid{0x534d4f494e5354, number}; // "SMOINST"
        made.levelTransform =
            Transform(Quatd::Identity(), Vec3d(0.0, 1000.0 * number, 0.0), Vec3d(1.0, 1.0, 1.0));
        return made;
    };
    constexpr uint64 Instances = 2;
    ObjectHandle collections[Instances];
    ObjectHandle cells[Instances];
    SmartObjectHandle objects[Instances];
    for (uint64 index = 0; index < Instances; ++index) {
        const Vec3d place = BenchPlace + Vec3d(0.0, 1000.0 * (index + 1), 0.0);
        collections[index] = scene.Load(scene.collectionBody, options(index + 1));
        REQUIRE(!collections[index].IsNull());
        cells[index] = scene.Load(scene.cellBody, options(index + 1));
        objects[index] = scene.ObjectOf(scene.SeatOf(cells[index]));
        REQUIRE(objects[index].IsSet());
        CHECK(scene.Objects().IsInCollection(objects[index]) && scene.IsAt(objects[index], place));
        REQUIRE(scene.Drop(cells[index]));
        CHECK(scene.IsAt(objects[index], place));
    }

    CHECK(objects[0] != objects[1] && scene.Objects().ObjectCount() == Instances);
    REQUIRE(scene.Drop(collections[0]));
    CHECK(!scene.Objects().ObjectTransform(objects[0]) &&
          scene.Objects().IsInCollection(objects[1]) && scene.logs.Total() == 0);
}

// 로드하지 못한 정의의 항목만 빠진다.
TEST(SmartObjectCollection_MissingDefinitionIsSkipped) {
    CollectionScene scene;
    REQUIRE(scene.Open() &&
            scene.SaveBodies({{1, BenchPlace, true, MissingDefinition}, {2, MovedPlace}}));
    REQUIRE(!scene.Load(scene.collectionBody).IsNull());
    CHECK(scene.Objects().ObjectCount() == 1 && scene.IsAt(scene.Found(), MovedPlace));
    CHECK(scene.logs.Count(LogLevel::Warning, "of a collection") == 1);
}

// --- 알림 안에서 바꾸기 ---

// 알림을 받은 쪽이 할 일이다.
enum class ListenerAct : uint8 {
    Destroy,
    Unregister,
    UnregisterCollection,
    Release,
    Claim
};

// 까닭이 when인 알림마다 act를 한다. 구독이 가리키므로 장면보다 먼저 선언한다.
struct Reaction {
    void operator()(const SmartObjectEvent& event) noexcept {
        // 비운 자리를 곧바로 다시 예약한다.
        if (event.reason == Change::SlotReleased && act == ListenerAct::Claim) {
            again = scene->Claim(object, 0);
        }

        if (event.reason != when) {
            return;
        }

        ++count;
        switch (act) {
        case ListenerAct::Destroy:
            CHECK(scene->Objects().Destroy(object).IsOk());
            break;
        case ListenerAct::Unregister:
            CHECK(scene->On(seat, [&](SmartObjectComponent& value) noexcept {
                return scene->Objects().Unregister(value).IsOk();
            }));
            break;
        case ListenerAct::UnregisterCollection:
            CHECK(scene->UnregisterCollection(collection));
            break;
        case ListenerAct::Release:
            CHECK(scene->Objects().ReleaseSlot(claim).IsOk());
            break;
        case ListenerAct::Claim:
            break;
        }
    }

    bool Subscribe() noexcept {
        return scene->Objects()
            .Subscribe(object,
                       SmartObjectSubsystem::EventDelegate::CreateLambda(
                           [this](const SmartObjectEvent& event) noexcept { (*this)(event); }))
            .IsOk();
    }

    CollectionScene* scene = nullptr;
    ListenerAct act = ListenerAct::Destroy;
    Change when = Change::ComponentUnbound;
    SmartObjectHandle object;
    ObjectHandle seat;
    ObjectHandle collection;
    SmartObjectClaimHandle claim;
    SmartObjectClaimHandle again;
    uint32 count = 0;
};

TEST(SmartObjectCollection_ListenersChangeTheObject) {
    for (const ListenerAct act :
         {ListenerAct::Destroy, ListenerAct::Unregister, ListenerAct::UnregisterCollection,
          ListenerAct::Release, ListenerAct::Claim}) {
        uint32 cut = 0;
        Reaction reaction;
        CollectionScene scene;
        reaction.scene = &scene;
        reaction.act = act;
        REQUIRE(scene.Open() && scene.SaveBodies({{1, BenchPlace}}));
        reaction.collection = scene.FirstActor(scene.Load(scene.collectionBody));
        const SmartObjectHandle object = scene.Found();
        reaction.object = object;
        const ObjectHandle cell = scene.Load(scene.cellBody);
        reaction.seat = scene.SeatOf(cell);
        const SmartObjectClaimHandle claim = scene.Claim(object, 0);
        reaction.claim = claim;
        REQUIRE(scene.Occupy(claim) == ErrorCode::None && scene.CountInterrupts(claim, cut));
        REQUIRE(reaction.Subscribe() && scene.Drop(cell));
        // 모음까지 풀면 객체를 남겨 둘 곳이 없다.
        const bool kept = act != ListenerAct::Destroy && act != ListenerAct::UnregisterCollection;
        CHECK(reaction.count == 1 && cut == (act == ListenerAct::Release ? 0u : 1u));
        CHECK(!scene.Objects().IsClaimValid(claim));
        CHECK(scene.Objects().IsInCollection(object) == kept);
        CHECK(scene.Objects().ObjectCount() == (kept ? 1u : 0u));
        CHECK(scene.Objects().IsClaimValid(reaction.again) == (act == ListenerAct::Claim));
        CHECK(scene.logs.Total() == 0);
    }
}

// 묶는 알림을 받은 쪽이 객체를 없애거나, 묶음이나 모음을 풀어도 된다.
TEST(SmartObjectCollection_ListenersChangeWhileBinding) {
    for (const ListenerAct act :
         {ListenerAct::Destroy, ListenerAct::Unregister, ListenerAct::UnregisterCollection}) {
        Reaction reaction;
        CollectionScene scene;
        reaction.scene = &scene;
        reaction.act = act;
        reaction.when = Change::ComponentBound;
        REQUIRE(scene.Open() && scene.SaveBodies({{1, BenchPlace}}));
        reaction.collection = scene.FirstActor(scene.Load(scene.collectionBody));
        const SmartObjectHandle object = scene.Found();
        reaction.object = object;
        REQUIRE(reaction.Subscribe());
        const ObjectHandle cell = AdoptBody(scene.Now(), scene.world.allocator, scene.cellBody);
        REQUIRE(!cell.IsNull());
        reaction.seat = scene.SeatOf(cell);
        REQUIRE(scene.Settle());
        CHECK(reaction.count == 1);
        CHECK(scene.ObjectOf(reaction.seat).IsSet() == (act == ListenerAct::UnregisterCollection));
        CHECK(scene.Objects().IsInCollection(object) == (act == ListenerAct::Unregister));
        CHECK(scene.Objects().ObjectCount() == (act == ListenerAct::Destroy ? 0u : 1u));
        REQUIRE(scene.Drop(cell));
        CHECK(scene.Objects().ObjectCount() == (act == ListenerAct::Unregister ? 1u : 0u));
        CHECK(scene.logs.Total() == 0);
    }
}

// 게임이 끝나면 예약까지 모두 끊긴다.
TEST(SmartObjectCollection_WorldEndInterruptsAll) {
    uint32 occupiedCut = 0;
    uint32 claimedCut = 0;
    uint32 unboundCut = 0;
    {
        CollectionScene scene;
        REQUIRE(scene.Open() && scene.SaveBodies({{1, BenchPlace}, {2, MovedPlace}}) &&
                scene.SaveCell({{1, BenchPlace}}));
        REQUIRE(!scene.Load(scene.collectionBody).IsNull());
        const ObjectHandle cell = scene.Load(scene.cellBody);
        const SmartObjectHandle bound = scene.ObjectOf(scene.SeatOf(cell));
        const SmartObjectClaimHandle used = scene.Claim(bound, 0);
        const SmartObjectClaimHandle waiting = scene.Claim(bound, 1);
        REQUIRE(scene.Occupy(used) == ErrorCode::None);
        SmartObjectRequestFilter filter(scene.world.allocator);
        Array<SmartObjectSlotHandle> slots(scene.world.allocator);
        REQUIRE(scene.Objects().FindSmartObjects(Cube(Around), filter, {}, slots) &&
                slots.Size() == 2 && slots[0].object != bound);
        const SmartObjectClaimHandle far = scene.Claim(slots[0].object, 0);
        REQUIRE(scene.CountInterrupts(used, occupiedCut) &&
                scene.CountInterrupts(waiting, claimedCut) &&
                scene.CountInterrupts(far, unboundCut));
    }

    CHECK(occupiedCut == 1 && claimedCut == 1 && unboundCut == 1);
}

// 선택 조건은 묶인 동안에만 벤치 Actor를 본다.
TEST(SmartObjectCollection_ConditionsFollowTheActor) {
    CollectionScene scene;
    scene.ownerTag = "Sit";
    tags::TagIdSet owned = scene.definitions.tags.Set("Sit");
    REQUIRE(scene.Open() && scene.SaveBodies({{1, BenchPlace}}));
    REQUIRE(!scene.Load(scene.collectionBody).IsNull());
    const SmartObjectHandle object = scene.Found(false);
    REQUIRE(object.IsSet());
    CHECK(!scene.Found().IsSet());

    const ObjectHandle cell = scene.Load(scene.cellBody);
    REQUIRE(scene.Now().With<TestTagOwnerActor>(
        scene.FirstActor(cell),
        [&](TestTagOwnerActor& value) noexcept { value.SetOwnedTags(&owned); }));
    CHECK(scene.Found() == object);
    REQUIRE(scene.Drop(cell));
    CHECK(!scene.Found().IsSet() && scene.Found(false) == object && scene.logs.Total() == 0);
}

} // namespace smart_object_collection_tests_file

} // namespace rocks::test

#endif
