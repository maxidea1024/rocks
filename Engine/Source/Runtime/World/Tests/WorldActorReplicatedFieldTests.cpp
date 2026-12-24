#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Object/NetDirtySink.h>
#include <Object/PropertyPath.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/World.h>

// Actor와 Component의 복제 필드(소유자·원인·켜짐·숨김) 시험이다(Docs/Design/GameNetworking 6.22절).
// 복제가 받는 값처럼 필드로 바로 온 값이 World의 상태와 알림까지 이어지는지를 본다.
namespace rocks::test::world_actor_replicated_field_tests_file {

namespace {

constexpr double FieldStep = 1.0 / 60.0;

uint32 fieldOwnerNotices = 0;
ObjectHandle fieldOwnerActor;

void FieldHear(void*, World& world, const ActorNotice& notice) noexcept {
    if (notice.kind != ActorNoticeKind::OwnerChanged) {
        return;
    }

    ++fieldOwnerNotices;
    // 알림 안에서 새 값을 읽을 수 있다.
    auto owner =
        world.With<Actor>(notice.actor, [](Actor& value) noexcept { return value.Owner(); });
    CHECK(owner);
    fieldOwnerActor = owner ? owner.Value() : ObjectHandle{};
}

uint32 fieldDisables = 0;
// 시험이 Component의 OnDisable 안에서 부를 것이다.
void (*fieldOnDisable)(World& world, ObjectHandle owner) noexcept = nullptr;

class FieldActor final : public Actor {
    ROCKS_NATIVE_TYPE(FieldActor, Actor, 0x5d0c93b7e1f8462aull, 0xa4176ec5290bd83full)

public:
    explicit FieldActor(Allocator& allocator) noexcept : Actor(allocator) {
    }

    void OnDisable() noexcept override {
        ++fieldDisables;
    }
};

class FieldComponent final : public Component {
    ROCKS_NATIVE_TYPE(FieldComponent, Component, 0xc27e4b9a16d5380full, 0x8b3fd061c7e2954aull)

public:
    using Component::Component;

    void OnDisable() noexcept override {
        ++fieldDisables;
        if (fieldOnDisable != nullptr) {
            fieldOnDisable(GetWorld(), GetOwner());
        }
    }
};

// 복제 등록부 대신 변경 표시를 센다.
class FieldDirtySink final : public NetDirtySink {
public:
    void OnNetFieldDirty(ObjectHandle object, uint32) noexcept override {
        ++count;
        last = object;
    }

    void OnNetObjectReclaimed(ObjectHandle) noexcept override {
    }

    void OnNetTypeReplaced(ObjectHandle) noexcept override {
    }

    uint32 count = 0;
    ObjectHandle last;
};

struct FieldWorld {
    FieldWorld() noexcept : types(allocator), modules(types, allocator) {
        registered = RegisterWorldTypes(modules).IsOk();
        if (registered) {
            auto component = RegisterNativeClass<FieldComponent>(types);
            auto actor = RegisterNativeClass<FieldActor>(types);
            registered = component.IsOk() && actor.IsOk();
            if (registered) {
                tokens[0] = component.Value();
                tokens[1] = actor.Value();
            }
        }

        WorldDesc desc;
        desc.name = "ActorFields";
        desc.context = {0x4143544f52464c44ull, 1};
        desc.timeStep = {FieldStep, 0.25, 8};
        auto created = UniquePtr<World>::TryMake(allocator, failing, types, desc);
        if (created) {
            world = Move(created.Value());
        }

        fieldOwnerNotices = 0;
        fieldOwnerActor = {};
        fieldDisables = 0;
    }

    ~FieldWorld() {
        failing.DisableFailure();
        world.Reset();
        if (registered) {
            CHECK(types.Unregister(tokens[1]).IsOk());
            CHECK(types.Unregister(tokens[0]).IsOk());
        }

        CHECK(modules.Unregister().IsOk());
    }

