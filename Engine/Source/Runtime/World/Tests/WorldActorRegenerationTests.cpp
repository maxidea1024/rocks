#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/String.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Level.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

// Actor 재생성 도우미 시험이다(Docs/Design/ScriptRuntime/28-EI6-Plan.ko.md 32.38절 EI6c3): 기록,
// 즉시 종료(hook 순서·Entity 해제·자식 월드 위치 유지), 같은 Entity로 지연 생성, 되쓰기(부모·
// socket·자리, 자식 상대 transform·옛 component 대응·새 root 대체, owner·instigator, 꺼짐), 함께
// 재생성되는 부모, 검사 오류(모두 불변)다.
using namespace rocks;
namespace world_actor_regeneration_tests_file {

namespace {

constexpr double FrameSeconds = 1.0 / 60.0;
constexpr usize MaxHookEntries = 16;

enum class RegenHook : uint8 {
    Disable,
    Destroy,
};

struct RegenHookEntry {
    RegenHook hook = RegenHook::Disable;
    ObjectHandle actor;
};

// hook 기록이다(시험 하나 안에서만 쓴다 — 시작 때 비운다).
struct RegenHookLog {
    void Clear() noexcept {
        count = 0;
        busyWorld = nullptr;
        busyTarget = {};
        busyError = ErrorCode::None;
    }

    void Add(RegenHook hook, ObjectHandle actor) noexcept {
        if (count < MaxHookEntries) {
            entries[count++] = {hook, actor};
        }
    }

    RegenHookEntry entries[MaxHookEntries];
    usize count = 0;
    // 설정하면 OnDestroy가 hook 안에서 busyTarget을 끝내 보고 그 오류를 남긴다.
    World* busyWorld = nullptr;
    ObjectHandle busyTarget;
    ErrorCode busyError = ErrorCode::None;
};

RegenHookLog regenHooks;

class RegenActor final : public Actor {
    ROCKS_NATIVE_TYPE(RegenActor, Actor, 0x2b7e91c4d05a3f68ull, 0xc4196e8a72d3b05full)

public:
    explicit RegenActor(Allocator& allocator) noexcept : Actor(allocator) {
    }

    void OnDisable() noexcept override {
        regenHooks.Add(RegenHook::Disable, Handle());
    }

    void OnDestroy(EndPlayReason) noexcept override {
        regenHooks.Add(RegenHook::Destroy, Handle());
        if (regenHooks.busyWorld != nullptr) {
            const ObjectHandle target = regenHooks.busyTarget;
            auto ended = regenHooks.busyWorld->EndActorsForRegeneration(
                Span<const ObjectHandle>(&target, 1));
            regenHooks.busyError = ended ? ErrorCode::None : ended.Error();
        }
    }
};

struct RegenFixture {
    RegenFixture() noexcept : types(allocator), modules(types, allocator) {
        regenHooks.Clear();
        // Actor 기반 타입을 먼저 등록한다.
        const bool worldTypes = RegisterWorldTypes(modules).IsOk();
        auto token = RegisterNativeClass<RegenActor>(types);
        registered = worldTypes && token.IsOk();
        if (token) {
            this->token = token.Value();
            tokenHeld = true;
        }

        WorldDesc desc;
        desc.name = "ActorRegeneration";
        desc.context = {0x52474e52ull, 1u};
        desc.timeStep = {FrameSeconds, 0.25, 8};
        desc.kind = WorldKind::Game;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (created) {
            world = Move(created.Value());
        }
    }

    ~RegenFixture() {
        regenHooks.Clear();
        world.Reset();
        if (tokenHeld) {
            CHECK(types.Unregister(token).IsOk());
        }

        CHECK(modules.Unregister().IsOk());
    }

