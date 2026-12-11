#include <Base/InitializerList.h>
#include <ContentHashing/DeriveGuid.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Object/ConstructionContext.h>
#include <Object/ObjectSlotHold.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Level.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <World/WorldCreationPermit.h>
#include <WorldTestFixtures/PrefabOverrideFixture.generated.h>
#include <WorldTestFixtures/SaveFixture.generated.h>
#include <WorldTestFixtures/SubobjectFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// 레벨 배치 기록 시험이다(Docs/Design/Prefab/11-Pf5Placement.ko.md 14.7절 PF5e1): Level placements
// 필드 왕복, SetLevelPlacements 오류, 원소 타입별 hook 표, 편입 뒤 펼치기·저장 직전 다시 만들기,
// 레벨 인스턴스 Level의 묶음 편입 ID 유도, 펼친 Actor의 되살릴 삭제 거부.
namespace rocks::world_level_placement_tests_file {

using world_fixture::PrefabOverridePoint;
using world_fixture::PrefabOverrideTag;
using world_fixture::SaveWeakPlacement;
using world_fixture::SubobjectActor;

namespace {

// hook 표 한도를 넘기는 시험의 합성 TypeId 위쪽 값이다(등록 여부는 묶기가 보지 않는다).
constexpr uint64 SyntheticTypeHigh = 0x7A9E000000000000ull;
// 레벨 인스턴스 Guid 위쪽 값이다.
constexpr uint64 InstanceGuidHigh = 0x1A57A1CE00000000ull;

struct PlacementWorld {
    explicit PlacementWorld(uint64 context) noexcept : types(allocator), modules(types, allocator) {
        registered = RegisterWorldTypes(modules).IsOk() &&
                     generated::WorldTestFixtures::RegisterModuleTypes(modules).IsOk();
        WorldDesc desc;
        desc.name = "Placement";
        desc.context = {0x504c4143ull, context};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (created) {
            world = Move(created.Value());
        }
    }

    ~PlacementWorld() {
        world.Reset();
        CHECK(modules.Unregister().IsOk());
    }

    bool Ready() noexcept {
        return registered && world.Get() != nullptr && world->Initialize().IsOk();
    }

    // x 값을 가진 Point 원소다.
    InstancedStruct<> Point(int32 x) noexcept {
        InstancedStruct<> value;
        if (value.Emplace<PrefabOverridePoint>(types, allocator)) {
            value.Get<PrefabOverridePoint>()->x = x;
        }

        return value;
    }

    // level 값을 가진 Tag 원소다.
    InstancedStruct<> Tag(int32 level) noexcept {
        InstancedStruct<> value;
        if (value.Emplace<PrefabOverrideTag>(types, allocator)) {
            value.Get<PrefabOverrideTag>()->level = level;
        }

        return value;
    }

    // level의 배치 기록을 (Point면 x, Tag면 1000 + level) 값 목록으로 읽는다(빈 원소 -1).
    bool Values(ObjectHandle level, Array<int32>& out) noexcept {
        out.Clear();
        return world
            ->With<Level>(level,
                          [&](Level& value) noexcept {
                              for (const InstancedStruct<>& element : value.Placements()) {
                                  int32 read = -1;
                                  if (const auto* point = element.Get<PrefabOverridePoint>()) {
                                      read = point->x;
                                  } else if (const auto* tag = element.Get<PrefabOverrideTag>()) {
                                      read = 1000 + tag->level;
                                  }

                                  (void)out.TryPushBack(read);
                              }
                          })
            .IsOk();
    }