    bool Ready() noexcept {
        return registered && world && world->Initialize().IsOk();
    }

    ObjectHandle Spawn(const SpawnParams& params = {}) noexcept {
        auto actor = world->SpawnActor<FieldActor>(params);
        CHECK(actor);
        return actor ? actor.Value() : ObjectHandle{};
    }

    // 필드 하나를 리플렉션으로 쓴다(생성 setter와 그 Apply를 지난다).
    Result<void> Write(TypeId type, ObjectHandle object, StringView field,
                       const FieldValue& value) noexcept {
        auto lease = types.Acquire(type);
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        PropertyPathBuffer path;
        if (auto parsed = ParsePropertyPath(lease.Value(), field, path); !parsed) {
            return Result<void>::Failure(parsed.Error());
        }

        return PathWrite(world->Objects(), world->Access(), object, path.View(), value);
    }

    Result<void> WriteBool(TypeId type, ObjectHandle object, StringView field,
                           bool value) noexcept {
        FieldValue boxed(allocator);
        boxed.kind = ValueKind::Bool;
        boxed.boolean = value;
        return Write(type, object, field, boxed);
    }

    Result<void> WriteActor(ObjectHandle object, StringView field, ObjectHandle value) noexcept {
        FieldValue boxed(allocator);
        boxed.kind = ValueKind::WeakObjectReference;
        boxed.reference = value;
        return Write(ObjectTypeIdOf<Actor>(), object, field, boxed);
    }

    ObjectHandle OwnerOf(ObjectHandle actor) noexcept {
        auto owner = world->With<Actor>(actor, [](Actor& value) noexcept { return value.Owner(); });
        CHECK(owner);
        return owner ? owner.Value() : ObjectHandle{};
    }

    Result<void> SetOwner(ObjectHandle actor, ObjectHandle owner) noexcept {
        return world->With<Actor>(actor,
                                  [owner](Actor& value) noexcept { return value.SetOwner(owner); });
    }

