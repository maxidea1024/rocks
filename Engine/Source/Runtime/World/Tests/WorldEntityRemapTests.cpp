#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <ContentHashing/DeriveGuid.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Object/ConstructionContext.h>
#include <Object/DetachedPath.h>
#include <Object/EditObjects.h>
#include <Object/PathTarget.h>
#include <Object/PropertyPath.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/EntityRemap.h>
#include <World/Level.generated.h>
#include <World/LevelExpandedReference.generated.h>
#include <World/World.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>
#include <WorldTestFixtures/SaveFixture.generated.h>
#include <WorldTestFixtures/SkipFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// Entity ID 다시 매기기 시험이다(Docs/Design/LevelPackage/06-World.ko.md 6.10절 LP7w): 편집 World의
// Level(SaveActor 둘 — 첫째는 둘째를, 둘째는 다른 Level Entity를 SoftEntityId로 가리킨다)을
// 편입하지 않은 사본 Registry로 읽어 DeriveGuid(DuplicatedEntityDomain, 새 AssetId, 옛 값)로 다시
// 매긴다. Actor entityGuid와 같은 그래프 값(첫째의 target)은 새 값, 다른 Level 값은 그대로이고
// 대응표는 from 정렬이다. 같은 새 AssetId로 다시 하면 같은 값(결정적)이다. 편입한 Actor·빈 새
// 값·겹치는 새 값·issue 없음은 InvalidArgument이고 그때 아무것도 바뀌지 않는다.
using namespace rocks;
using world_fixture::SaveActor;
using world_fixture::SavePlacement;
namespace world_entity_remap_tests_file {

namespace {

constexpr double FrameSeconds = 1.0 / 60.0;
constexpr Guid OtherLevelEntity{0x0e7e0000ee110000ull, 0x99};
constexpr Guid NewAsset{0x0a55e70000dd0000ull, 0x1};
// 묶음 서술 id의 상위 값이다(하위는 자리 번호).
constexpr uint64 RemapBagDescIdHigh = 0x52454d42ull;

struct RemapFixture {
    RemapFixture() noexcept : types(allocator), modules(types, allocator) {
        registered = RegisterWorldTypes(modules).IsOk() &&
                     generated::WorldTestFixtures::RegisterModuleTypes(modules).IsOk();
        WorldDesc desc;
        desc.name = "EntityRemap";
        desc.kind = WorldKind::Editor;
        desc.context = {0x52454d50ull, 1};
        desc.timeStep = {FrameSeconds, 0.25, 8};
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (created) {
            world = Move(created.Value());
        }
    }