    // source Level을 저장해 이 World registry로 다시 읽고 instance 레벨 인스턴스로 편입한다.
    Result<ObjectHandle> AdoptCopy(ObjectHandle source, Guid instance) noexcept {
        auto bytes = SaveObjectGraph(allocator, world->Objects(), world->Access(), source);
        if (!bytes) {
            return Result<ObjectHandle>::Failure(bytes.Error());
        }

        auto permit = world->BeginExternalCreation();
        if (!permit) {
            return Result<ObjectHandle>::Failure(permit.Error());
        }

        ObjectGraphLoadOptions load;
        load.worldOnlyCreationKey = permit.Value().CreationKey();
        auto root = LoadObjectGraph(allocator, world->Objects(), types, world->Access(),
                                    bytes.Value().View(), load);
        permit.Value().Release();
        if (!root) {
            return Result<ObjectHandle>::Failure(root.Error());
        }

        LevelAdoptOptions options;
        options.levelInstanceGuid = instance;
        auto adopted = world->AdoptLevel(Move(root.Value()), Move(options));
        if (!adopted) {
            return Result<ObjectHandle>::Failure(adopted.Error());
        }

        return Result<ObjectHandle>::Success(adopted.Value().level);
    }

    // SubobjectActor 하나를 바깥 생성 허가로 만들어 Commit한다.
    bool Build(RootRef<Object>& out) noexcept {
        auto permit = world->BeginExternalCreation();
        if (!permit) {
            return false;
        }

        auto context = permit.Value().CreateContext(allocator);
        if (!context) {
            return false;
        }

        auto actor = context.Value()->Create<Actor>(ObjectTypeIdOf<SubobjectActor>());
        if (!actor) {
            return false;
        }

        ObjectHandle subobjects[MaxClassSubobjects];
        if (!context.Value()->CreateDeclaredSubobjects(
                actor.Value(), Span<ObjectHandle>(subobjects, MaxClassSubobjects))) {
            return false;
        }

        const ObjectHandle root = actor.Value();
        return context.Value()
            ->Commit(Span<const ObjectHandle>(&root, 1), Span<RootRef<Object>>(&out, 1))
            .IsOk();
    }

    // Actor 하나를 local Entity ID로 level의 실행 중 생성 목록에 편입한다(ledger가 0이 아니면 그
    // 장부 칸 — 펼친 prefab 인스턴스처럼).
    Result<ObjectHandle> AdoptOne(ObjectHandle level, Guid local, uint32 ledger = 0) noexcept {
        RootRef<Object> held;
        if (!Build(held)) {
            return Result<ObjectHandle>::Failure(ErrorCode::InvalidArgument);
        }

        const ObjectHandle actor = held.Handle();
        ActorAdoptGroup group;
        group.actorCount = 1;
        group.ledgerEntry = ledger;
        ActorAdoptOptions options;
        options.level = level;
        options.entityIds = Span<const Guid>(&local, 1);
        options.groups = Span<const ActorAdoptGroup>(&group, 1);
        auto adopted = world->AdoptActors(Span<RootRef<Object>>(&held, 1), options);
        if (!adopted) {
            return Result<ObjectHandle>::Failure(adopted.Error());
        }

        return Result<ObjectHandle>::Success(actor);
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    bool registered = false;
    UniquePtr<World> world;
};

// hook 호출을 남기는 기록이다.
struct HookLog {
    explicit HookLog(Allocator& allocator) noexcept : elements(allocator) {
    }