    // actor에 SceneComponent를 더한다(root면 대표로 둔다).
    ObjectHandle AddScene(ObjectHandle actor, bool root) noexcept {
        auto added = world->AddComponent<SceneComponent>(actor);
        if (!added) {
            return {};
        }

        if (root) {
            auto set = world->With<Actor>(actor, [&added](Actor& value) noexcept {
                return value.SetRootComponent(added.Value());
            });
            if (!set) {
                return {};
            }
        }

        return added.Value();
    }

    bool Attach(ObjectHandle child, ObjectHandle parent, StringView socket,
                const Vec3d& relative) noexcept {
        return world
            ->With<SceneComponent>(
                child,
                [&](SceneComponent& scene) noexcept -> Result<void> {
                    auto attached =
                        scene.AttachTo(parent, AttachmentRules::KeepRelativeTransform(), socket);
                    if (!attached) {
                        return attached;
                    }

                    return scene.SetRelativeLocation(relative);
                })
            .IsOk();
    }

    bool Place(ObjectHandle component, const Vec3d& relative) noexcept {
        return world
            ->With<SceneComponent>(component,
                                   [&relative](SceneComponent& scene) noexcept {
                                       return scene.SetRelativeLocation(relative);
                                   })
            .IsOk();
    }

    ObjectHandle ParentOf(ObjectHandle component) noexcept {
        auto parent = world->With<SceneComponent>(
            component, [](SceneComponent& scene) noexcept { return scene.Parent(); });
        return parent ? parent.Value() : ObjectHandle{};
    }

    Vec3d RelativeOf(ObjectHandle component) noexcept {
        auto relative = world->With<SceneComponent>(component, [](SceneComponent& scene) noexcept {
            return scene.RelativeTransform().translation;
        });
        return relative ? relative.Value() : Vec3d(-1.0, -1.0, -1.0);
    }

    Vec3d WorldOf(ObjectHandle component) noexcept {
        auto location = world->With<SceneComponent>(
            component, [](SceneComponent& scene) noexcept { return scene.WorldLocation(); });
        return location ? location.Value() : Vec3d(-1.0, -1.0, -1.0);
    }

    bool SocketIs(ObjectHandle component, StringView expected) noexcept {
        auto same =
            world->With<SceneComponent>(component, [expected](SceneComponent& scene) noexcept {
                return scene.AttachSocketName() == expected;
            });
        return same && same.Value();
    }

    ObjectHandle ChildAt(ObjectHandle parent, usize index) noexcept {
        auto child = world->With<SceneComponent>(parent, [index](SceneComponent& scene) noexcept {
            const Span<const ObjectHandle> children = scene.Children();
            return index < children.Size() ? children[index] : ObjectHandle{};
        });
        return child ? child.Value() : ObjectHandle{};
    }

    ActorState StateOf(ObjectHandle actor) noexcept {
        auto state =
            world->With<Actor>(actor, [](Actor& value) noexcept { return value.GetState(); });
        return state ? state.Value() : ActorState::PendingDestroy;
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    TypeRegistrationToken token;
    bool tokenHeld = false;
    bool registered = false;
    UniquePtr<World> world;
};

// 같은 재생성 묶음의 옛 → 새 대응표다.
struct RegenRemap {
    static constexpr usize MaxPairs = 8;

    void Add(ObjectHandle from, ObjectHandle to) noexcept {
        if (count < MaxPairs) {
            pairs[count][0] = from;
            pairs[count][1] = to;
            ++count;
        }
    }

    static ObjectHandle Map(void* user, ObjectHandle old) noexcept {
        const RegenRemap& self = *static_cast<const RegenRemap*>(user);
        for (usize index = 0; index < self.count; ++index) {
            if (self.pairs[index][0] == old) {
                return self.pairs[index][1];
            }
        }

        return old;
    }