    ~RemapFixture() {
        if (world) {
            CHECK(world->Shutdown());
        }

        world.Reset();
        CHECK(modules.Unregister().IsOk());
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    bool registered = false;
    UniquePtr<World> world;
};

Result<Guid> IssueDuplicated(void* user, Guid old) noexcept {
    return Result<Guid>::Success(
        DeriveGuid(World::DuplicatedEntityDomain, *static_cast<const Guid*>(user), old));
}

Result<Guid> IssueEmpty(void*, Guid) noexcept {
    return Result<Guid>::Success(Guid{});
}

Result<Guid> IssueSame(void*, Guid) noexcept {
    return Result<Guid>::Success(Guid{0x5a5e, 0x1});
}

// 지우기 대응(to = 빈 Guid) 시험의 user다.
struct ClearingUser {
    Guid asset;
    Guid removed[2];
    uint32 cleared = 0;
    usize node = 0;
    ObjectHandle object;
    Guid from;
};

Result<Guid> IssueForClearing(void* user, Guid old) noexcept {
    return Result<Guid>::Success(
        DeriveGuid(World::DuplicatedEntityDomain, static_cast<ClearingUser*>(user)->asset, old));
}

Result<void> AddClearing(void* user, Array<EntityRemap>& out) noexcept {
    const auto* clearing = static_cast<const ClearingUser*>(user);
    for (const Guid& removed : clearing->removed) {
        if (!out.TryPushBack(EntityRemap{removed, Guid{}})) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<void>::Success();
}

Result<void> CountCleared(void* user, usize node, ObjectHandle object, Guid from) noexcept {
    auto* clearing = static_cast<ClearingUser*>(user);
    ++clearing->cleared;
    clearing->node = node;
    clearing->object = object;
    clearing->from = from;
    return Result<void>::Success();
}

// 배치 hook 시험의 파생 값이다(인스턴스 Guid와 짝 — 실제 프리팹 파생과 같은 결정적 함수 자리).
Guid DerivedOf(Guid instance) noexcept {
    return Guid{instance.high ^ 0x0de0de0de0de0de0ull, instance.low + 1};
}

// 배치 hook 시험의 user다(issue·issueInstance·placement callback이 같은 user를 받는다).
struct PlacementUser {
    Guid asset;
    bool hooks = true;
    uint32 applied = 0;
};

Result<Guid> IssuePlacementEntity(void* user, Guid old) noexcept {
    return Result<Guid>::Success(
        DeriveGuid(World::DuplicatedEntityDomain, static_cast<PlacementUser*>(user)->asset, old));
}

Result<Guid> IssuePlacementInstance(void* user, Guid old) noexcept {
    return Result<Guid>::Success(DeriveGuid(World::DuplicatedPlacementDomain,
                                            static_cast<PlacementUser*>(user)->asset, old));
}

Result<Guid> SavePlacementInstance(const InstancedStruct<>& element) noexcept {
    const SavePlacement* placement = element.Get<SavePlacement>();
    if (placement == nullptr) {
        return Result<Guid>::Failure(ErrorCode::TypeMismatch);
    }

    return Result<Guid>::Success(placement->instance);
}

Result<void> SavePlacementDerive(const EntityRemapAssets*, const InstancedStruct<>& element,
                                 Guid fresh, Array<EntityRemap>& out) noexcept {
    const Guid old = element.Get<SavePlacement>()->instance;
    return out.TryPushBack(EntityRemap{DerivedOf(old), DerivedOf(fresh)});
}

Result<void> SavePlacementApply(Allocator&, const EntityRemapAssets*, InstancedStruct<>& element,
                                Guid fresh, Span<const EntityRemap>) noexcept {
    element.Get<SavePlacement>()->instance = fresh;
    return Result<void>::Success();
}

constexpr EntityRemapPlacementHook SavePlacementHook{&SavePlacementInstance, &SavePlacementDerive,
                                                     &SavePlacementApply};

const EntityRemapPlacementHook* FindSavePlacementHook(void* user, TypeId type) noexcept {
    const auto* placement = static_cast<const PlacementUser*>(user);
    return placement->hooks && type == GeneratedType<SavePlacement>::Id() ? &SavePlacementHook
                                                                          : nullptr;
}

// 굽기 hook의 시험판이다: SavePlacement에는 레벨 인스턴스 칸과 Transform이 없어 레벨 인스턴스
// Guid를 target.entity에, 옮긴 원점의 x를 value에 적는다.
Result<void> SavePlacementEmbed(Allocator&, InstancedStruct<>& element,
                                const EntityRemapEmbed& embed, Span<const EntityRemap>) noexcept {
    SavePlacement& placement = *element.Get<SavePlacement>();
    placement.target.entity = embed.levelInstance;
    placement.value = static_cast<int32>(embed.levelTransform.translation.x);
    return Result<void>::Success();
}

constexpr EntityRemapPlacementHook EmbedPlacementHook{&SavePlacementInstance, &SavePlacementDerive,
                                                      nullptr, nullptr, &SavePlacementEmbed};

const EntityRemapPlacementHook* FindEmbedHook(void* user, TypeId type) noexcept {
    return *static_cast<const bool*>(user) && type == GeneratedType<SavePlacement>::Id()
               ? &EmbedPlacementHook
               : &SavePlacementHook;
}

// 배치 원소 하나다(instance·target).
InstancedStruct<> MakeSavePlacement(TypeRegistry& types, Allocator& allocator, Guid instance,
                                    Guid target) noexcept {
    InstancedStruct<> value;
    if (value.Emplace<SavePlacement>(types, allocator)) {
        value.Get<SavePlacement>()->instance = instance;
        value.Get<SavePlacement>()->target.entity = target;
    }

    return value;
}

// 문구 재발급 hook 시험의 손상 표시 값이다(이 target을 가진 원소는 CorruptData).
constexpr Guid CorruptTextTarget{0x0bad7e4700000000ull, 0x1};

// 문구 재발급 배치 hook 시험판이다: SavePlacement에는 Text가 없어 target.entity를 문구 id 자리로
// 쓴다. 그 값이 chosen에 들면 owner에서 파생한 값으로 바꾸고 1을 센다.
Result<usize> SavePlacementReissue(Allocator&, InstancedStruct<>& element, AssetId owner,
                                   Span<const Guid> chosen) noexcept {
    SavePlacement* placement = element.Get<SavePlacement>();
    if (placement == nullptr) {
        return Result<usize>::Failure(ErrorCode::TypeMismatch);
    }

    const Guid old = placement->target.entity;
    if (old == CorruptTextTarget) {
        return Result<usize>::Failure(ErrorCode::CorruptData);
    }

    for (const Guid& id : chosen) {
        if (id == old) {
            placement->target.entity = DeriveGuid(World::DuplicatedEntityDomain, owner.value, old);
            return Result<usize>::Success(1);
        }
    }

    return Result<usize>::Success(0);
}

constexpr EntityRemapPlacementHook ReissuePlacementHook{
    &SavePlacementInstance, &SavePlacementDerive, &SavePlacementApply, &SavePlacementReissue};

// 문구 재발급 시험의 hook 조회 user다(hook null이면 SavePlacement 타입도 hook이 없다).
struct ReissueHookUser {
    const EntityRemapPlacementHook* hook = nullptr;
};

const EntityRemapPlacementHook* FindReissueHook(void* user, TypeId type) noexcept {
    const auto* found = static_cast<const ReissueHookUser*>(user);
    return type == GeneratedType<SavePlacement>::Id() ? found->hook : nullptr;
}

// 사본 하나다(편입하지 않은 Registry의 Level과 그 Inner).
struct DetachedCopy {
    DetachedCopy(RemapFixture& fixture, uint32 salt) noexcept
        : registry(fixture.allocator, fixture.types, {0x52454d43ull, salt}),
          nodes(fixture.allocator) {
    }

    ~DetachedCopy() {
        root = RootRef<Object>();
        CHECK(registry.Shutdown(registry.OwnerAccess()));
    }

    bool Load(RemapFixture& fixture, ObjectHandle level) noexcept {
        auto bytes = SaveObjectGraph(fixture.allocator, fixture.world->Objects(),
                                     fixture.world->Access(), level);
        if (!bytes) {
            return false;
        }

        auto loaded = LoadObjectGraph(fixture.allocator, registry, fixture.types,
                                      registry.OwnerAccess(), bytes.Value().View());
        if (!loaded) {
            return false;
        }

        root = Move(loaded.Value());
        nodes.Clear();
        // Level, 그 actors의 Actor, Actor마다 Inner(Component)다(Actor는 Level의 Inner가 아니다).
        if (!nodes.TryPushBack(root.Handle())) {
            return false;
        }

        Array<ObjectHandle> actors(nodes.GetAllocator());
        {
            auto loadedLevel = registry.Resolve<Level>(registry.OwnerAccess(), root.Handle());
            if (!loadedLevel || !actors.TryAppend(loadedLevel.Value().Get().Value()->Actors())) {
                return false;
            }
        }

        for (const ObjectHandle actor : actors) {
            if (!nodes.TryPushBack(actor) ||
                !registry.CollectInners(registry.OwnerAccess(), actor, InnerOrder::DepthFirst,
                                        nodes)) {
                return false;
            }
        }

        return true;
    }

    // 사본 Actor의 (entityGuid, target)이다(Actor 순).
    bool Actors(Array<Guid>& entities, Array<Guid>& targets) noexcept {
        auto level = registry.Resolve<Level>(registry.OwnerAccess(), root.Handle());
        if (!level) {
            return false;
        }

        // 편집 World Level의 0번 WorldSettings는 저장 fixture Actor가 아니라 뺀다.
        for (const ObjectHandle actor : level.Value().Get().Value()->Actors()) {
            if (registry.Resolve<WorldSettings>(registry.OwnerAccess(), actor)) {
                continue;
            }

            auto value = registry.Resolve<SaveActor>(registry.OwnerAccess(), actor);
            if (!value || !entities.TryPushBack(value.Value().Get().Value()->GetEntityGuid()) ||
                !targets.TryPushBack(value.Value().Get().Value()->target.entity)) {
                return false;
            }
        }

        return true;
    }

    ObjectRegistry registry;
    RootRef<Object> root;
    Array<ObjectHandle> nodes;
};

// bag에 Link(Struct<SoftEntityId> — entity를 가리킨다) 멤버 하나를 서술하고 채운다.
bool FillEntityBag(RemapFixture& fixture, PropertyBag& bag, Guid entity) noexcept {
    Array<PropertyBagPropertyDesc> descs(fixture.allocator);
    PropertyBagPropertyDesc desc(fixture.allocator);
    desc.id = Guid{RemapBagDescIdHigh, 1};
    desc.valueType = PropertyBagPropertyType::Struct;
    desc.valueTypeId = TypeIdOf<SoftEntityId>();
    if (!desc.name.TryAssign("Link") || !descs.TryPushBack(Move(desc))) {
        return false;
    }

    SoftEntityId link(fixture.allocator);
    link.entity = entity;
    return bag.AddProperties(fixture.types, fixture.allocator, descs.View()).IsOk() &&
           bag.SetStruct("Link", TypeIdOf<SoftEntityId>(), &link).IsOk();
}

// bag의 Link 멤버가 가리키는 entity다(없으면 빈 Guid).
Guid EntityBagLink(const PropertyBag& bag) noexcept {
    auto link = bag.GetStruct("Link", TypeIdOf<SoftEntityId>());
    return link ? static_cast<const SoftEntityId*>(link.Value())->entity : Guid{};
}

} // namespace

TEST(WorldEntityRemap_RemapsActorsAndSameGraphReferences) {
    RemapFixture fixture;
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto level = world.CreateLevel("Remap");
    REQUIRE(level);
    SpawnParams params;
    params.level = level.Value();
    auto first = world.SpawnActor<SaveActor>(params);
    auto second = world.SpawnActor<SaveActor>(params);
    REQUIRE(first && second);
    const Guid firstEntity = world.GetEntityId(first.Value());
    const Guid secondEntity = world.GetEntityId(second.Value());
    REQUIRE(world.With<SaveActor>(first.Value(), [&](SaveActor& actor) noexcept {
        actor.target.entity = secondEntity;
        return true;
    }));
    REQUIRE(world.With<SaveActor>(second.Value(), [&](SaveActor& actor) noexcept {
        actor.target.entity = OtherLevelEntity;
        return true;
    }));

    const Guid asset = NewAsset;
    EntityRemapCallbacks callbacks;
    callbacks.issue = &IssueDuplicated;
    callbacks.user = const_cast<Guid*>(&asset);
    Array<Guid> firstRun(fixture.allocator);
    {
        DetachedCopy copy(fixture, 1);
        REQUIRE(copy.Load(fixture, level.Value()));
        Array<EntityRemap> issued(fixture.allocator);
        REQUIRE(RemapEntities(copy.registry, fixture.types, copy.registry.OwnerAccess(),
                              copy.nodes.View(), callbacks, issued));
        // 저장 Actor 둘과 그 Level의 WorldSettings다.
        REQUIRE(issued.Size() == 3);
        CHECK(issued[0].from.high < issued[1].from.high ||
              (issued[0].from.high == issued[1].from.high &&
               issued[0].from.low < issued[1].from.low));
        Array<Guid> entities(fixture.allocator);
        Array<Guid> targets(fixture.allocator);
        REQUIRE(copy.Actors(entities, targets));
        REQUIRE(entities.Size() == 2);
        const Guid newFirst = DeriveGuid(World::DuplicatedEntityDomain, asset, firstEntity);
        const Guid newSecond = DeriveGuid(World::DuplicatedEntityDomain, asset, secondEntity);
        CHECK(entities[0] == newFirst && entities[1] == newSecond);
        // 같은 그래프 값은 새 값, 다른 Level 값은 그대로다.
        CHECK(targets[0] == newSecond && targets[1] == OtherLevelEntity);
        REQUIRE(firstRun.TryAppend(entities.View()));
    }

    // 결정적: 같은 새 AssetId로 다른 사본을 다시 매기면 같은 값이다.
    {
        DetachedCopy copy(fixture, 2);
        REQUIRE(copy.Load(fixture, level.Value()));
        Array<EntityRemap> issued(fixture.allocator);
        REQUIRE(RemapEntities(copy.registry, fixture.types, copy.registry.OwnerAccess(),
                              copy.nodes.View(), callbacks, issued));
        Array<Guid> entities(fixture.allocator);
        Array<Guid> targets(fixture.allocator);
        REQUIRE(copy.Actors(entities, targets));
        CHECK(entities.Size() == firstRun.Size() && entities[0] == firstRun[0] &&
              entities[1] == firstRun[1]);
    }

    // 거부: 편입한 Actor, 빈 새 값, 겹치는 새 값, issue 없음 — 사본은 바뀌지 않는다.
    {
        Array<EntityRemap> issued(fixture.allocator);
        const ObjectHandle adopted[] = {first.Value()};
        CHECK(RemapEntities(world.Objects(), fixture.types, world.Access(), adopted, callbacks,
                            issued)
                  .Error() == ErrorCode::InvalidArgument);
        DetachedCopy copy(fixture, 3);
        REQUIRE(copy.Load(fixture, level.Value()));
        EntityRemapCallbacks empty;
        empty.issue = &IssueEmpty;
        CHECK(RemapEntities(copy.registry, fixture.types, copy.registry.OwnerAccess(),
                            copy.nodes.View(), empty, issued)
                  .Error() == ErrorCode::InvalidArgument);
        EntityRemapCallbacks same;
        same.issue = &IssueSame;
        CHECK(RemapEntities(copy.registry, fixture.types, copy.registry.OwnerAccess(),
                            copy.nodes.View(), same, issued)
                  .Error() == ErrorCode::InvalidArgument);
        CHECK(RemapEntities(copy.registry, fixture.types, copy.registry.OwnerAccess(),
                            copy.nodes.View(), EntityRemapCallbacks{}, issued)
                  .Error() == ErrorCode::InvalidArgument);
        Array<Guid> entities(fixture.allocator);
        Array<Guid> targets(fixture.allocator);
        REQUIRE(copy.Actors(entities, targets));
        CHECK(entities[0] == firstEntity && targets[0] == secondEntity);
    }
}

// 지우기 대응(deriveExpanded의 to = 빈 Guid — 프리팹 spawn의 삭제 Actor, Prefab 13.6.2절): 그
// 값을 빈 Guid로 쓰고 cleared를 부른다. 빈 대상 여럿은 대상 유일 검사에서 빠진다. nodes의 null
// 자리는 건너뛴다.
TEST(WorldEntityRemap_ClearsValuesMappedToEmpty) {
    RemapFixture fixture;
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto level = world.CreateLevel("Clear");
    REQUIRE(level);
    SpawnParams params;
    params.level = level.Value();
    auto first = world.SpawnActor<SaveActor>(params);
    auto second = world.SpawnActor<SaveActor>(params);
    REQUIRE(first && second);
    const Guid secondEntity = world.GetEntityId(second.Value());
    REQUIRE(world.With<SaveActor>(first.Value(), [&](SaveActor& actor) noexcept {
        actor.target.entity = secondEntity;
        return true;
    }));
    REQUIRE(world.With<SaveActor>(second.Value(), [&](SaveActor& actor) noexcept {
        actor.target.entity = OtherLevelEntity;
        return true;
    }));

    DetachedCopy copy(fixture, 4);
    REQUIRE(copy.Load(fixture, level.Value()));
    REQUIRE(copy.nodes.TryPushBack(ObjectHandle{}));
    ClearingUser user;
    user.asset = NewAsset;
    user.removed[0] = OtherLevelEntity;
    user.removed[1] = Guid{0x0e7e0000ee110000ull, 0x77};
    EntityRemapCallbacks callbacks;
    callbacks.issue = &IssueForClearing;
    callbacks.deriveExpanded = &AddClearing;
    callbacks.cleared = &CountCleared;
    callbacks.user = &user;
    Array<EntityRemap> issued(fixture.allocator);
    REQUIRE(RemapEntities(copy.registry, fixture.types, copy.registry.OwnerAccess(),
                          copy.nodes.View(), callbacks, issued));
    // WorldSettings의 Entity 하나를 더 센다.
    CHECK(issued.Size() == 5);
    Array<Guid> entities(fixture.allocator);
    Array<Guid> targets(fixture.allocator);
    REQUIRE(copy.Actors(entities, targets));
    REQUIRE(targets.Size() == 2);
    CHECK(targets[0] == DeriveGuid(World::DuplicatedEntityDomain, NewAsset, secondEntity));
    CHECK(targets[1] == Guid{});
    CHECK(user.cleared == 1);
    CHECK(user.from == OtherLevelEntity);
    auto level2 = copy.registry.Resolve<Level>(copy.registry.OwnerAccess(), copy.root.Handle());
    REQUIRE(level2);
    // [0]은 WorldSettings, [1]은 first, [2]는 다른 Level 값을 든 second다.
    CHECK(user.object == level2.Value().Get().Value()->Actors()[2]);
    REQUIRE(user.node < copy.nodes.Size());
    CHECK(copy.nodes[user.node] == user.object);
}

// 컨테이너 안 값(6.10절 — 배열·Map 값·Optional, 리플렉션 B9n4a PropertyBag struct 멤버):
// Component의 SoftEntityId 값도 같은 그래프 값이면 새 값, 다른 Level 값은 그대로다.
TEST(WorldEntityRemap_RemapsValuesInsideContainers) {
    RemapFixture fixture;
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto level = world.CreateLevel("Containers");
    REQUIRE(level);
    SpawnParams params;
    params.level = level.Value();
    auto first = world.SpawnActor<SaveActor>(params);
    auto second = world.SpawnActor<SaveActor>(params);
    REQUIRE(first && second);
    const Guid firstEntity = world.GetEntityId(first.Value());
    const Guid secondEntity = world.GetEntityId(second.Value());
    auto links = world.AddComponent<world_fixture::EntityLinksComponent>(first.Value());
    REQUIRE(links);
    Array<PropertyBagPropertyDesc> descs(fixture.allocator);
    const StringView bagNames[] = {"Link", "Other"};
    for (usize index = 0; index < 2; ++index) {
        PropertyBagPropertyDesc desc(fixture.allocator);
        desc.id = Guid{RemapBagDescIdHigh, index + 1};
        desc.valueType = PropertyBagPropertyType::Struct;
        desc.valueTypeId = TypeIdOf<SoftEntityId>();
        REQUIRE(desc.name.TryAssign(bagNames[index]) && descs.TryPushBack(Move(desc)));
    }

    REQUIRE(world.With<world_fixture::EntityLinksComponent>(
        links.Value(), [&](world_fixture::EntityLinksComponent& value) noexcept {
            SoftEntityId bagSame(fixture.allocator);
            SoftEntityId bagOther(fixture.allocator);
            bagSame.entity = secondEntity;
            bagOther.entity = OtherLevelEntity;
            if (!value.bag.AddProperties(fixture.types, fixture.allocator, descs.View()) ||
                !value.bag.SetStruct("Link", TypeIdOf<SoftEntityId>(), &bagSame) ||
                !value.bag.SetStruct("Other", TypeIdOf<SoftEntityId>(), &bagOther)) {
                return false;
            }

            SoftEntityId same(fixture.allocator);
            SoftEntityId other(fixture.allocator);
            SoftEntityId keyed(fixture.allocator);
            SoftEntityId otherKeyed(fixture.allocator);
            SoftEntityId maybe(fixture.allocator);
            same.entity = secondEntity;
            other.entity = OtherLevelEntity;
            keyed.entity = secondEntity;
            otherKeyed.entity = OtherLevelEntity;
            maybe.entity = firstEntity;
            return value.list.TryPushBack(Move(same)).IsOk() &&
                   value.list.TryPushBack(Move(other)).IsOk() &&
                   value.byKey.Insert(1, Move(keyed)).IsOk() &&
                   value.byKey.Insert(2, Move(otherKeyed)).IsOk() &&
                   (value.maybe.Emplace(Move(maybe)), true);
        }));

    const Guid asset = NewAsset;
    EntityRemapCallbacks callbacks;
    callbacks.issue = &IssueDuplicated;
    callbacks.user = const_cast<Guid*>(&asset);
    DetachedCopy copy(fixture, 4);
    REQUIRE(copy.Load(fixture, level.Value()));
    Array<EntityRemap> issued(fixture.allocator);
    REQUIRE(RemapEntities(copy.registry, fixture.types, copy.registry.OwnerAccess(),
                          copy.nodes.View(), callbacks, issued));
    const Guid newFirst = DeriveGuid(World::DuplicatedEntityDomain, asset, firstEntity);
    const Guid newSecond = DeriveGuid(World::DuplicatedEntityDomain, asset, secondEntity);
    bool checked = false;
    for (const ObjectHandle node : copy.nodes) {
        auto value = copy.registry.Resolve<world_fixture::EntityLinksComponent>(
            copy.registry.OwnerAccess(), node);
        if (!value) {
            continue;
        }

        const world_fixture::EntityLinksComponent& component = *value.Value().Get().Value();
        REQUIRE(component.list.Size() == 2);
        CHECK(component.list[0].entity == newSecond &&
              component.list[1].entity == OtherLevelEntity);
        const SoftEntityId* keyed = component.byKey.Find(1);
        const SoftEntityId* otherKeyed = component.byKey.Find(2);
        REQUIRE(keyed != nullptr && otherKeyed != nullptr);
        CHECK(keyed->entity == newSecond && otherKeyed->entity == OtherLevelEntity);
        REQUIRE(component.maybe.HasValue());
        CHECK(component.maybe.Value().entity == newFirst);
        auto bagSame = component.bag.GetStruct("Link", TypeIdOf<SoftEntityId>());
        auto bagOther = component.bag.GetStruct("Other", TypeIdOf<SoftEntityId>());
        REQUIRE(bagSame && bagOther);
        CHECK(static_cast<const SoftEntityId*>(bagSame.Value())->entity == newSecond);
        CHECK(static_cast<const SoftEntityId*>(bagOther.Value())->entity == OtherLevelEntity);
        checked = true;
    }

    CHECK(checked);
}

#if ROCKS_WITH_EDITOR_DATA

// 편입한 객체의 필드 하나: 세기는 아무것도 쓰지 않고, 떼어 낸 상자에서 바꿔도 객체는 그대로다.
TEST(WorldEntityRemap_OneFieldOfLiveObject) {
    RemapFixture fixture;
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto actor = world.SpawnActor<SaveActor>();
    REQUIRE(actor);
    auto links = world.AddComponent<world_fixture::EntityLinksComponent>(actor.Value());
    REQUIRE(links);
    constexpr Guid Known{0x0e7e0000ee110000ull, 0x51};
    constexpr Guid Fresh{0x0e7e0000ee110000ull, 0x52};
    REQUIRE(world.With<world_fixture::EntityLinksComponent>(
        links.Value(), [&](world_fixture::EntityLinksComponent& value) noexcept {
            SoftEntityId same(fixture.allocator);
            SoftEntityId other(fixture.allocator);
            SoftEntityId keyed(fixture.allocator);
            same.entity = Known;
            other.entity = OtherLevelEntity;
            keyed.entity = Known;
            return value.list.TryPushBack(Move(same)).IsOk() &&
                   value.list.TryPushBack(Move(other)).IsOk() &&
                   value.byKey.Insert(1, Move(keyed)).IsOk();
        }));
    const EntityRemap table[] = {{Known, Fresh}};
    auto type = world.Objects().AcquireType(world.Access(), links.Value());
    REQUIRE(type);
    usize total = 0;
    const Span<const FieldSchema> fields = type.Value().Schema().fields;
    for (usize index = 0; index < fields.Size(); ++index) {
        auto count = CountEntityIds(world.Objects(), world.Access(), links.Value(), type.Value(),
                                    index, table);
        REQUIRE(count);
        total += count.Value();
        if (count.Value() == 0) {
            continue;
        }

        DetachedValue box(world.Objects().ObjectAllocator());
        CHECK(!RemapEntityIds(world.Objects(), world.Access(), type.Value(), index, box, table));
        REQUIRE(CaptureUndoValue(world.Objects(), world.Access(), links.Value(), fields[index].id,
                                 box));
        auto remapped =
            RemapEntityIds(world.Objects(), world.Access(), type.Value(), index, box, table);
        CHECK(remapped && remapped.Value() == count.Value());
        // 바꾼 뒤에는 바꿀 것이 없다.
        auto again =
            RemapEntityIds(world.Objects(), world.Access(), type.Value(), index, box, table);
        CHECK(again && again.Value() == 0);
    }

    CHECK(total == 2);
    REQUIRE(world.With<world_fixture::EntityLinksComponent>(
        links.Value(), [&](world_fixture::EntityLinksComponent& value) noexcept {
            const SoftEntityId* keyed = value.byKey.Find(1);
            return value.list[0].entity == Known && value.list[1].entity == OtherLevelEntity &&
                   keyed != nullptr && keyed->entity == Known;
        }));
    CHECK(!CountEntityIds(world.Objects(), world.Access(), links.Value(), type.Value(),
                          fields.Size(), table));
}

#endif

// 묶음 자리만 가진 Component(리플렉션 B9n4a): 필드 묶음·Array 원소 묶음·Map 값 묶음의
// Struct<SoftEntityId> 멤버가 같은 그래프 값이면 새 값, 다른 Level 값은 그대로다.
TEST(WorldEntityRemap_RemapsPropertyBagPositions) {
    RemapFixture fixture;
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto level = world.CreateLevel("Bags");
    REQUIRE(level);
    SpawnParams params;
    params.level = level.Value();
    auto first = world.SpawnActor<SaveActor>(params);
    auto second = world.SpawnActor<SaveActor>(params);
    REQUIRE(first && second);
    const Guid firstEntity = world.GetEntityId(first.Value());
    const Guid secondEntity = world.GetEntityId(second.Value());
    auto bags = world.AddComponent<world_fixture::EntityBagsComponent>(first.Value());
    REQUIRE(bags);
    REQUIRE(world.With<world_fixture::EntityBagsComponent>(
        bags.Value(), [&](world_fixture::EntityBagsComponent& value) noexcept {
            PropertyBag same;
            PropertyBag other;
            PropertyBag keyed;
            return FillEntityBag(fixture, value.bag, secondEntity) &&
                   FillEntityBag(fixture, same, firstEntity) &&
                   FillEntityBag(fixture, other, OtherLevelEntity) &&
                   FillEntityBag(fixture, keyed, secondEntity) &&
                   value.list.TryPushBack(Move(same)).IsOk() &&
                   value.list.TryPushBack(Move(other)).IsOk() &&
                   value.byKey.Insert(1, Move(keyed)).IsOk();
        }));

    const Guid asset = NewAsset;
    EntityRemapCallbacks callbacks;
    callbacks.issue = &IssueDuplicated;
    callbacks.user = const_cast<Guid*>(&asset);
    DetachedCopy copy(fixture, 5);
    REQUIRE(copy.Load(fixture, level.Value()));
    Array<EntityRemap> issued(fixture.allocator);
    REQUIRE(RemapEntities(copy.registry, fixture.types, copy.registry.OwnerAccess(),
                          copy.nodes.View(), callbacks, issued));
    const Guid newFirst = DeriveGuid(World::DuplicatedEntityDomain, asset, firstEntity);
    const Guid newSecond = DeriveGuid(World::DuplicatedEntityDomain, asset, secondEntity);
    bool checked = false;
    for (const ObjectHandle node : copy.nodes) {
        auto value = copy.registry.Resolve<world_fixture::EntityBagsComponent>(
            copy.registry.OwnerAccess(), node);
        if (!value) {
            continue;
        }

        const world_fixture::EntityBagsComponent& component = *value.Value().Get().Value();
        CHECK(EntityBagLink(component.bag) == newSecond);
        REQUIRE(component.list.Size() == 2);
        CHECK(EntityBagLink(component.list[0]) == newFirst);
        CHECK(EntityBagLink(component.list[1]) == OtherLevelEntity);
        const PropertyBag* keyed = component.byKey.Find(1);
        REQUIRE(keyed != nullptr);
        CHECK(EntityBagLink(*keyed) == newSecond);
        checked = true;
    }

    CHECK(checked);
}

// 배치 원소(14.9절): Level 노드의 배치 원소 인스턴스 Guid를 issueInstance 값으로 다시 발급하고,
// hook derive가 더한 파생 대응이 Actor의 SoftEntityId·Level 행 대상(ReadOnly 필드)을 고친다. 원소
// 안 리플렉션 SoftEntityId(ReadOnly 배열 원소 안)는 Actor 대응으로 고친다. 빈 인스턴스 Guid 원소는
// 그대로다. hook 없는 원소 타입 NotFound·같은 인스턴스 Guid 둘 InvalidArgument·편입한 Level
// InvalidArgument는 아무것도 바꾸지 않는다.
TEST(WorldEntityRemap_LevelPlacementsAndRows) {
    RemapFixture fixture;
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto level = world.CreateLevel("Placements");
    REQUIRE(level);
    SpawnParams params;
    params.level = level.Value();
    auto first = world.SpawnActor<SaveActor>(params);
    auto second = world.SpawnActor<SaveActor>(params);
    REQUIRE(first && second);
    const Guid firstEntity = world.GetEntityId(first.Value());
    const Guid secondEntity = world.GetEntityId(second.Value());
    const Guid instance{0x1257a1ce00000000ull, 0x11};
    // 첫째 Actor는 배치의 펼친 노드(파생 값)를, 배치 원소는 둘째 Actor를 가리킨다.
    REQUIRE(world.With<SaveActor>(first.Value(), [&](SaveActor& actor) noexcept {
        actor.target.entity = DerivedOf(instance);
        return true;
    }));

    const Guid asset = NewAsset;
    PlacementUser user{asset};
    EntityRemapCallbacks callbacks;
    callbacks.issue = &IssuePlacementEntity;
    callbacks.issueInstance = &IssuePlacementInstance;
    callbacks.placement = &FindSavePlacementHook;
    callbacks.user = &user;

    // 원소: 다시 매길 배치 하나와 빈 인스턴스 Guid 배치 하나. 행: 첫째 Actor의 weak 자리가 펼친
    // 노드(파생 값)를 가리킨다.
    const auto save = [&](Guid secondInstance, DetachedCopy& copy) noexcept {
        Array<InstancedStruct<>> placements(fixture.allocator);
        if (!placements.TryPushBack(
                MakeSavePlacement(fixture.types, fixture.allocator, instance, secondEntity)) ||
            !placements.TryPushBack(MakeSavePlacement(fixture.types, fixture.allocator,
                                                      secondInstance, secondEntity)) ||
            !world.SetLevelPlacements(level.Value(), Move(placements))) {
            return false;
        }

        Array<LevelExpandedReference> rows(fixture.allocator);
        LevelExpandedReference row(fixture.allocator);
        row.referrer = WeakObjectRef<Object>(first.Value());
        row.target.entity = DerivedOf(instance);
        if (!rows.TryPushBack(Move(row))) {
            return false;
        }

        LevelExpandedReferenceSwap swap;
        if (!swap.Begin(world.Objects(), world.Access(), level.Value(), rows)) {
            return false;
        }

        return copy.Load(fixture, level.Value());
    };

    {
        DetachedCopy copy(fixture, 11);
        REQUIRE(save(Guid{}, copy));
        Array<EntityRemap> issued(fixture.allocator);
        REQUIRE(RemapEntities(copy.registry, fixture.types, copy.registry.OwnerAccess(),
                              copy.nodes.View(), callbacks, issued));
        // Entity 대응표는 Actor 둘·WorldSettings + 파생 하나다(인스턴스 Guid는 담지 않는다).
        CHECK(issued.Size() == 4);
        const Guid fresh = DeriveGuid(World::DuplicatedPlacementDomain, asset, instance);
        const Guid newSecond = DeriveGuid(World::DuplicatedEntityDomain, asset, secondEntity);
        auto copied = copy.registry.Resolve<Level>(copy.registry.OwnerAccess(), copy.root.Handle());
        REQUIRE(copied);
        const Level* copiedLevel = copied.Value().Get().Value();
        REQUIRE(copiedLevel->Placements().Size() == 2);
        const SavePlacement* moved = copiedLevel->Placements()[0].Get<SavePlacement>();
        const SavePlacement* empty = copiedLevel->Placements()[1].Get<SavePlacement>();
        REQUIRE(moved && empty);
        CHECK(moved->instance == fresh);
        CHECK(moved->target.entity == newSecond);
        CHECK(empty->instance == Guid{});
        CHECK(empty->target.entity == newSecond);
        REQUIRE(copiedLevel->ExpandedReferences().Size() == 1);
        CHECK(copiedLevel->ExpandedReferences()[0].target.entity == DerivedOf(fresh));
        Array<Guid> entities(fixture.allocator);
        Array<Guid> targets(fixture.allocator);
        REQUIRE(copy.Actors(entities, targets));
        CHECK(targets[0] == DerivedOf(fresh));
    }

    // 거부: hook 없는 원소 타입, 같은 인스턴스 Guid 둘, 편입한 Level — 사본은 바뀌지 않는다.
    {
        DetachedCopy copy(fixture, 12);
        REQUIRE(save(Guid{}, copy));
        Array<EntityRemap> issued(fixture.allocator);
        PlacementUser missing{asset, false};
        EntityRemapCallbacks noHook = callbacks;
        noHook.user = &missing;
        CHECK(RemapEntities(copy.registry, fixture.types, copy.registry.OwnerAccess(),
                            copy.nodes.View(), noHook, issued)
                  .Error() == ErrorCode::NotFound);
        EntityRemapCallbacks noCallback = callbacks;
        noCallback.placement = nullptr;
        CHECK(RemapEntities(copy.registry, fixture.types, copy.registry.OwnerAccess(),
                            copy.nodes.View(), noCallback, issued)
                  .Error() == ErrorCode::NotFound);
        Array<Guid> entities(fixture.allocator);
        Array<Guid> targets(fixture.allocator);
        REQUIRE(copy.Actors(entities, targets));
        CHECK(entities[0] == firstEntity && targets[0] == DerivedOf(instance));
    }

    {
        DetachedCopy copy(fixture, 13);
        REQUIRE(save(instance, copy));
        Array<EntityRemap> issued(fixture.allocator);
        CHECK(RemapEntities(copy.registry, fixture.types, copy.registry.OwnerAccess(),
                            copy.nodes.View(), callbacks, issued)
                  .Error() == ErrorCode::InvalidArgument);
        auto copied = copy.registry.Resolve<Level>(copy.registry.OwnerAccess(), copy.root.Handle());
        REQUIRE(copied);
        REQUIRE(copied.Value().Get().Value()->Placements().Size() == 2);
        CHECK(copied.Value().Get().Value()->Placements()[0].Get<SavePlacement>()->instance ==
              instance);
        Array<Guid> entities(fixture.allocator);
        Array<Guid> targets(fixture.allocator);
        REQUIRE(copy.Actors(entities, targets));
        CHECK(entities[0] == firstEntity);
    }

    // 다른 인스턴스 Guid 둘이 같은 새 값을 받으면(issueInstance 계약 위반) InvalidArgument이고
    // 사본은 바뀌지 않는다.
    {
        DetachedCopy copy(fixture, 14);
        REQUIRE(save(Guid{0x1257a1ce00000000ull, 0x12}, copy));
        Array<EntityRemap> issued(fixture.allocator);
        EntityRemapCallbacks same = callbacks;
        same.issueInstance = [](void*, Guid) noexcept {
            return Result<Guid>::Success(Guid{0x5a3e000000000000ull, 1});
        };
        CHECK(RemapEntities(copy.registry, fixture.types, copy.registry.OwnerAccess(),
                            copy.nodes.View(), same, issued)
                  .Error() == ErrorCode::InvalidArgument);
        auto copied = copy.registry.Resolve<Level>(copy.registry.OwnerAccess(), copy.root.Handle());
        REQUIRE(copied);
        CHECK(copied.Value().Get().Value()->Placements()[0].Get<SavePlacement>()->instance ==
              instance);
        Array<Guid> entities(fixture.allocator);
        Array<Guid> targets(fixture.allocator);
        REQUIRE(copy.Actors(entities, targets));
        CHECK(entities[0] == firstEntity);
    }

    {
        Array<EntityRemap> issued(fixture.allocator);
        const ObjectHandle adopted[] = {level.Value()};
        CHECK(RemapEntities(world.Objects(), fixture.types, world.Access(), adopted, callbacks,
                            issued)
                  .Error() == ErrorCode::InvalidArgument);
    }
}

// 레벨 인스턴스 굽기(Docs/Design/WorldStreaming 3.8절 8·9): Actor와 펼친 노드의 새 값은 별도
// Level로 편입했을 때와 같은 유도 값이고, 배치 인스턴스 Guid는 그대로이며, 배치 원소는 apply 대신
// embed가 고친다. 같은 레벨을 다른 인스턴스로 구우면 겹치지 않는다. 다른 레벨의 값은 그대로다.
TEST(WorldEntityRemap_EmbedsLevelInstance) {
    RemapFixture fixture;
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto level = world.CreateLevel("Embedded");
    REQUIRE(level);
    SpawnParams params;
    params.level = level.Value();
    auto first = world.SpawnActor<SaveActor>(params);
    auto second = world.SpawnActor<SaveActor>(params);
    REQUIRE(first && second);
    const Guid firstEntity = world.GetEntityId(first.Value());
    const Guid secondEntity = world.GetEntityId(second.Value());
    const Guid instance{0x1257a1ce00000000ull, 0x21};
    REQUIRE(world.With<SaveActor>(first.Value(), [&](SaveActor& actor) noexcept {
        actor.target.entity = DerivedOf(instance);
        return true;
    }));
    REQUIRE(world.With<SaveActor>(second.Value(), [](SaveActor& actor) noexcept {
        actor.target.entity = OtherLevelEntity;
        return true;
    }));
    Array<InstancedStruct<>> placements(fixture.allocator);
    REQUIRE(placements.TryPushBack(
        MakeSavePlacement(fixture.types, fixture.allocator, instance, secondEntity)));
    REQUIRE(world.SetLevelPlacements(level.Value(), Move(placements)));

    bool hooks = true;
    EntityRemapEmbed embed;
    embed.levelTransform.translation = Vec3d(300.0, 0.0, 0.0);
    EntityRemapCallbacks callbacks;
    callbacks.placement = &FindEmbedHook;
    callbacks.user = &hooks;
    callbacks.embed = &embed;
    uint32 salt = 21;
    for (const Guid levelInstance :
         {Guid{0xe3bed00000000000ull, 1}, Guid{0xe3bed00000000000ull, 2}}) {
        const auto derived = [&](Guid local) noexcept {
            return DeriveGuid(World::LevelInstanceEntityDomain, levelInstance, local);
        };
        embed.levelInstance = levelInstance;
        DetachedCopy copy(fixture, salt++);
        REQUIRE(copy.Load(fixture, level.Value()));
        Array<EntityRemap> issued(fixture.allocator);
        REQUIRE(RemapEntities(copy.registry, fixture.types, copy.registry.OwnerAccess(),
                              copy.nodes.View(), callbacks, issued));
        CHECK(issued.Size() == 4);
        for (const EntityRemap& row : issued) {
            CHECK(row.to == derived(row.from));
        }

        Array<Guid> entities(fixture.allocator);
        Array<Guid> targets(fixture.allocator);
        REQUIRE(copy.Actors(entities, targets));
        REQUIRE(entities.Size() == 2);
        CHECK(entities[0] == derived(firstEntity) && entities[1] == derived(secondEntity));
        CHECK(targets[0] == derived(DerivedOf(instance)) && targets[1] == OtherLevelEntity);
        auto copied = copy.registry.Resolve<Level>(copy.registry.OwnerAccess(), copy.root.Handle());
        REQUIRE(copied);
        const Level* copiedLevel = copied.Value().Get().Value();
        REQUIRE(copiedLevel->Placements().Size() == 1);
        const SavePlacement* placed = copiedLevel->Placements()[0].Get<SavePlacement>();
        REQUIRE(placed != nullptr);
        CHECK(placed->instance == instance);
        CHECK(placed->target.entity == levelInstance);
        CHECK(placed->value == 300);
    }

    // 거부는 사본을 바꾸지 않는다: 빈 레벨 인스턴스 Guid, 받을 수 없는 Transform, embed가 없는
    // hook.
    DetachedCopy copy(fixture, salt);
    REQUIRE(copy.Load(fixture, level.Value()));
    Array<EntityRemap> issued(fixture.allocator);
    const auto refused = [&]() noexcept {
        return RemapEntities(copy.registry, fixture.types, copy.registry.OwnerAccess(),
                             copy.nodes.View(), callbacks, issued)
            .Error();
    };
    embed.levelInstance = Guid{};
    CHECK(refused() == ErrorCode::InvalidArgument);
    embed.levelInstance = Guid{0xe3bed00000000000ull, 3};
    embed.levelTransform.scale = Vec3d(1.0, 0.0, 1.0);
    CHECK(refused() == ErrorCode::InvalidArgument);
    embed.levelTransform.scale = Vec3d(1.0, 1.0, 1.0);
    hooks = false;
    CHECK(refused() == ErrorCode::NotFound);
    Array<Guid> entities(fixture.allocator);
    Array<Guid> targets(fixture.allocator);
    REQUIRE(copy.Actors(entities, targets));
    CHECK(entities[0] == firstEntity && targets[0] == DerivedOf(instance));
}

namespace {

// 편입하지 않은 Registry의 트랜잭션에 만든 SaveActor 둘이다(첫째: entity first·target second, 둘째:
// entity second·target OtherLevelEntity). staged 다시 매기기와 게시 다시 매기기를 같은 꼴로
// 비교한다.
struct StagedPair {
    static constexpr Guid FirstEntity{0x57a6ed0000aa0000ull, 0x1};
    static constexpr Guid SecondEntity{0x57a6ed0000aa0000ull, 0x2};