    SystemAllocator allocator;
    // World의 allocator다(메모리 부족 시험이 켠다).
    test::NFailAllocator failing{allocator};
    TypeRegistry types;
    ModuleRegistration modules;
    TypeRegistrationToken tokens[2] = {};
    bool registered = false;
    UniquePtr<World> world;
};

} // namespace

TEST(WorldActorFields_OwnerChangeIsHeardOnEveryPath) {
    FieldWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    REQUIRE(world.BeginPlay());
    REQUIRE(world.AddActorObserver(&FieldHear, nullptr));
    const ObjectHandle first = fixture.Spawn();
    const ObjectHandle second = fixture.Spawn();
    // Spawn 인자와 시작 전의 변경은 알리지 않는다. Starting에서 처음부터 본다.
    SpawnParams owned;
    owned.owner = first;
    const ObjectHandle actor = fixture.Spawn(owned);
    CHECK(fixture.OwnerOf(actor) == first);
    REQUIRE(fixture.SetOwner(actor, second));
    REQUIRE(fixture.SetOwner(actor, first));
    CHECK(fieldOwnerNotices == 0);
    REQUIRE(world.Tick(FieldStep));

    REQUIRE(fixture.SetOwner(actor, second));
    CHECK(fieldOwnerNotices == 1 && fieldOwnerActor == second);
    // 같은 값은 변경이 아니다.
    REQUIRE(fixture.SetOwner(actor, second));
    CHECK(fieldOwnerNotices == 1);
    // 필드로 바로 쓴 값도 알린다(되돌리기와 복제가 이 길이다).
    REQUIRE(fixture.WriteActor(actor, "owner", first));
    CHECK(fieldOwnerNotices == 2 && fieldOwnerActor == first);
    REQUIRE(fixture.SetOwner(actor, ObjectHandle{}));
    CHECK(fieldOwnerNotices == 3 && fieldOwnerActor.IsNull());

    // 거절한 변경은 값도 알림도 남기지 않는다.
    REQUIRE(fixture.SetOwner(first, actor));
    CHECK(fieldOwnerNotices == 4);
    CHECK(fixture.SetOwner(actor, first).Error() == ErrorCode::InvalidArgument);
    CHECK(fixture.OwnerOf(actor).IsNull() && fieldOwnerNotices == 4);

    // 파괴한 Actor의 정리가 끝난 뒤에는 알리지 않는다.
    REQUIRE(world.DestroyActor(actor));
    REQUIRE(world.Tick(FieldStep));
    CHECK(fieldOwnerNotices == 4);
    REQUIRE(world.RemoveActorObserver(&FieldHear, nullptr));
    REQUIRE(world.Shutdown());
}

TEST(WorldActorFields_ReceivedOwnerCycleEndsTheWalk) {
    FieldWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    const ObjectHandle a = fixture.Spawn();
    const ObjectHandle b = fixture.Spawn();
    const ObjectHandle c = fixture.Spawn();
    // 필드로 바로 쓰면 SetOwner의 고리 검사를 거치지 않는다. 복제에서 두 값의 순서가 엇갈린 상태다.
    REQUIRE(fixture.WriteActor(a, "owner", b));
    REQUIRE(fixture.WriteActor(b, "owner", a));
    CHECK(world.IsActorOwnedBy(a, b) && world.IsActorOwnedBy(b, a) && world.IsActorOwnedBy(a, a));
    CHECK(!world.IsActorOwnedBy(a, c) && !world.IsActorOwnedBy(c, a));
    // 자기가 자기의 소유자인 것도 고리다.
    REQUIRE(fixture.WriteActor(c, "owner", c));
    CHECK(!world.IsActorOwnedBy(c, a));
    // 고리로 이어지는 소유자를 주어도 걷기가 끝난다. c는 그 고리에 없으므로 받는다.
    CHECK(fixture.SetOwner(c, a));
    CHECK(fixture.OwnerOf(c) == a);
    // 고리는 소유자를 비우면 풀린다.
    CHECK(fixture.SetOwner(a, ObjectHandle{}));
    CHECK(fixture.SetOwner(b, c));
    CHECK(fixture.SetOwner(a, b).Error() == ErrorCode::InvalidArgument);
    CHECK(fixture.OwnerOf(a).IsNull() && fixture.OwnerOf(b) == c);
    REQUIRE(world.Shutdown());
}

TEST(WorldActorFields_OwnerWalkFindsEveryAncestorAndLeavesLongCycles) {
    FieldWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    constexpr usize Count = 21;
    ObjectHandle chain[Count];
    for (ObjectHandle& actor : chain) {
        actor = fixture.Spawn();
    }

    const ObjectHandle outside = fixture.Spawn();
    for (usize index = 0; index + 1 < Count; ++index) {
        REQUIRE(fixture.SetOwner(chain[index], chain[index + 1]));
    }

    for (usize index = 0; index < Count; ++index) {
        CHECK(world.IsActorOwnedBy(chain[0], chain[index]));
        CHECK(world.IsActorOwnedBy(chain[index], chain[0]) == (index == 0));
    }

    CHECK(!world.IsActorOwnedBy(chain[0], outside));
    CHECK(!world.IsActorOwnedBy(chain[0], ObjectHandle{}));
    CHECK(!world.IsActorOwnedBy(ObjectHandle{}, chain[0]));
    // 끝을 사슬의 곳곳에 이어 꼬리와 고리의 길이를 바꾼다. 모든 조상을 찾고 걷기는 끝난다.
    for (usize entry = 0; entry < Count; ++entry) {
        REQUIRE(fixture.WriteActor(chain[Count - 1], "owner", chain[entry]));
        CHECK(!world.IsActorOwnedBy(chain[0], outside));
        for (const ObjectHandle actor : chain) {
            CHECK(world.IsActorOwnedBy(chain[0], actor));
        }
    }

    // 사슬 가운데가 사라지면 거기서 끝난다.
    REQUIRE(world.BeginPlay());
    REQUIRE(world.DestroyActor(chain[10]));
    REQUIRE(world.Tick(FieldStep));
    CHECK(world.IsActorOwnedBy(chain[0], chain[9]) && !world.IsActorOwnedBy(chain[0], chain[11]));
    REQUIRE(world.Shutdown());
}

TEST(WorldActorFields_ValuesWrittenBeforeFinishReachTheWorld) {
    FieldWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    REQUIRE(world.BeginPlay());
    auto actor = world.SpawnActorDeferred<FieldActor>();
    REQUIRE(actor);
    // 만들고 끝내기 전에 온 첫 값이다. 장부의 사본도 끝낼 때 맞는다(미룬 효과를 돌리기 전이다).
    REQUIRE(fixture.WriteBool(ObjectTypeIdOf<Actor>(), actor.Value(), "hidden", true));
    REQUIRE(fixture.WriteBool(ObjectTypeIdOf<Actor>(), actor.Value(), "enabled", false));
    REQUIRE(world.FinishSpawning(actor.Value()));
    CHECK(world.IsActorHiddenInGame(actor.Value()));
    REQUIRE(world.Tick(FieldStep));
    CHECK(world.IsActorHiddenInGame(actor.Value()));
    // 꺼진 채 태어났으므로 끄는 hook은 없다.
    CHECK(fieldDisables == 0);
    REQUIRE(world.Shutdown());
}

TEST(WorldActorFields_EffectsSurviveAFullQueue) {
    FieldWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    REQUIRE(world.BeginPlay());
    const ObjectHandle actor = fixture.Spawn();
    const ObjectHandle other = fixture.Spawn();
    auto component = world.AddComponent<FieldComponent>(other);
    REQUIRE(component);
    REQUIRE(world.Tick(FieldStep));
    CHECK(!world.HasDeferredEditEffects());

    // 대기열이 자라지 못해도 효과를 버리지 않는다. 값은 이미 새 값이다.
    fixture.failing.FailFromAttempt(1);
    const bool wroteActor =
        fixture.WriteBool(ObjectTypeIdOf<Actor>(), actor, "enabled", false).IsOk();
    const bool wroteComponent =
        fixture.WriteBool(ObjectTypeIdOf<Component>(), component.Value(), "enabled", false).IsOk();
    fixture.failing.DisableFailure();
    CHECK(wroteActor && wroteComponent);
    CHECK(world.DeferredEditEffectCount() == 0 && world.HasDeferredEditEffects());
    CHECK(world.HasPendingFrameUpdates());
    CHECK(fieldDisables == 0);

    world.FlushDeferredEditEffects();
    CHECK(fieldDisables == 2);
    CHECK(!world.HasDeferredEditEffects());
    // 다시 돌려도 같은 효과를 되풀이하지 않는다.
    world.FlushDeferredEditEffects();
    CHECK(fieldDisables == 2);
    REQUIRE(world.Shutdown());
}

// 전부 훑는 동안 hook이 Actor와 Component를 더하고 빼도 남은 효과를 모두 돌린다.
TEST(WorldActorFields_FullScanSurvivesHooksThatChangeTheWorld) {
    FieldWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    REQUIRE(world.BeginPlay());
    constexpr usize Count = 6;
    ObjectHandle actors[Count];
    ObjectHandle parts[Count];
    for (usize index = 0; index < Count; ++index) {
        actors[index] = fixture.Spawn();
        auto part = world.AddComponent<FieldComponent>(actors[index]);
        REQUIRE(part);
        parts[index] = part.Value();
    }

    REQUIRE(world.Tick(FieldStep));
    fixture.failing.FailFromAttempt(1);
    bool wrote = true;
    for (usize index = 0; index < Count; ++index) {
        wrote =
            fixture.WriteBool(ObjectTypeIdOf<Actor>(), actors[index], "hidden", true).IsOk() &&
            fixture.WriteBool(ObjectTypeIdOf<Component>(), parts[index], "enabled", false).IsOk() &&
            wrote;
    }

    fixture.failing.DisableFailure();
    CHECK(wrote && world.HasDeferredEditEffects() && world.DeferredEditEffectCount() == 0);
    fieldOnDisable = [](World& changing, ObjectHandle owner) noexcept {
        CHECK(changing.AddComponent<FieldComponent>(owner));
        CHECK(changing.SpawnActor<FieldActor>());
        CHECK(changing.DestroyActor(owner));
    };
    world.FlushDeferredEditEffects();
    fieldOnDisable = nullptr;
    CHECK(fieldDisables == Count);
    CHECK(!world.HasDeferredEditEffects());
    for (const ObjectHandle actor : actors) {
        CHECK(world.IsActorHiddenInGame(actor));
    }

    REQUIRE(world.Tick(FieldStep));
    REQUIRE(world.Shutdown());
}

// 값을 바꾸는 공개 함수가 복제에 변경을 표시한다.
TEST(WorldActorFields_ChangesAreMarkedForReplication) {
    FieldWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    const ObjectHandle actor = fixture.Spawn();
    const ObjectHandle other = fixture.Spawn();
    auto part = world.AddComponent<FieldComponent>(actor);
    REQUIRE(part);
    FieldDirtySink sink;
    REQUIRE(world.Objects().SetNetDirtySink(world.Access(), &sink));
    REQUIRE(world.Objects().WatchNetDirty(world.Access(), actor));
    REQUIRE(world.Objects().WatchNetDirty(world.Access(), part.Value()));
    const auto marks = [&sink](ObjectHandle object) noexcept {
        const bool one = sink.count == 1 && sink.last == object;
        sink.count = 0;
        return one;
    };
    REQUIRE(fixture.SetOwner(actor, other));
    CHECK(marks(actor));
    REQUIRE(fixture.SetOwner(actor, other));
    CHECK(sink.count == 0);
    REQUIRE(world.With<Actor>(
        actor, [other](Actor& value) noexcept { return value.SetInstigator(other); }));
    CHECK(marks(actor));
    REQUIRE(
        world.With<Actor>(actor, [](Actor& value) noexcept { return value.SetEnabled(false); }));
    CHECK(marks(actor));
    REQUIRE(world.With<Actor>(
        actor, [](Actor& value) noexcept { return value.SetActorHiddenInGame(true); }));
    CHECK(marks(actor));
    REQUIRE(world.With<Component>(
        part.Value(), [](Component& value) noexcept { return value.SetEnabled(false); }));
    CHECK(marks(part.Value()));
    REQUIRE(world.Objects().UnwatchNetDirty(world.Access(), part.Value()));
    REQUIRE(world.Objects().UnwatchNetDirty(world.Access(), actor));
    REQUIRE(world.Objects().SetNetDirtySink(world.Access(), nullptr));
    REQUIRE(world.Shutdown());
}

TEST(WorldActorFields_OwnerAndInstigatorAreReplicatedAndNotSaved) {
    FieldWorld fixture;
    REQUIRE(fixture.Ready());
    auto actor = fixture.types.Acquire(ObjectTypeIdOf<Actor>());
    REQUIRE(actor);
    uint32 found = 0;
    for (const FieldSchema& field : actor.Value().Schema().fields) {
        const StringView name(field.toolName.Data(), field.toolName.Size());
        const bool link = name == StringView("owner") || name == StringView("instigator");
        if (link) {
            CHECK(HasFlag(field.flags, FieldFlags::Transient));
        }

        if (link || name == StringView("enabled") || name == StringView("hidden")) {
            CHECK(field.net != nullptr);
            ++found;
        } else {
            CHECK(field.net == nullptr);
        }
    }

    CHECK(found == 4);
}

} // namespace rocks::test::world_actor_replicated_field_tests_file