    ObjectHandle pairs[MaxPairs][2];
    usize count = 0;
};

bool Near(const Vec3d& actual, const Vec3d& expected) noexcept {
    return actual.Equals(expected, 1.0e-9);
}

// Actor 필드(도구 이름 name)의 FieldId다(없으면 0).
Guid RegenActorField(StringView name) noexcept {
    for (const FieldSchema& field : GeneratedType<Actor>::Schema().fields) {
        const Span<const char> tool = field.toolName.IsEmpty() ? field.name : field.toolName;
        if (StringView(tool.Data(), tool.Size()) == name) {
            return field.id;
        }
    }

    return Guid{};
}

// fields가 필드 id를 옮길 필드로 담았는지다.
bool RegenCaptured(const ActorRegenerationFields& fields, Guid id) noexcept {
    for (const ActorRegenerationFieldShape& shape : fields.valueShapes) {
        if (shape.id == id) {
            return true;
        }
    }

    for (const ActorRegenerationFieldShape& shape : fields.referenceShapes) {
        if (shape.id == id) {
            return true;
        }
    }

    return false;
}

} // namespace

// 부모 Actor의 socket에 붙고 자식 Actor 둘이 root·둘째 component에 붙은 Actor를 기록·즉시 종료·
// 지연 생성·되쓰기·FinishSpawning한다.
TEST(ActorRegeneration_EndSpawnRestoreRoundTrip) {
    RegenFixture fixture;
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());

    auto holder = world.SpawnActor<RegenActor>();
    auto target = world.SpawnActor<RegenActor>();
    auto rider = world.SpawnActor<RegenActor>();
    auto badge = world.SpawnActor<RegenActor>();
    REQUIRE(holder && target && rider && badge);
    const ObjectHandle holderRoot = fixture.AddScene(holder.Value(), true);
    const ObjectHandle targetRoot = fixture.AddScene(target.Value(), true);
    const ObjectHandle targetArm = fixture.AddScene(target.Value(), false);
    const ObjectHandle riderRoot = fixture.AddScene(rider.Value(), true);
    const ObjectHandle badgeRoot = fixture.AddScene(badge.Value(), true);
    REQUIRE(!holderRoot.IsNull() && !targetRoot.IsNull() && !targetArm.IsNull());
    REQUIRE(!riderRoot.IsNull() && !badgeRoot.IsNull());
    REQUIRE(fixture.Place(holderRoot, Vec3d(100.0, 0.0, 0.0)));
    REQUIRE(fixture.Attach(targetRoot, holderRoot, "Grip", Vec3d(10.0, 0.0, 0.0)));
    REQUIRE(fixture.Attach(targetArm, targetRoot, {}, Vec3d(0.0, 20.0, 0.0)));
    REQUIRE(fixture.Attach(badgeRoot, targetRoot, "Pin", Vec3d(1.0, 2.0, 3.0)));
    REQUIRE(fixture.Attach(riderRoot, targetArm, {}, Vec3d(0.0, 0.0, 5.0)));
    REQUIRE(world.With<Actor>(target.Value(), [&](Actor& value) noexcept -> Result<void> {
        auto owned = value.SetOwner(holder.Value());
        if (!owned) {
            return owned;
        }

        return value.SetInstigator(badge.Value());
    }));
    const Guid entity = world.GetEntityId(target.Value());
    REQUIRE(!(entity == Guid{}));
    REQUIRE(world.With<Actor>(target.Value(),
                              [](Actor& value) noexcept { return value.SetLabel("Gate"); }));