    StagedPair(RemapFixture& fixture, uint32 salt) noexcept
        : registry(fixture.allocator, fixture.types, {0x52454d53ull, salt}),
          transaction(registry, registry.OwnerAccess()) {
        made = Make(fixture.allocator);
    }

    ~StagedPair() {
        for (RootRef<Object>& root : held) {
            root.Reset();
        }

        if (!committed) {
            transaction.Rollback();
        }

        CHECK(registry.Shutdown(registry.OwnerAccess()));
    }

    bool Make(Allocator& allocator) noexcept {
        for (usize index = 0; index < 2; ++index) {
            auto actor = transaction.Create<SaveActor>(ObjectTypeIdOf<SaveActor>());
            if (!actor) {
                return false;
            }

            actors[index] = actor.Value();
        }

        return SetEntity(allocator, actors[0], FirstEntity) &&
               SetEntity(allocator, actors[1], SecondEntity) &&
               SetTarget(actors[0], SecondEntity) && SetTarget(actors[1], OtherLevelEntity);
    }

    // entityGuid는 ReadOnly라 staged 경로 쓰기(ReadOnly 허용)로 둔다.
    bool SetEntity(Allocator& allocator, ObjectHandle actor, Guid entity) noexcept {
        // 기반 클래스 필드는 Actor 스키마에 있다(실효 도구 이름으로 찾는다).
        Guid field{};
        for (const FieldSchema& schema : GeneratedType<Actor>::Schema().fields) {
            const Span<const char> tool = EffectiveToolName(schema);
            if (StringView(tool.Data(), tool.Size()) == "entityGuid") {
                field = schema.id;
            }
        }

        if (field == Guid{}) {
            return false;
        }

        const PathStep steps[] = {{field}};
        FieldValue value(allocator);
        value.kind = ValueKind::Guid;
        value.guid = entity;
        return PathWrite(registry, registry.OwnerAccess(), PathTarget::Staged(transaction, actor),
                         PropertyPath{steps}, value)
            .IsOk();
    }