    uint32 spawnCalls = 0;
    uint32 syncCalls = 0;
    Array<uint32> elements;
    // spawn이 돌려줄 실패 수·오류다(error가 None이 아니면 오류).
    uint32 failures = 0;
    ErrorCode error = ErrorCode::None;
    // sync가 더할 Point 값과 다른 타입을 섞을지다.
    int32 syncValues[2] = {0, 0};
    usize syncCount = 0;
    bool syncWrongType = false;
    // 마지막 sync가 받은 까닭이다.
    LevelPlacementSyncPurpose purpose = LevelPlacementSyncPurpose::Save;
    PlacementWorld* env = nullptr;
};

Result<uint32> RecordSpawn(World&, ObjectHandle, Span<const uint32> elements, void* user) noexcept {
    HookLog& log = *static_cast<HookLog*>(user);
    ++log.spawnCalls;
    for (const uint32 element : elements) {
        (void)log.elements.TryPushBack(element);
    }

    if (log.error != ErrorCode::None) {
        return Result<uint32>::Failure(log.error);
    }

    return Result<uint32>::Success(log.failures);
}

Result<void> RecordSync(World&, ObjectHandle, LevelPlacementSyncPurpose purpose,
                        Array<InstancedStruct<>>& out, void* user) noexcept {
    HookLog& log = *static_cast<HookLog*>(user);
    ++log.syncCalls;
    log.purpose = purpose;
    for (usize index = 0; index < log.syncCount; ++index) {
        if (auto pushed = out.TryPushBack(log.env->Point(log.syncValues[index])); !pushed) {
            return pushed;
        }
    }

    if (log.syncWrongType) {
        return out.TryPushBack(log.env->Tag(9));
    }

    return Result<void>::Success();
}

// 배치 hook 안에서 부른 배치 API 결과다(재진입 시험).
struct ReentryLog {
    World* world = nullptr;
    PlacementWorld* env = nullptr;
    ObjectHandle level;
    bool destroyLevel = false;
    uint32 calls = 0;
    ErrorCode bind = ErrorCode::None;
    ErrorCode unbind = ErrorCode::None;
    ErrorCode set = ErrorCode::None;
    ErrorCode spawn = ErrorCode::None;
    ErrorCode sync = ErrorCode::None;
};

ErrorCode ErrorOf(const Result<void>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
}

Result<uint32> ReenterSpawn(World& world, ObjectHandle level, Span<const uint32>,
                            void* user) noexcept;

// hook 안에서 배치 API를 모두 불러 결과를 log에 적는다(destroyLevel이면 Level 파괴 요청만).
void Reenter(World& world, ObjectHandle level, ReentryLog& log) noexcept {
    ++log.calls;
    if (log.destroyLevel) {
        (void)world.DestroyLevel(level);
        return;
    }

    LevelPlacementHooks hooks;
    hooks.spawn = &ReenterSpawn;
    log.bind = ErrorOf(world.BindLevelPlacementHooks(Guid{SyntheticTypeHigh, 99}, hooks));
    log.unbind = ErrorOf(world.UnbindLevelPlacementHooks(GeneratedType<PrefabOverrideTag>::Id()));
    Array<InstancedStruct<>> other(log.env->allocator);
    (void)other.TryPushBack(log.env->Point(9));
    log.set = ErrorOf(world.SetLevelPlacements(level, Move(other)));
    auto nested = world.SpawnLevelPlacements(level);
    log.spawn = nested ? ErrorCode::None : nested.Error();
    log.sync = ErrorOf(world.SyncLevelPlacements(level, LevelPlacementSyncPurpose::Save));
}

Result<uint32> ReenterSpawn(World& world, ObjectHandle level, Span<const uint32>,
                            void* user) noexcept {
    Reenter(world, level, *static_cast<ReentryLog*>(user));
    return Result<uint32>::Success(0);
}

// 원소를 내지 않는 sync hook이다(그 타입 원소는 동기화 뒤 사라진다).
Result<void> ReenterSync(World& world, ObjectHandle level, LevelPlacementSyncPurpose,
                         Array<InstancedStruct<>>&, void* user) noexcept {
    Reenter(world, level, *static_cast<ReentryLog*>(user));
    return Result<void>::Success();
}

bool AllBusy(const ReentryLog& log) noexcept {
    return log.bind == ErrorCode::Busy && log.unbind == ErrorCode::Busy &&
           log.set == ErrorCode::Busy && log.spawn == ErrorCode::Busy &&
           log.sync == ErrorCode::Busy;
}

Result<void> NoSync(World&, ObjectHandle, LevelPlacementSyncPurpose, Array<InstancedStruct<>>&,
                    void*) noexcept {
    return Result<void>::Success();
}

void IgnoreRelease(ObjectHandle, uint32, uint32, void*) noexcept {
}

LevelPlacementHooks Hooks(HookLog& log, bool sync) noexcept {
    LevelPlacementHooks hooks;
    hooks.spawn = &RecordSpawn;
    hooks.sync = sync ? &RecordSync : nullptr;
    hooks.user = &log;
    return hooks;
}

bool Same(const Array<int32>& values, std::initializer_list<int32> expected) noexcept {
    if (values.Size() != expected.size()) {
        return false;
    }

    usize index = 0;
    for (const int32 value : expected) {
        if (values[index++] != value) {
            return false;
        }
    }

    return true;
}

} // namespace

// placements 필드는 Level 그래프 저장·읽기로 원소 타입과 값 그대로 왕복한다(레벨 인스턴스
// 편입 포함).
TEST(LevelPlacement_FieldRoundTripsThroughGraph) {
    PlacementWorld env(1);
    REQUIRE(env.Ready());
    World& world = *env.world;
    auto source = world.CreateLevel("Source");
    REQUIRE(source);
    Array<InstancedStruct<>> placements(env.allocator);
    REQUIRE(placements.TryPushBack(env.Point(3)));
    REQUIRE(placements.TryPushBack(env.Tag(7)));
    REQUIRE(world.SetLevelPlacements(source.Value(), Move(placements)));

    auto copy = env.AdoptCopy(source.Value(), Guid{InstanceGuidHigh, 1});
    REQUIRE(copy);
    Array<int32> values(env.allocator);
    REQUIRE(env.Values(copy.Value(), values));
    CHECK(Same(values, {3, 1007}));
    REQUIRE(world.Shutdown());
}

// SetLevelPlacements 오류는 아무것도 바꾸지 않는다: 모르는 Level StaleHandle, 파괴 대기
// Destroyed, 한도 초과 CapacityExceeded, 빈 원소 InvalidArgument.
TEST(LevelPlacement_SetRejectsWithoutChange) {
    PlacementWorld env(2);
    REQUIRE(env.Ready());
    World& world = *env.world;
    const ObjectHandle level = world.PersistentLevel();
    Array<InstancedStruct<>> first(env.allocator);
    REQUIRE(first.TryPushBack(env.Point(1)));
    REQUIRE(world.SetLevelPlacements(level, Move(first)));

    auto actor = world.SpawnActor<Actor>();
    REQUIRE(actor);
    Array<InstancedStruct<>> other(env.allocator);
    REQUIRE(other.TryPushBack(env.Point(2)));
    CHECK(world.SetLevelPlacements(actor.Value(), Move(other)).Error() == ErrorCode::StaleHandle);
    CHECK(other.Size() == 1);

    Array<InstancedStruct<>> withEmpty(env.allocator);
    REQUIRE(withEmpty.TryPushBack(env.Point(2)));
    REQUIRE(withEmpty.TryPushBack(InstancedStruct<>{}));
    CHECK(world.SetLevelPlacements(level, Move(withEmpty)).Error() == ErrorCode::InvalidArgument);
    CHECK(withEmpty.Size() == 2);

    Array<InstancedStruct<>> tooMany(env.allocator);
    REQUIRE(tooMany.TryResize(usize{MaxLevelPlacements} + 1));
    CHECK(world.SetLevelPlacements(level, Move(tooMany)).Error() == ErrorCode::CapacityExceeded);

    Array<int32> values(env.allocator);
    REQUIRE(env.Values(level, values));
    CHECK(Same(values, {1}));

    auto doomed = world.CreateLevel("Doomed");
    REQUIRE(doomed);
    SpawnParams inDoomed;
    inDoomed.level = doomed.Value();
    REQUIRE(world.SpawnActor<Actor>(inDoomed));
    REQUIRE(world.DestroyLevel(doomed.Value()));
    Array<InstancedStruct<>> late(env.allocator);
    REQUIRE(late.TryPushBack(env.Point(4)));
    CHECK(world.SetLevelPlacements(doomed.Value(), Move(late)).Error() == ErrorCode::Destroyed);
    CHECK(world.SpawnLevelPlacements(doomed.Value()).Error() == ErrorCode::Destroyed);
    CHECK(world.SyncLevelPlacements(doomed.Value(), LevelPlacementSyncPurpose::Save).Error() ==
          ErrorCode::Destroyed);
    REQUIRE(world.Shutdown());
}

// hook 표: 빈 타입·null spawn InvalidArgument, 같은 타입 AlreadyExists, 한도 CapacityExceeded, 풀기
// NotFound, 푼 자리에 다시 묶기.
TEST(LevelPlacement_HookTableRules) {
    PlacementWorld env(3);
    REQUIRE(env.Ready());
    World& world = *env.world;
    HookLog log(env.allocator);
    CHECK(world.BindLevelPlacementHooks(TypeId{}, Hooks(log, false)).Error() ==
          ErrorCode::InvalidArgument);
    LevelPlacementHooks empty;
    CHECK(world.BindLevelPlacementHooks(Guid{SyntheticTypeHigh, 1}, empty).Error() ==
          ErrorCode::InvalidArgument);

    for (uint64 index = 1; index <= MaxLevelPlacementHookTypes; ++index) {
        REQUIRE(world.BindLevelPlacementHooks(Guid{SyntheticTypeHigh, index}, Hooks(log, false)));
    }

    CHECK(world.BindLevelPlacementHooks(Guid{SyntheticTypeHigh, 1}, Hooks(log, false)).Error() ==
          ErrorCode::AlreadyExists);
    CHECK(world
              .BindLevelPlacementHooks(Guid{SyntheticTypeHigh, MaxLevelPlacementHookTypes + 1},
                                       Hooks(log, false))
              .Error() == ErrorCode::CapacityExceeded);
    REQUIRE(world.UnbindLevelPlacementHooks(Guid{SyntheticTypeHigh, 2}));
    CHECK(world.UnbindLevelPlacementHooks(Guid{SyntheticTypeHigh, 2}).Error() ==
          ErrorCode::NotFound);
    CHECK(world.BindLevelPlacementHooks(Guid{SyntheticTypeHigh, MaxLevelPlacementHookTypes + 1},
                                        Hooks(log, false)));
    REQUIRE(world.Shutdown());
}

// 펼치기: 원소를 타입별로 나눠 묶인 hook에 오름차순 위치로 넘기고, hook 없는 타입은 실패로 센다.
// hook 오류·계약을 넘는 실패 수는 그 타입 원소 전부가 실패다. 빈 기록은 hook을 부르지 않는다.
TEST(LevelPlacement_SpawnDispatchesByElementType) {
    PlacementWorld env(4);
    REQUIRE(env.Ready());
    World& world = *env.world;
    const ObjectHandle level = world.PersistentLevel();
    HookLog log(env.allocator);
    REQUIRE(
        world.BindLevelPlacementHooks(GeneratedType<PrefabOverridePoint>::Id(), Hooks(log, false)));
    auto none = world.SpawnLevelPlacements(level);
    REQUIRE(none);
    CHECK(none.Value() == 0);
    CHECK(log.spawnCalls == 0);

    Array<InstancedStruct<>> placements(env.allocator);
    REQUIRE(placements.TryPushBack(env.Point(1)));
    REQUIRE(placements.TryPushBack(env.Tag(2)));
    REQUIRE(placements.TryPushBack(env.Point(3)));
    REQUIRE(placements.TryPushBack(env.Tag(4)));
    REQUIRE(world.SetLevelPlacements(level, Move(placements)));

    log.failures = 1;
    auto spawned = world.SpawnLevelPlacements(level);
    REQUIRE(spawned);
    // Point 실패 1 + 묶인 hook 없는 Tag 2.
    CHECK(spawned.Value() == 3);
    CHECK(log.spawnCalls == 1);
    REQUIRE(log.elements.Size() == 2);
    CHECK(log.elements[0] == 0 && log.elements[1] == 2);

    log.failures = 0;
    log.error = ErrorCode::OutOfMemory;
    auto failed = world.SpawnLevelPlacements(level);
    REQUIRE(failed);
    CHECK(failed.Value() == 4);

    log.error = ErrorCode::None;
    log.failures = 5;
    auto overReported = world.SpawnLevelPlacements(level);
    REQUIRE(overReported);
    CHECK(overReported.Value() == 4);
    REQUIRE(world.Shutdown());
}

// 다시 만들기: sync가 묶인 타입(Point)은 hook 원소로 바꾸고 나머지(Tag — hook 없음)는 그 순서
// 그대로 옮겨 TypeId 순으로 잇는다. sync 없는 묶음만 있으면 아무것도 하지 않는다. hook이 다른
// 타입을 내면 InvalidArgument이고 기록은 그대로다.
TEST(LevelPlacement_SyncRebuildsSyncedTypesOnly) {
    PlacementWorld env(5);
    REQUIRE(env.Ready());
    World& world = *env.world;
    const ObjectHandle level = world.PersistentLevel();
    Array<InstancedStruct<>> placements(env.allocator);
    REQUIRE(placements.TryPushBack(env.Tag(1)));
    REQUIRE(placements.TryPushBack(env.Point(10)));
    REQUIRE(placements.TryPushBack(env.Tag(2)));
    REQUIRE(world.SetLevelPlacements(level, Move(placements)));

    HookLog log(env.allocator);
    log.env = &env;
    REQUIRE(
        world.BindLevelPlacementHooks(GeneratedType<PrefabOverridePoint>::Id(), Hooks(log, false)));
    REQUIRE(world.SyncLevelPlacements(level, LevelPlacementSyncPurpose::Save));
    Array<int32> values(env.allocator);
    REQUIRE(env.Values(level, values));
    CHECK(Same(values, {1001, 10, 1002}));

    REQUIRE(world.UnbindLevelPlacementHooks(GeneratedType<PrefabOverridePoint>::Id()));
    REQUIRE(
        world.BindLevelPlacementHooks(GeneratedType<PrefabOverridePoint>::Id(), Hooks(log, true)));
    log.syncValues[0] = 20;
    log.syncValues[1] = 21;
    log.syncCount = 2;
    REQUIRE(world.SyncLevelPlacements(level, LevelPlacementSyncPurpose::Tryout));
    CHECK(log.syncCalls == 1);
    CHECK(log.purpose == LevelPlacementSyncPurpose::Tryout);
    REQUIRE(env.Values(level, values));
    const bool pointFirst =
        GuidLess(GeneratedType<PrefabOverridePoint>::Id(), GeneratedType<PrefabOverrideTag>::Id());
    if (pointFirst) {
        CHECK(Same(values, {20, 21, 1001, 1002}));
    } else {
        CHECK(Same(values, {1001, 1002, 20, 21}));
    }

    log.syncWrongType = true;
    CHECK(world.SyncLevelPlacements(level, LevelPlacementSyncPurpose::Save).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(log.purpose == LevelPlacementSyncPurpose::Save);
    REQUIRE(env.Values(level, values));
    CHECK(values.Size() == 4);
    REQUIRE(world.Shutdown());
}

// 레벨 인스턴스 Level의 묶음 편입은 레벨 지역 ID를 본문 편입과 같은 식으로 유도한다: 같은 지역
// ID를 인스턴스 둘에 넣어도 겹치지 않고, 저장 값 entityGuid는 지역 값이다. 단독 Level은 지역 값이
// World 안 ID다.
TEST(LevelPlacement_AdoptActorsDerivesLevelInstanceIds) {
    PlacementWorld env(6);
    REQUIRE(env.Ready());
    World& world = *env.world;
    auto source = world.CreateLevel("Empty");
    REQUIRE(source);
    const Guid firstInstance{InstanceGuidHigh, 11};
    const Guid secondInstance{InstanceGuidHigh, 12};
    auto first = env.AdoptCopy(source.Value(), firstInstance);
    auto second = env.AdoptCopy(source.Value(), secondInstance);
    REQUIRE(first && second);
    CHECK(world.GetLevelInstanceGuid(first.Value()).Value() == firstInstance);
    CHECK(world.GetLevelInstanceGuid(source.Value()).Value() == Guid{});
    auto actorHandle = world.SpawnActor<Actor>();
    REQUIRE(actorHandle);
    CHECK(world.GetLevelInstanceGuid(actorHandle.Value()).Error() == ErrorCode::StaleHandle);

    const Guid local{0xE1, 7};
    auto inFirst = env.AdoptOne(first.Value(), local);
    auto inSecond = env.AdoptOne(second.Value(), local);
    auto alone = env.AdoptOne(source.Value(), local);
    REQUIRE(inFirst && inSecond && alone);
    const Guid firstId = DeriveGuid(World::LevelInstanceEntityDomain, firstInstance, local);
    const Guid secondId = DeriveGuid(World::LevelInstanceEntityDomain, secondInstance, local);
    CHECK(world.FindActorByEntityId(firstId) == inFirst.Value());
    CHECK(world.FindActorByEntityId(secondId) == inSecond.Value());
    CHECK(world.FindActorByEntityId(local) == alone.Value());
    auto stored = world.With<Actor>(inFirst.Value(),
                                    [](Actor& value) noexcept { return value.GetEntityGuid(); });
    REQUIRE(stored);
    CHECK(stored.Value() == local);
    // 같은 인스턴스 안 같은 지역 ID는 겹친다.
    CHECK(env.AdoptOne(first.Value(), local).Error() == ErrorCode::AlreadyExists);
    REQUIRE(world.Shutdown());
}

// 펼친 Actor(실행 중 생성 목록)의 되살릴 삭제는 Unsupported이고 아무것도 바꾸지 않는다(인스턴스
// 단위로 지운다). 영속 Actor는 그대로 된다.
TEST(LevelPlacement_ExpandedActorHoldDestroyRejected) {
    PlacementWorld env(7);
    REQUIRE(env.Ready());
    World& world = *env.world;
    REQUIRE(world.BindActorLedger(&IgnoreRelease, nullptr));
    auto expanded = env.AdoptOne(world.PersistentLevel(), Guid{0xE2, 1}, 1);
    REQUIRE(expanded);
    ObjectSlotHold hold;
    CHECK(world.DestroyActor(expanded.Value(), hold).Error() == ErrorCode::Unsupported);
    CHECK(hold.IsEmpty());
    CHECK(world.GetActorState(expanded.Value()).Value() == ActorState::Initialized);

    // 장부 칸 없는 실행 중 spawn Actor는 막지 않는다(펼친 prefab 인스턴스가 아니다).
    auto loose = env.AdoptOne(world.PersistentLevel(), Guid{0xE2, 2});
    REQUIRE(loose);
    CHECK(world.DestroyActor(loose.Value(), hold));
    CHECK(!hold.IsEmpty());
    REQUIRE(world.Settle());
    hold.Release();

    REQUIRE(world.Shutdown());
}

// 배치 hook 안에서는 배치 API가 Busy다(표·원소 위치·hook 수명이 바뀌지 않는다). hook이 Level을
// 파괴 요청하면 남은 타입은 부르지 않고 실패로 센다.
TEST(LevelPlacement_HookReentryIsBusy) {
    PlacementWorld env(8);
    REQUIRE(env.Ready());
    World& world = *env.world;
    auto level = world.CreateLevel("Reentry");
    REQUIRE(level);
    Array<InstancedStruct<>> placements(env.allocator);
    REQUIRE(placements.TryPushBack(env.Point(1)));
    REQUIRE(placements.TryPushBack(env.Tag(2)));
    REQUIRE(placements.TryPushBack(env.Tag(3)));
    REQUIRE(world.SetLevelPlacements(level.Value(), Move(placements)));

    ReentryLog first;
    first.world = &world;
    first.env = &env;
    ReentryLog second = first;
    LevelPlacementHooks pointHooks;
    pointHooks.spawn = &ReenterSpawn;
    pointHooks.sync = &NoSync;
    pointHooks.user = &first;
    LevelPlacementHooks tagHooks;
    tagHooks.spawn = &ReenterSpawn;
    tagHooks.user = &second;
    REQUIRE(world.BindLevelPlacementHooks(GeneratedType<PrefabOverridePoint>::Id(), pointHooks));
    REQUIRE(world.BindLevelPlacementHooks(GeneratedType<PrefabOverrideTag>::Id(), tagHooks));
    auto spawned = world.SpawnLevelPlacements(level.Value());
    REQUIRE(spawned);
    CHECK(spawned.Value() == 0);
    CHECK(first.calls == 1 && second.calls == 1);
    CHECK(AllBusy(first));
    Array<int32> values(env.allocator);
    REQUIRE(env.Values(level.Value(), values));
    CHECK(Same(values, {1, 1002, 1003}));

    // 앞 hook(Point — 먼저 묶음)이 Level을 파괴 요청하면 Tag 원소 둘은 실패다.
    first.destroyLevel = true;
    first.calls = 0;
    second.calls = 0;
    auto destroyed = world.SpawnLevelPlacements(level.Value());
    REQUIRE(destroyed);
    CHECK(destroyed.Value() == 2);
    CHECK(first.calls == 1 && second.calls == 0);
    REQUIRE(world.Shutdown());
}

// SetLevelPlacements는 원소를 Level 배열의 allocator로 복제하고 넘긴 배열을 비운다. weak 참조를
// 담은 원소는 InvalidArgument다(직접 대입은 Registry 참조 기록을 지나지 않는다).
TEST(LevelPlacement_SetClonesIntoLevelAllocator) {
    PlacementWorld env(9);
    REQUIRE(env.Ready());
    World& world = *env.world;
    const ObjectHandle level = world.PersistentLevel();
    SystemAllocator caller;
    Array<InstancedStruct<>> placements(caller);
    InstancedStruct<> point;
    REQUIRE(point.Emplace<PrefabOverridePoint>(env.types, caller));
    point.Get<PrefabOverridePoint>()->x = 6;
    REQUIRE(placements.TryPushBack(Move(point)));
    REQUIRE(world.SetLevelPlacements(level, Move(placements)));
    CHECK(placements.IsEmpty());
    auto owned = world.With<Level>(level, [&](Level& value) noexcept {
        return value.Placements().Size() == 1 && value.Placements()[0].GetAllocator() != &caller &&
               value.Placements()[0].Get<PrefabOverridePoint>()->x == 6;
    });
    REQUIRE(owned);
    CHECK(owned.Value());

    Array<InstancedStruct<>> weak(env.allocator);
    InstancedStruct<> holder;
    REQUIRE(holder.Emplace<SaveWeakPlacement>(env.types, env.allocator));
    REQUIRE(weak.TryPushBack(Move(holder)));
    CHECK(world.SetLevelPlacements(level, Move(weak)).Error() == ErrorCode::InvalidArgument);
    CHECK(weak.Size() == 1);
    Array<int32> values(env.allocator);
    REQUIRE(env.Values(level, values));
    CHECK(Same(values, {6}));
    REQUIRE(world.Shutdown());
}

// sync hook 안에서도 배치 API가 Busy다. sync hook이 Level을 파괴 요청하면 동기화는 Destroyed다.
TEST(LevelPlacement_SyncHookReentryIsBusy) {
    PlacementWorld env(10);
    REQUIRE(env.Ready());
    World& world = *env.world;
    auto level = world.CreateLevel("SyncReentry");
    REQUIRE(level);
    Array<InstancedStruct<>> placements(env.allocator);
    REQUIRE(placements.TryPushBack(env.Point(1)));
    REQUIRE(placements.TryPushBack(env.Tag(2)));
    REQUIRE(world.SetLevelPlacements(level.Value(), Move(placements)));

    ReentryLog log;
    log.world = &world;
    log.env = &env;
    LevelPlacementHooks hooks;
    hooks.spawn = &ReenterSpawn;
    hooks.sync = &ReenterSync;
    hooks.user = &log;
    REQUIRE(world.BindLevelPlacementHooks(GeneratedType<PrefabOverridePoint>::Id(), hooks));
    REQUIRE(world.SyncLevelPlacements(level.Value(), LevelPlacementSyncPurpose::Save));
    CHECK(log.calls == 1);
    CHECK(AllBusy(log));
    // Point는 sync가 아무것도 내지 않아 사라지고 sync 없는 Tag는 그대로다.
    Array<int32> values(env.allocator);
    REQUIRE(env.Values(level.Value(), values));
    CHECK(Same(values, {1002}));

    log.destroyLevel = true;
    CHECK(world.SyncLevelPlacements(level.Value(), LevelPlacementSyncPurpose::Save).Error() ==
          ErrorCode::Destroyed);
    CHECK(log.calls == 2);
    REQUIRE(world.Shutdown());
}

} // namespace rocks::world_level_placement_tests_file