    ActorRegenerationRecord record(fixture.allocator);
    REQUIRE(world.CaptureActorRegeneration(target.Value(), record));
    // 엔진 필드(32.52절 c5b): label은 옮기고 소유 목록·Root·Entity Guid(엔진 상태)는 옮기지 않는다.
    REQUIRE(record.fields.Size() == 1);
    CHECK(record.fields[0].object == target.Value());
    const Guid label = RegenActorField("label");
    const Guid components = RegenActorField("components");
    const Guid rootField = RegenActorField("rootComponent");
    const Guid entityField = RegenActorField("entityGuid");
    REQUIRE(!(label == Guid{}) && !(components == Guid{}));
    REQUIRE(!(rootField == Guid{}) && !(entityField == Guid{}));
    CHECK(RegenCaptured(record.fields[0], label));
    CHECK(!RegenCaptured(record.fields[0], components));
    CHECK(!RegenCaptured(record.fields[0], rootField));
    CHECK(!RegenCaptured(record.fields[0], entityField));
    CHECK(record.unrecordedFields == 0);
    CHECK(record.actor == target.Value());
    CHECK(record.type == ObjectTypeIdOf<RegenActor>());
    CHECK(record.level == world.PersistentLevel());
    CHECK(record.entityGuid == entity);
    CHECK(record.owner == holder.Value());
    CHECK(record.instigator == badge.Value());
    CHECK(record.enabled);
    CHECK(record.root == targetRoot);
    CHECK(Near(record.rootRelative.translation, Vec3d(10.0, 0.0, 0.0)));
    CHECK(record.parent == holderRoot);
    CHECK(record.parentSocket.View() == "Grip");
    CHECK(record.parentIndex == 0);
    // 같은 Actor 안 부착(arm)은 빠지고 다른 Actor의 component만 component 순서로 남는다.
    REQUIRE(record.children.Size() == 2);
    CHECK(record.children[0].child == badgeRoot);
    CHECK(record.children[0].parent == targetRoot);
    CHECK(record.children[0].socket.View() == "Pin");
    CHECK(Near(record.children[0].relative.translation, Vec3d(1.0, 2.0, 3.0)));
    CHECK(record.children[0].index == 1);
    CHECK(record.children[1].child == riderRoot);
    CHECK(record.children[1].parent == targetArm);
    CHECK(record.children[1].socket.IsEmpty());
    CHECK(Near(record.children[1].relative.translation, Vec3d(0.0, 0.0, 5.0)));
    CHECK(record.children[1].index == 0);

    // 즉시 종료: Disable → Destroy hook, Entity 해제, 붙은 자식은 월드 위치를 지키며 떨어진다.
    const Vec3d riderWorld = fixture.WorldOf(riderRoot);
    const Vec3d badgeWorld = fixture.WorldOf(badgeRoot);
    CHECK(Near(riderWorld, Vec3d(110.0, 20.0, 5.0)));
    const ObjectHandle ended[] = {target.Value()};
    REQUIRE(world.EndActorsForRegeneration(Span<const ObjectHandle>(ended, 1)));
    REQUIRE(regenHooks.count == 2);
    CHECK(regenHooks.entries[0].hook == RegenHook::Disable);
    CHECK(regenHooks.entries[0].actor == target.Value());
    CHECK(regenHooks.entries[1].hook == RegenHook::Destroy);
    CHECK(regenHooks.entries[1].actor == target.Value());
    CHECK(world.FindActorByEntityId(entity).IsNull());
    CHECK(world.GetEntityId(target.Value()) == Guid{});
    CHECK(fixture.ParentOf(riderRoot).IsNull());
    CHECK(fixture.ParentOf(badgeRoot).IsNull());
    CHECK(Near(fixture.WorldOf(riderRoot), riderWorld));
    CHECK(Near(fixture.WorldOf(badgeRoot), badgeWorld));
    CHECK(fixture.ChildAt(holderRoot, 0).IsNull());

    // 같은 Entity로 지연 생성한다(hook 없음). 새 revision의 root는 c5 대신 시험이 더한다.
    auto fresh = world.SpawnActorForRegeneration(record.type, record);
    REQUIRE(fresh);
    CHECK(fixture.StateOf(fresh.Value()) == ActorState::Constructed);
    CHECK(world.FindActorByEntityId(entity) == fresh.Value());
    const ObjectHandle freshRoot = fixture.AddScene(fresh.Value(), true);
    REQUIRE(!freshRoot.IsNull());