    bool SetTarget(ObjectHandle actor, Guid entity) noexcept {
        auto value = transaction.GetForWrite<SaveActor>(actor);
        if (!value) {
            return false;
        }

        value.Value()->target.entity = entity;
        return true;
    }

    bool Commit() noexcept {
        committed = transaction.Commit(actors, held).IsOk();
        return committed;
    }

    // 게시된 Actor의 (entityGuid, target)이다.
    bool Read(Guid (&entities)[2], Guid (&targets)[2]) noexcept {
        for (usize index = 0; index < 2; ++index) {
            auto value = registry.Resolve<SaveActor>(registry.OwnerAccess(), actors[index]);
            if (!value) {
                return false;
            }

            entities[index] = value.Value().Get().Value()->GetEntityGuid();
            targets[index] = value.Value().Get().Value()->target.entity;
        }

        return true;
    }

    ObjectRegistry registry;
    ConstructionContext transaction;
    ObjectHandle actors[2] = {};
    RootRef<Object> held[2];
    bool made = false;
    bool committed = false;
};

} // namespace

// 배치 payload 문구 재발급(Docs/Design/Localization 7.3절 "LZ5c3e2b1 구현 규칙"): 편입하지 않은
// Level 사본의 원소마다 hook의 reissueTexts를 불러 바꾼 수를 더한다(인스턴스 Guid는 그대로).
// reissueTexts가 null인 hook은 건너뛴다. hook 없는 원소 타입 NotFound, 인자·목록 꼴·편입한 Level
// InvalidArgument, Level이 아닌 handle TypeMismatch, hook 오류는 그대로 돌려준다.
TEST(WorldEntityRemap_ReissuePlacementTexts) {
    RemapFixture fixture;
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto level = world.CreateLevel("ReissueTexts");
    REQUIRE(level);
    SpawnParams params;
    params.level = level.Value();
    auto actor = world.SpawnActor<SaveActor>(params);
    REQUIRE(actor);
    const Guid chosenText{0x7e57000000000000ull, 0x1};
    const Guid otherText{0x7e57000000000000ull, 0x2};
    const Guid firstInstance{0x1257a1ce00000000ull, 0x21};
    const Guid secondInstance{0x1257a1ce00000000ull, 0x22};
    const AssetId owner{NewAsset};
    const auto save = [&](Guid secondTarget, DetachedCopy& copy) noexcept {
        Array<InstancedStruct<>> placements(fixture.allocator);
        if (!placements.TryPushBack(
                MakeSavePlacement(fixture.types, fixture.allocator, firstInstance, chosenText)) ||
            !placements.TryPushBack(MakeSavePlacement(fixture.types, fixture.allocator,
                                                      secondInstance, secondTarget)) ||
            !world.SetLevelPlacements(level.Value(), Move(placements))) {
            return false;
        }

        return copy.Load(fixture, level.Value());
    };

    const Guid chosen[] = {chosenText};
    ReissueHookUser withTexts{&ReissuePlacementHook};
    const Guid fresh = DeriveGuid(World::DuplicatedEntityDomain, NewAsset, chosenText);
    {
        DetachedCopy copy(fixture, 21);
        REQUIRE(save(otherText, copy));
        auto rewritten = RewriteLevelPlacementTextIds(copy.registry, copy.registry.OwnerAccess(),
                                                      copy.root.Handle(), &FindReissueHook,
                                                      &withTexts, owner, Span<const Guid>(chosen));
        REQUIRE(rewritten);
        CHECK(rewritten.Value() == 1);
        auto copied = copy.registry.Resolve<Level>(copy.registry.OwnerAccess(), copy.root.Handle());
        REQUIRE(copied);
        const Level* copiedLevel = copied.Value().Get().Value();
        REQUIRE(copiedLevel->Placements().Size() == 2);
        const SavePlacement* first = copiedLevel->Placements()[0].Get<SavePlacement>();
        const SavePlacement* second = copiedLevel->Placements()[1].Get<SavePlacement>();
        REQUIRE(first && second);
        CHECK(first->target.entity == fresh);
        CHECK(first->instance == firstInstance);
        CHECK(second->target.entity == otherText);
        CHECK(second->instance == secondInstance);
    }

    // 같은 옛 id를 둔 원소 둘은 둘 다 바뀌어 수가 더해진다.
    {
        DetachedCopy copy(fixture, 22);
        REQUIRE(save(chosenText, copy));
        auto rewritten = RewriteLevelPlacementTextIds(copy.registry, copy.registry.OwnerAccess(),
                                                      copy.root.Handle(), &FindReissueHook,
                                                      &withTexts, owner, Span<const Guid>(chosen));
        REQUIRE(rewritten);
        CHECK(rewritten.Value() == 2);
    }

    // reissueTexts가 없는 hook은 건너뛴다(0), hook 없는 원소 타입은 NotFound, hook 오류는 그대로다.
    {
        DetachedCopy copy(fixture, 23);
        REQUIRE(save(CorruptTextTarget, copy));
        ReissueHookUser withoutTexts{&SavePlacementHook};
        auto skipped = RewriteLevelPlacementTextIds(copy.registry, copy.registry.OwnerAccess(),
                                                    copy.root.Handle(), &FindReissueHook,
                                                    &withoutTexts, owner, Span<const Guid>(chosen));
        REQUIRE(skipped);
        CHECK(skipped.Value() == 0);
        ReissueHookUser none{};
        CHECK(RewriteLevelPlacementTextIds(copy.registry, copy.registry.OwnerAccess(),
                                           copy.root.Handle(), &FindReissueHook, &none, owner,
                                           Span<const Guid>(chosen))
                  .Error() == ErrorCode::NotFound);
        CHECK(RewriteLevelPlacementTextIds(copy.registry, copy.registry.OwnerAccess(),
                                           copy.root.Handle(), &FindReissueHook, &withTexts, owner,
                                           Span<const Guid>(chosen))
                  .Error() == ErrorCode::CorruptData);
    }

    // 인자·목록 꼴 거부, Level이 아닌 handle, 편입한 Level.
    {
        DetachedCopy copy(fixture, 24);
        REQUIRE(save(otherText, copy));
        ObjectRegistry& registry = copy.registry;
        const ObjectAccessContext access = registry.OwnerAccess();
        const ObjectHandle root = copy.root.Handle();
        const Guid unsorted[] = {otherText, chosenText};
        const Guid repeated[] = {chosenText, chosenText};
        const Guid withNull[] = {Guid{}, chosenText};
        const auto rejects = [&](Span<const Guid> list) noexcept {
            return RewriteLevelPlacementTextIds(registry, access, root, &FindReissueHook,
                                                &withTexts, owner, list)
                       .Error() == ErrorCode::InvalidArgument;
        };
        CHECK(rejects(Span<const Guid>()));
        CHECK(rejects(Span<const Guid>(unsorted)));
        CHECK(rejects(Span<const Guid>(repeated)));
        CHECK(rejects(Span<const Guid>(withNull)));
        CHECK(RewriteLevelPlacementTextIds(registry, access, root, nullptr, &withTexts, owner,
                                           Span<const Guid>(chosen))
                  .Error() == ErrorCode::InvalidArgument);
        CHECK(RewriteLevelPlacementTextIds(registry, access, root, &FindReissueHook, &withTexts,
                                           AssetId{}, Span<const Guid>(chosen))
                  .Error() == ErrorCode::InvalidArgument);
        auto copied = registry.Resolve<Level>(access, root);
        REQUIRE(copied);
        const Level* copiedLevel = copied.Value().Get().Value();
        REQUIRE(!copiedLevel->Actors().IsEmpty());
        CHECK(RewriteLevelPlacementTextIds(registry, access, copiedLevel->Actors()[0],
                                           &FindReissueHook, &withTexts, owner,
                                           Span<const Guid>(chosen))
                  .Error() == ErrorCode::TypeMismatch);
        // 거부한 호출은 원소를 바꾸지 않았다.
        CHECK(copiedLevel->Placements()[0].Get<SavePlacement>()->target.entity == chosenText);
    }

    CHECK(RewriteLevelPlacementTextIds(world.Objects(), world.Access(), level.Value(),
                                       &FindReissueHook, &withTexts, owner,
                                       Span<const Guid>(chosen))
              .Error() == ErrorCode::InvalidArgument);
}

// staged 판(Prefab 15.17절)은 게시 판과 같은 결과다: 트랜잭션 안에서 다시 매긴 뒤 Commit한 값과
// Commit 뒤 게시 판으로 다시 매긴 값이 같다(Actor entityGuid·같은 그래프 값은 새 값, 다른 값은
// 그대로). staged 판은 Level 노드를 거부한다(배치 원소는 게시 판만).
TEST(EntityRemap_StagedMatchesPublished) {
    RemapFixture fixture;
    REQUIRE(fixture.registered);
    const Guid asset = NewAsset;
    EntityRemapCallbacks callbacks;
    callbacks.issue = &IssueDuplicated;
    callbacks.user = const_cast<Guid*>(&asset);
    Guid stagedEntities[2];
    Guid stagedTargets[2];
    {
        StagedPair pair(fixture, 1);
        REQUIRE(pair.made);
        Array<EntityRemap> issued(fixture.allocator);
        REQUIRE(
            RemapStagedEntities(pair.transaction, fixture.types, pair.actors, callbacks, issued));
        CHECK(issued.Size() == 2);
        REQUIRE(pair.Commit());
        REQUIRE(pair.Read(stagedEntities, stagedTargets));
    }

    Guid publishedEntities[2];
    Guid publishedTargets[2];
    {
        StagedPair pair(fixture, 2);
        REQUIRE(pair.made);
        REQUIRE(pair.Commit());
        Array<EntityRemap> issued(fixture.allocator);
        REQUIRE(RemapEntities(pair.registry, fixture.types, pair.registry.OwnerAccess(),
                              pair.actors, callbacks, issued));
        REQUIRE(pair.Read(publishedEntities, publishedTargets));
    }

    const Guid newFirst = DeriveGuid(World::DuplicatedEntityDomain, asset, StagedPair::FirstEntity);
    const Guid newSecond =
        DeriveGuid(World::DuplicatedEntityDomain, asset, StagedPair::SecondEntity);
    CHECK(stagedEntities[0] == newFirst && stagedEntities[1] == newSecond);
    CHECK(stagedTargets[0] == newSecond && stagedTargets[1] == OtherLevelEntity);
    for (usize index = 0; index < 2; ++index) {
        CHECK(stagedEntities[index] == publishedEntities[index]);
        CHECK(stagedTargets[index] == publishedTargets[index]);
    }

    // Level 노드는 거부한다(아무것도 바꾸지 않는다).
    {
        StagedPair pair(fixture, 3);
        REQUIRE(pair.made);
        auto level = pair.transaction.Create<Level>(ObjectTypeIdOf<Level>());
        REQUIRE(level);
        const ObjectHandle nodes[] = {pair.actors[0], level.Value()};
        Array<EntityRemap> issued(fixture.allocator);
        auto rejected =
            RemapStagedEntities(pair.transaction, fixture.types, nodes, callbacks, issued);
        CHECK(!rejected && rejected.Error() == ErrorCode::InvalidArgument);
        auto actor = pair.transaction.Get<SaveActor>(pair.actors[0]);
        REQUIRE(actor);
        CHECK(actor.Value()->GetEntityGuid() == StagedPair::FirstEntity);
    }
}

// clearUnmatched(Prefab 15.16절 끝 검사): 대응표에 없는 빈 아닌 값을 빈 Guid로 쓰고 cleared를
// 부른다(게시·staged 모두). 거짓이면 그대로다. identity issue(from = to)와 함께 쓴다.
TEST(EntityRemap_ClearUnmatchedSoftEntityIds) {
    RemapFixture fixture;
    REQUIRE(fixture.registered);
    ClearingUser user;
    EntityRemapCallbacks callbacks;
    callbacks.issue = [](void*, Guid old) noexcept { return Result<Guid>::Success(old); };
    callbacks.cleared = &CountCleared;
    callbacks.user = &user;
    callbacks.clearUnmatched = true;
    for (uint32 staged = 0; staged < 2; ++staged) {
        user = ClearingUser{};
        StagedPair pair(fixture, 4 + staged);
        REQUIRE(pair.made);
        Array<EntityRemap> issued(fixture.allocator);
        if (staged != 0) {
            REQUIRE(RemapStagedEntities(pair.transaction, fixture.types, pair.actors, callbacks,
                                        issued));
            REQUIRE(pair.Commit());
        } else {
            REQUIRE(pair.Commit());
            REQUIRE(RemapEntities(pair.registry, fixture.types, pair.registry.OwnerAccess(),
                                  pair.actors, callbacks, issued));
        }

        Guid entities[2];
        Guid targets[2];
        REQUIRE(pair.Read(entities, targets));
        CHECK(entities[0] == StagedPair::FirstEntity && entities[1] == StagedPair::SecondEntity);
        CHECK(targets[0] == StagedPair::SecondEntity);
        CHECK(targets[1] == Guid{});
        CHECK(user.cleared == 1);
        CHECK(user.from == OtherLevelEntity);
        CHECK(user.object == pair.actors[1]);
        CHECK(user.node == 1);
    }

    // 거짓이면 대응표에 없는 값은 그대로다.
    callbacks.clearUnmatched = false;
    user = ClearingUser{};
    StagedPair pair(fixture, 6);
    REQUIRE(pair.made);
    Array<EntityRemap> issued(fixture.allocator);
    REQUIRE(RemapStagedEntities(pair.transaction, fixture.types, pair.actors, callbacks, issued));
    REQUIRE(pair.Commit());
    Guid entities[2];
    Guid targets[2];
    REQUIRE(pair.Read(entities, targets));
    CHECK(targets[1] == OtherLevelEntity);
    CHECK(user.cleared == 0);
}

} // namespace world_entity_remap_tests_file