    // 되쓰기: arm은 새 revision에 없다 — rider는 새 root에 기록한 상대 값으로 붙는다.
    RegenRemap remap;
    remap.Add(target.Value(), fresh.Value());
    remap.Add(targetRoot, freshRoot);
    ActorRegenerationFieldOutcome carried;
    REQUIRE(
        world.RestoreActorRegeneration(fresh.Value(), record, &RegenRemap::Map, &remap, &carried));
    auto links = world.With<Actor>(fresh.Value(), [&](Actor& value) noexcept {
        return value.Owner() == holder.Value() && value.Instigator() == badge.Value() &&
               value.IsEnabled() && value.Label() == StringView("Gate");
    });
    CHECK(links && links.Value());
    CHECK(carried.written == record.fields[0].values.Size() + record.fields[0].references.Size());
    CHECK(carried.dropped == 0 && carried.lostObjects == 0);
    CHECK(fixture.ParentOf(freshRoot) == holderRoot);
    CHECK(fixture.SocketIs(freshRoot, "Grip"));
    CHECK(Near(fixture.RelativeOf(freshRoot), Vec3d(10.0, 0.0, 0.0)));
    CHECK(fixture.ChildAt(holderRoot, 0) == freshRoot);
    CHECK(fixture.ParentOf(badgeRoot) == freshRoot);
    CHECK(fixture.SocketIs(badgeRoot, "Pin"));
    CHECK(Near(fixture.RelativeOf(badgeRoot), Vec3d(1.0, 2.0, 3.0)));
    CHECK(fixture.ParentOf(riderRoot) == freshRoot);
    CHECK(Near(fixture.RelativeOf(riderRoot), Vec3d(0.0, 0.0, 5.0)));
    // badge(자리 1 → 끝), rider(자리 0) 순으로 붙였다.
    CHECK(fixture.ChildAt(freshRoot, 0) == riderRoot);
    CHECK(fixture.ChildAt(freshRoot, 1) == badgeRoot);

    regenHooks.count = 0;
    REQUIRE(world.FinishSpawning(fresh.Value()));
    CHECK(fixture.StateOf(fresh.Value()) == ActorState::Initialized);
    CHECK(Near(fixture.WorldOf(freshRoot), Vec3d(110.0, 0.0, 0.0)));
    CHECK(Near(fixture.WorldOf(badgeRoot), Vec3d(111.0, 2.0, 3.0)));

    // 끝낸 Actor는 파괴 대기에 남지 않는다(프레임 끝 정리가 hook을 다시 부르지 않는다).
    REQUIRE(world.Settle());
    CHECK(regenHooks.count == 0);
    REQUIRE(world.Shutdown());
}

// 같이 재생성되는 부모: 자식 Actor root는 새 부모 root에, owner는 새 부모로 옮긴다. 꺼진 Actor는
// 꺼진 채 되쓴다.
TEST(ActorRegeneration_ParentRegeneratedTogether) {
    RegenFixture fixture;
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());

    auto parent = world.SpawnActor<RegenActor>();
    auto child = world.SpawnActor<RegenActor>();
    REQUIRE(parent && child);
    const ObjectHandle parentRoot = fixture.AddScene(parent.Value(), true);
    const ObjectHandle childRoot = fixture.AddScene(child.Value(), true);
    REQUIRE(!parentRoot.IsNull() && !childRoot.IsNull());
    REQUIRE(fixture.Place(parentRoot, Vec3d(0.0, 50.0, 0.0)));
    REQUIRE(fixture.Attach(childRoot, parentRoot, {}, Vec3d(0.0, 0.0, 7.0)));
    REQUIRE(world.With<Actor>(child.Value(), [&](Actor& value) noexcept -> Result<void> {
        auto owned = value.SetOwner(parent.Value());
        if (!owned) {
            return owned;
        }

        return value.SetEnabled(false);
    }));

    ActorRegenerationRecord parentRecord(fixture.allocator);
    ActorRegenerationRecord childRecord(fixture.allocator);
    REQUIRE(world.CaptureActorRegeneration(parent.Value(), parentRecord));
    REQUIRE(world.CaptureActorRegeneration(child.Value(), childRecord));
    REQUIRE(parentRecord.children.Size() == 1);
    CHECK(parentRecord.children[0].child == childRoot);
    CHECK(!childRecord.enabled);

    // 위 SetEnabled(false)의 Disable hook은 세지 않는다.
    regenHooks.count = 0;
    const ObjectHandle ended[] = {parent.Value(), child.Value()};
    REQUIRE(world.EndActorsForRegeneration(Span<const ObjectHandle>(ended, 2)));
    // 꺼진 child는 Disable hook이 없다.
    REQUIRE(regenHooks.count == 3);
    CHECK(regenHooks.entries[0].hook == RegenHook::Disable);
    CHECK(regenHooks.entries[0].actor == parent.Value());
    CHECK(regenHooks.entries[1].hook == RegenHook::Destroy);
    CHECK(regenHooks.entries[1].actor == parent.Value());
    CHECK(regenHooks.entries[2].hook == RegenHook::Destroy);
    CHECK(regenHooks.entries[2].actor == child.Value());

    auto freshParent = world.SpawnActorForRegeneration(parentRecord.type, parentRecord);
    auto freshChild = world.SpawnActorForRegeneration(childRecord.type, childRecord);
    REQUIRE(freshParent && freshChild);
    const ObjectHandle freshParentRoot = fixture.AddScene(freshParent.Value(), true);
    const ObjectHandle freshChildRoot = fixture.AddScene(freshChild.Value(), true);
    REQUIRE(!freshParentRoot.IsNull() && !freshChildRoot.IsNull());

    RegenRemap remap;
    remap.Add(parent.Value(), freshParent.Value());
    remap.Add(parentRoot, freshParentRoot);
    remap.Add(child.Value(), freshChild.Value());
    remap.Add(childRoot, freshChildRoot);
    REQUIRE(world.RestoreActorRegeneration(freshParent.Value(), parentRecord, &RegenRemap::Map,
                                           &remap));
    REQUIRE(
        world.RestoreActorRegeneration(freshChild.Value(), childRecord, &RegenRemap::Map, &remap));
    // 부모 기록의 자식 항목은 묶음 안이라 건너뛰었다(옛 childRoot는 끝났다).
    CHECK(fixture.ChildAt(freshParentRoot, 0) == freshChildRoot);
    CHECK(fixture.ChildAt(freshParentRoot, 1).IsNull());
    CHECK(fixture.ParentOf(freshChildRoot) == freshParentRoot);
    CHECK(Near(fixture.RelativeOf(freshChildRoot), Vec3d(0.0, 0.0, 7.0)));
    CHECK(Near(fixture.RelativeOf(freshParentRoot), Vec3d(0.0, 50.0, 0.0)));
    auto links = world.With<Actor>(freshChild.Value(), [&](Actor& value) noexcept {
        return value.Owner() == freshParent.Value() && !value.IsEnabled();
    });
    CHECK(links && links.Value());

    REQUIRE(world.FinishSpawning(freshParent.Value()));
    REQUIRE(world.FinishSpawning(freshChild.Value()));
    CHECK(Near(fixture.WorldOf(freshChildRoot), Vec3d(0.0, 50.0, 7.0)));
    REQUIRE(world.Shutdown());
}

// 검사 오류는 아무것도 바꾸지 않는다: 남의 handle·파괴 대기·Constructed 기록, 목록에 섞인 잘못된
// Actor, 끝내지 않은 Entity, Constructed 아닌 되쓰기, hook 안 Busy.
TEST(ActorRegeneration_ChecksLeaveWorldUnchanged) {
    RegenFixture fixture;
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());

    auto live = world.SpawnActor<RegenActor>();
    auto doomed = world.SpawnActor<RegenActor>();
    auto deferred = world.SpawnActorDeferred<RegenActor>();
    REQUIRE(live && doomed && deferred);
    REQUIRE(world.DestroyActor(doomed.Value()));

    ActorRegenerationRecord record(fixture.allocator);
    CHECK(world.CaptureActorRegeneration(world.PersistentLevel(), record).Error() ==
          ErrorCode::StaleHandle);
    CHECK(world.CaptureActorRegeneration(doomed.Value(), record).Error() == ErrorCode::Destroyed);
    CHECK(world.CaptureActorRegeneration(deferred.Value(), record).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(record.actor.IsNull());

    const ObjectHandle withDoomed[] = {live.Value(), doomed.Value()};
    CHECK(world.EndActorsForRegeneration(Span<const ObjectHandle>(withDoomed, 2)).Error() ==
          ErrorCode::Destroyed);
    const ObjectHandle withLevel[] = {live.Value(), world.PersistentLevel()};
    CHECK(world.EndActorsForRegeneration(Span<const ObjectHandle>(withLevel, 2)).Error() ==
          ErrorCode::StaleHandle);
    CHECK(fixture.StateOf(live.Value()) == ActorState::Initialized);
    CHECK(regenHooks.count == 0);

    // 옛 Actor를 끝내지 않으면 Entity가 겹친다.
    REQUIRE(world.CaptureActorRegeneration(live.Value(), record));
    auto clash = world.SpawnActorForRegeneration(record.type, record);
    CHECK(!clash && clash.Error() == ErrorCode::AlreadyExists);

    // Constructed가 아닌 Actor에는 되쓰지 않는다. remap이 없어도 InvalidArgument다.
    RegenRemap remap;
    CHECK(world.RestoreActorRegeneration(live.Value(), record, &RegenRemap::Map, &remap).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(world.RestoreActorRegeneration(deferred.Value(), record, nullptr, nullptr).Error() ==
          ErrorCode::InvalidArgument);

    // hook(프레임 끝 정리의 OnDestroy) 안에서는 Busy이고 대상은 그대로다.
    regenHooks.busyWorld = &world;
    regenHooks.busyTarget = live.Value();
    REQUIRE(world.Settle());
    CHECK(regenHooks.busyError == ErrorCode::Busy);
    regenHooks.busyWorld = nullptr;
    CHECK(fixture.StateOf(live.Value()) == ActorState::Initialized);
    CHECK(world.FindActorByEntityId(record.entityGuid) == live.Value());
    REQUIRE(world.Shutdown());
}

// 스크립트 프레임 끝 엔진 단계(Tick 안, hook 밖 — hot reload 적용 자리)에서는 즉시 종료할 수 있다.
TEST(ActorRegeneration_EndsAtScriptFrameEnd) {
    RegenFixture fixture;
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    REQUIRE(world.BeginPlay());

    auto target = world.SpawnActor<RegenActor>();
    REQUIRE(target);
    const Guid entity = world.GetEntityId(target.Value());
    struct FrameEndCall {
        ObjectHandle target;
        uint32 calls = 0;
        ErrorCode error = ErrorCode::InvalidArgument;
    } call{target.Value()};
    REQUIRE(world.SetEngineStage(
        EngineStage::ScriptFrameEnd,
        [](World& stageWorld, const TickContext&, void* user) noexcept -> Result<void> {
            FrameEndCall& state = *static_cast<FrameEndCall*>(user);
            if (state.calls++ == 0) {
                auto ended =
                    stageWorld.EndActorsForRegeneration(Span<const ObjectHandle>(&state.target, 1));
                state.error = ended ? ErrorCode::None : ended.Error();
            }

            return Result<void>::Success();
        },
        &call));
    REQUIRE(world.Tick(FrameSeconds));
    CHECK(call.calls == 1);
    CHECK(call.error == ErrorCode::None);
    CHECK(world.FindActorByEntityId(entity).IsNull());
    CHECK(regenHooks.count >= 1);
    world.ClearEngineStage(EngineStage::ScriptFrameEnd);
    REQUIRE(world.Shutdown());
}

} // namespace world_actor_regeneration_tests_file
