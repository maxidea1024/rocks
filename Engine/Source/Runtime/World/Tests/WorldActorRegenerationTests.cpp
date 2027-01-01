#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/String.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Level.generated.h>
#include <World/Movement/ProjectileMovementComponent.generated.h>
#include <World/Movement/ProjectileMovementComponent.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/Primitives/BoxComponent.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <WorldTestFixtures/EditorOnlyFixture.generated.h>
#include <WorldTestFixtures/ReplicatedActorFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// Actor 재생성 도우미 시험이다(Docs/Design/ScriptRuntime/28-EI6-Plan.ko.md 32.38절 EI6c3): 기록,
// 즉시 종료(hook 순서·Entity 해제·자식 월드 위치 유지), 같은 Entity로 지연 생성, 되쓰기(부모·
// socket·자리, 자식 상대 transform·옛 component 대응·새 root 대체, owner·instigator, 꺼짐), 함께
// 재생성되는 부모, 검사 오류(모두 불변)다. 실행 중 더한 component 하나의 재생성(32.54절 EI6c5c1 —
// 소유 Actor 유지, 자리·부착·자식·켜짐·root·엔진 필드)와 엔진 필드 쓰기 규칙(32.56절 EI6c5b2 —
// 참조 필드 remap·끝난 대상 필드만 버림·다른 타입 필드에 다시 묶기)도 시험한다.
using namespace rocks;
namespace world_actor_regeneration_tests_file {

namespace {

constexpr double FrameSeconds = 1.0 / 60.0;
constexpr usize MaxHookEntries = 16;

enum class RegenHook : uint8 {
    Enable,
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
        busyRemapError = ErrorCode::None;
        destroyWorld = nullptr;
        destroyTarget = {};
        onActorDestroy = nullptr;
        onActorDestroyUser = nullptr;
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
    // 같은 hook 안 RemapRegeneratedHandles의 오류다.
    ErrorCode busyRemapError = ErrorCode::None;
    // 설정하면 RegenScene의 OnDestroy가 destroyTarget Actor에 파괴를 요청한다(대기).
    World* destroyWorld = nullptr;
    ObjectHandle destroyTarget;
    // 설정하면 RegenActor의 OnDestroy가 부른다.
    void (*onActorDestroy)(void* user, ObjectHandle actor) noexcept = nullptr;
    void* onActorDestroyUser = nullptr;
};

RegenHookLog regenHooks;

// 아무것도 옮기지 않는 옮김 표다(허용 자리 시험).
ObjectHandle RegenIdentityRemap(void*, ObjectHandle old) noexcept {
    return old;
}

class RegenActor final : public Actor {
    ROCKS_NATIVE_TYPE(RegenActor, Actor, 0x2b7e91c4d05a3f68ull, 0xc4196e8a72d3b05full)

public:
    explicit RegenActor(Allocator& allocator) noexcept : Actor(allocator) {
    }

    // 반사 밖 시험 handle이다(재생성 handle 옮기기 재정의 — 31장 32.63절 c5d-D1).
    ObjectHandle buddy;

    uint32 RemapRegenerationHandles(ActorRegenerationRemap remap, void* user) noexcept override {
        const uint32 changed = RemapRegenerationHandle(buddy, remap, user);
        return changed + Actor::RemapRegenerationHandles(remap, user);
    }

    void OnDisable() noexcept override {
        regenHooks.Add(RegenHook::Disable, Handle());
    }

    void OnDestroy(EndPlayReason) noexcept override {
        regenHooks.Add(RegenHook::Destroy, Handle());
        if (regenHooks.onActorDestroy != nullptr) {
            regenHooks.onActorDestroy(regenHooks.onActorDestroyUser, Handle());
        }

        if (regenHooks.busyWorld != nullptr) {
            const ObjectHandle target = regenHooks.busyTarget;
            auto ended = regenHooks.busyWorld->EndActorsForRegeneration(
                Span<const ObjectHandle>(&target, 1));
            regenHooks.busyError = ended ? ErrorCode::None : ended.Error();
            auto remapped =
                regenHooks.busyWorld->RemapRegeneratedHandles(&RegenIdentityRemap, nullptr);
            regenHooks.busyRemapError = remapped ? ErrorCode::None : remapped.Error();
        }
    }
};

// hook을 기록하는 SceneComponent다(component 재생성 시험).
class RegenScene final : public SceneComponent {
    ROCKS_NATIVE_TYPE(RegenScene, SceneComponent, 0x5c3e8a1f7d2b9046ull, 0xa71d4f6b3e9c0582ull)

public:
    explicit RegenScene(Allocator& allocator) noexcept : SceneComponent(allocator) {
    }

    // 반사 밖 시험 handle이다(component 재정의 경로 — 31장 32.65절).
    ObjectHandle mate;

    uint32 RemapRegenerationHandles(ActorRegenerationRemap remap, void* user) noexcept override {
        const uint32 changed = RemapRegenerationHandle(mate, remap, user);
        return changed + SceneComponent::RemapRegenerationHandles(remap, user);
    }

    void OnEnable() noexcept override {
        regenHooks.Add(RegenHook::Enable, Handle());
    }

    void OnDisable() noexcept override {
        regenHooks.Add(RegenHook::Disable, Handle());
    }

    void OnDestroy(EndPlayReason) noexcept override {
        regenHooks.Add(RegenHook::Destroy, Handle());
        if (regenHooks.destroyWorld != nullptr) {
            static_cast<void>(regenHooks.destroyWorld->DestroyActor(regenHooks.destroyTarget));
        }
    }
};

struct RegenFixture {
    explicit RegenFixture(WorldKind kind = WorldKind::Game) noexcept
        : types(allocator), modules(types, allocator) {
        regenHooks.Clear();
        // Actor 기반 타입을 먼저 등록한다.
        const bool worldTypes = RegisterWorldTypes(modules).IsOk() &&
                                generated::WorldTestFixtures::RegisterModuleTypes(modules).IsOk();
        auto token = RegisterNativeClass<RegenActor>(types);
        auto sceneToken = RegisterNativeClass<RegenScene>(types);
        registered = worldTypes && token.IsOk() && sceneToken.IsOk();
        if (token) {
            this->token = token.Value();
            tokenHeld = true;
        }

        if (sceneToken) {
            this->sceneToken = sceneToken.Value();
            sceneTokenHeld = true;
        }

        WorldDesc desc;
        desc.name = "ActorRegeneration";
        desc.context = {0x52474e52ull, 1u};
        desc.timeStep = {FrameSeconds, 0.25, 8};
        desc.kind = kind;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (created) {
            world = Move(created.Value());
        }
    }

    ~RegenFixture() {
        regenHooks.Clear();
        world.Reset();
        if (sceneTokenHeld) {
            CHECK(types.Unregister(sceneToken).IsOk());
        }

        if (tokenHeld) {
            CHECK(types.Unregister(token).IsOk());
        }

        CHECK(modules.Unregister().IsOk());
    }

    // actor에 SceneComponent(hook 기록이면 RegenScene)를 더한다(root면 대표로 둔다).
    ObjectHandle AddScene(ObjectHandle actor, bool root, bool recorded = false) noexcept {
        auto added = recorded ? world->AddComponent<RegenScene>(actor)
                              : world->AddComponent<SceneComponent>(actor);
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

    ComponentState ComponentStateOf(ObjectHandle component) noexcept {
        auto state = world->GetComponentState(component);
        return state ? state.Value() : ComponentState::PendingDestroy;
    }

    ObjectHandle ComponentAt(ObjectHandle actor, usize index) noexcept {
        auto component = world->With<Actor>(actor, [index](Actor& value) noexcept {
            const Span<const ObjectHandle> components = value.Components();
            return index < components.Size() ? components[index] : ObjectHandle{};
        });
        return component ? component.Value() : ObjectHandle{};
    }

    bool EnabledOf(ObjectHandle component) noexcept {
        auto enabled = world->With<Component>(
            component, [](Component& value) noexcept { return value.IsEnabled(); });
        return enabled && enabled.Value();
    }

    ObjectHandle RootOf(ObjectHandle actor) noexcept {
        auto root =
            world->With<Actor>(actor, [](Actor& value) noexcept { return value.RootComponent(); });
        return root ? root.Value() : ObjectHandle{};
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
    TypeRegistrationToken sceneToken;
    bool tokenHeld = false;
    bool sceneTokenHeld = false;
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

    // 즉시 종료: Disable → Destroy hook, Entity 해제. 붙은 자식은 월드 위치를 지키며 살아남을 바깥
    // 조상에 붙는다(ERD210).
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
    CHECK(fixture.ParentOf(riderRoot) == holderRoot);
    CHECK(fixture.ParentOf(badgeRoot) == holderRoot);
    CHECK(Near(fixture.WorldOf(riderRoot), riderWorld));
    CHECK(Near(fixture.WorldOf(badgeRoot), badgeWorld));
    CHECK(!fixture.ChildAt(holderRoot, 1).IsNull() && fixture.ChildAt(holderRoot, 2).IsNull());

    // 같은 Entity로 지연 생성한다(hook 없음). 새 revision의 root는 c5 대신 시험이 더한다.
    auto fresh = world.SpawnActorForRegeneration(record.type, record);
    REQUIRE(fresh);
    CHECK(fixture.StateOf(fresh.Value()) == ActorState::Constructed);
    CHECK(world.FindActorByEntityId(entity) == fresh.Value());
    const ObjectHandle freshRoot = fixture.AddScene(fresh.Value(), true);
    REQUIRE(!freshRoot.IsNull());

    // 되쓰기: arm은 새 revision에 없다 — rider는 새 root에 붙고 보이던 자리를 지킨다(arm의 자리
    // (0, 20, 0)이 상대 값에 더해진다).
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
    CHECK(carried.dropped == 0 && carried.lost == 0);
    CHECK(fixture.ParentOf(freshRoot) == holderRoot);
    CHECK(fixture.SocketIs(freshRoot, "Grip"));
    CHECK(Near(fixture.RelativeOf(freshRoot), Vec3d(10.0, 0.0, 0.0)));
    CHECK(fixture.ChildAt(holderRoot, 0) == freshRoot);
    CHECK(fixture.ParentOf(badgeRoot) == freshRoot);
    CHECK(fixture.SocketIs(badgeRoot, "Pin"));
    CHECK(Near(fixture.RelativeOf(badgeRoot), Vec3d(1.0, 2.0, 3.0)));
    CHECK(fixture.ParentOf(riderRoot) == freshRoot);
    CHECK(Near(fixture.RelativeOf(riderRoot), Vec3d(0.0, 20.0, 5.0)));
    CHECK(Near(fixture.WorldOf(riderRoot), riderWorld));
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
    CHECK(regenHooks.busyRemapError == ErrorCode::Busy);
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

// 실행 중 더한 component 하나: 소유 Actor는 남고, 같은 Actor 자식과 다른 Actor root가 붙은
// 꺼진 arm을 기록·즉시 종료·같은 자리 생성·되쓰기·생성 끝까지 한다.
TEST(ActorRegeneration_ComponentRoundTrip) {
    RegenFixture fixture;
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());

    auto host = world.SpawnActor<RegenActor>();
    auto rider = world.SpawnActor<RegenActor>();
    REQUIRE(host && rider);
    const ObjectHandle hostRoot = fixture.AddScene(host.Value(), true);
    const ObjectHandle arm = fixture.AddScene(host.Value(), false, true);
    const ObjectHandle tip = fixture.AddScene(host.Value(), false);
    const ObjectHandle riderRoot = fixture.AddScene(rider.Value(), true);
    REQUIRE(!hostRoot.IsNull() && !arm.IsNull() && !tip.IsNull() && !riderRoot.IsNull());
    REQUIRE(fixture.Place(hostRoot, Vec3d(100.0, 0.0, 0.0)));
    REQUIRE(fixture.Attach(arm, hostRoot, "Grip", Vec3d(0.0, 10.0, 0.0)));
    REQUIRE(fixture.Attach(tip, arm, {}, Vec3d(0.0, 0.0, 5.0)));
    REQUIRE(fixture.Attach(riderRoot, arm, "Pin", Vec3d(1.0, 2.0, 3.0)));
    REQUIRE(world.With<Component>(
        arm, [](Component& value) noexcept { return value.SetEnabled(false); }));

    ComponentRegenerationRecord record(fixture.allocator);
    REQUIRE(world.CaptureComponentRegeneration(arm, record));
    CHECK(record.component == arm);
    CHECK(record.type == ObjectTypeIdOf<RegenScene>());
    CHECK(record.actor == host.Value());
    CHECK(record.position == 1);
    CHECK(!record.enabled);
    CHECK(!record.root);
    CHECK(record.scene);
    CHECK(record.parent == hostRoot);
    CHECK(record.parentSocket.View() == "Grip");
    CHECK(Near(record.relative.translation, Vec3d(0.0, 10.0, 0.0)));
    CHECK(record.parentIndex == 0);
    // 같은 Actor 자식(tip)도 다른 Actor root(rider)도 자식 목록 순서로 남는다.
    REQUIRE(record.children.Size() == 2);
    CHECK(record.children[0].child == tip);
    CHECK(record.children[0].parent == arm);
    CHECK(record.children[0].socket.IsEmpty());
    CHECK(Near(record.children[0].relative.translation, Vec3d(0.0, 0.0, 5.0)));
    CHECK(record.children[0].index == 0);
    CHECK(record.children[1].child == riderRoot);
    CHECK(record.children[1].socket.View() == "Pin");
    CHECK(Near(record.children[1].relative.translation, Vec3d(1.0, 2.0, 3.0)));
    CHECK(record.children[1].index == 1);
    // 엔진 필드: 기준(클래스 기본값)과 다른 arm 필드만 있다(꺼짐 등).
    REQUIRE(record.fields.Size() == 1);
    CHECK(record.fields[0].object == arm);
    CHECK(record.unrecordedFields == 0);

    // 즉시 종료: 꺼진 arm은 Destroy hook만, 붙은 component는 월드 위치를 지키며 arm의 부모에
    // 붙는다(ERD210). 소유 Actor와 다른 component는 남는다.
    const Vec3d tipWorld = fixture.WorldOf(tip);
    const Vec3d riderWorld = fixture.WorldOf(riderRoot);
    CHECK(Near(tipWorld, Vec3d(100.0, 10.0, 5.0)));
    regenHooks.count = 0;
    const ObjectHandle ended[] = {arm};
    REQUIRE(world.EndComponentsForRegeneration(Span<const ObjectHandle>(ended, 1)));
    REQUIRE(regenHooks.count == 1);
    CHECK(regenHooks.entries[0].hook == RegenHook::Destroy);
    CHECK(regenHooks.entries[0].actor == arm);
    CHECK(!world.GetComponentState(arm));
    CHECK(fixture.StateOf(host.Value()) == ActorState::Initialized);
    CHECK(fixture.ComponentAt(host.Value(), 0) == hostRoot);
    CHECK(fixture.ComponentAt(host.Value(), 1) == tip);
    CHECK(fixture.ParentOf(tip) == hostRoot);
    CHECK(fixture.ParentOf(riderRoot) == hostRoot);
    CHECK(Near(fixture.WorldOf(tip), tipWorld));
    CHECK(Near(fixture.WorldOf(riderRoot), riderWorld));
    CHECK(!fixture.ChildAt(hostRoot, 1).IsNull() && fixture.ChildAt(hostRoot, 2).IsNull());

    // 같은 자리에 hook 없이 만든다.
    auto fresh = world.AddComponentForRegeneration(host.Value(), record.type, record);
    REQUIRE(fresh);
    CHECK(regenHooks.count == 1);
    CHECK(fixture.ComponentStateOf(fresh.Value()) == ComponentState::Constructed);
    CHECK(fixture.ComponentAt(host.Value(), 1) == fresh.Value());
    CHECK(fixture.ComponentAt(host.Value(), 2) == tip);

    RegenRemap remap;
    remap.Add(arm, fresh.Value());
    ActorRegenerationFieldOutcome carried;
    REQUIRE(world.RestoreComponentRegeneration(fresh.Value(), record, &RegenRemap::Map, &remap,
                                               &carried));
    CHECK(carried.written == record.fields[0].values.Size() + record.fields[0].references.Size());
    CHECK(carried.dropped == 0 && carried.lost == 0);
    CHECK(!fixture.EnabledOf(fresh.Value()));
    CHECK(fixture.ParentOf(fresh.Value()) == hostRoot);
    CHECK(fixture.SocketIs(fresh.Value(), "Grip"));
    CHECK(Near(fixture.RelativeOf(fresh.Value()), Vec3d(0.0, 10.0, 0.0)));
    CHECK(fixture.ChildAt(hostRoot, 0) == fresh.Value());
    CHECK(fixture.ChildAt(fresh.Value(), 0) == tip);
    CHECK(fixture.ChildAt(fresh.Value(), 1) == riderRoot);
    CHECK(Near(fixture.RelativeOf(tip), Vec3d(0.0, 0.0, 5.0)));
    CHECK(fixture.SocketIs(riderRoot, "Pin"));
    CHECK(Near(fixture.RelativeOf(riderRoot), Vec3d(1.0, 2.0, 3.0)));

    // 생성 끝: 깨어 있는 Actor라 지금 진행한다(꺼진 채라 OnEnable은 없다).
    REQUIRE(world.FinishComponentRegeneration(fresh.Value()));
    CHECK(fixture.ComponentStateOf(fresh.Value()) == ComponentState::Initialized);
    CHECK(regenHooks.count == 1);
    CHECK(Near(fixture.WorldOf(tip), Vec3d(100.0, 10.0, 5.0)));
    CHECK(Near(fixture.WorldOf(riderRoot), Vec3d(101.0, 12.0, 3.0)));

    // 끝낸 component는 파괴 대기에 남지 않는다.
    REQUIRE(world.Settle());
    CHECK(regenHooks.count == 1);
    REQUIRE(world.Shutdown());
}

// 다른 Actor에 붙은 Actor의 root component: 새 component가 root가 되고 옛 부착 자리로 돌아가며 켜진
// 채 끝나면 OnEnable을 받는다.
TEST(ActorRegeneration_ComponentRootRestored) {
    RegenFixture fixture;
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());

    auto seat = world.SpawnActor<RegenActor>();
    auto host = world.SpawnActor<RegenActor>();
    REQUIRE(seat && host);
    const ObjectHandle seatRoot = fixture.AddScene(seat.Value(), true);
    const ObjectHandle hostRoot = fixture.AddScene(host.Value(), true, true);
    REQUIRE(!seatRoot.IsNull() && !hostRoot.IsNull());
    REQUIRE(fixture.Place(seatRoot, Vec3d(0.0, 0.0, 40.0)));
    REQUIRE(fixture.Attach(hostRoot, seatRoot, "Saddle", Vec3d(3.0, 0.0, 0.0)));

    ComponentRegenerationRecord record(fixture.allocator);
    REQUIRE(world.CaptureComponentRegeneration(hostRoot, record));
    CHECK(record.root);
    CHECK(record.enabled);
    CHECK(record.position == 0);
    CHECK(record.parent == seatRoot);

    regenHooks.count = 0;
    const ObjectHandle ended[] = {hostRoot};
    REQUIRE(world.EndComponentsForRegeneration(Span<const ObjectHandle>(ended, 1)));
    REQUIRE(regenHooks.count == 2);
    CHECK(regenHooks.entries[0].hook == RegenHook::Disable);
    CHECK(regenHooks.entries[1].hook == RegenHook::Destroy);
    CHECK(fixture.RootOf(host.Value()).IsNull());
    CHECK(fixture.ChildAt(seatRoot, 0).IsNull());

    auto fresh = world.AddComponentForRegeneration(host.Value(), record.type, record);
    REQUIRE(fresh);
    RegenRemap remap;
    remap.Add(hostRoot, fresh.Value());
    REQUIRE(world.RestoreComponentRegeneration(fresh.Value(), record, &RegenRemap::Map, &remap));
    CHECK(fixture.RootOf(host.Value()) == fresh.Value());
    CHECK(fixture.ParentOf(fresh.Value()) == seatRoot);
    CHECK(fixture.SocketIs(fresh.Value(), "Saddle"));
    CHECK(regenHooks.count == 2);

    REQUIRE(world.FinishComponentRegeneration(fresh.Value()));
    REQUIRE(regenHooks.count == 3);
    CHECK(regenHooks.entries[2].hook == RegenHook::Enable);
    CHECK(regenHooks.entries[2].actor == fresh.Value());
    CHECK(Near(fixture.WorldOf(fresh.Value()), Vec3d(3.0, 0.0, 40.0)));
    REQUIRE(world.Shutdown());
}

// component 검사 오류는 아무것도 바꾸지 않는다: 장부 밖 handle·파괴 대기·Constructed 기록, 목록에
// 섞인 잘못된 component, Constructed 아닌 되쓰기·생성 끝, remap 없음. 소유 Actor가 아직 깨지
// 않았으면 생성 끝은 FinishSpawning에 맡긴다.
TEST(ActorRegeneration_ComponentChecksLeaveWorldUnchanged) {
    RegenFixture fixture;
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());

    auto host = world.SpawnActor<RegenActor>();
    auto deferred = world.SpawnActorDeferred<RegenActor>();
    REQUIRE(host && deferred);
    const ObjectHandle live = fixture.AddScene(host.Value(), true, true);
    const ObjectHandle doomed = fixture.AddScene(host.Value(), false);
    const ObjectHandle early = fixture.AddScene(deferred.Value(), false);
    REQUIRE(!live.IsNull() && !doomed.IsNull() && !early.IsNull());
    REQUIRE(world.DestroyComponent(doomed));

    ComponentRegenerationRecord record(fixture.allocator);
    CHECK(world.CaptureComponentRegeneration(host.Value(), record).Error() ==
          ErrorCode::StaleHandle);
    CHECK(world.CaptureComponentRegeneration(doomed, record).Error() == ErrorCode::Destroyed);
    CHECK(world.CaptureComponentRegeneration(early, record).Error() == ErrorCode::InvalidArgument);
    CHECK(record.component.IsNull());

    regenHooks.count = 0;
    const ObjectHandle withDoomed[] = {live, doomed};
    CHECK(world.EndComponentsForRegeneration(Span<const ObjectHandle>(withDoomed, 2)).Error() ==
          ErrorCode::Destroyed);
    const ObjectHandle withActor[] = {live, host.Value()};
    CHECK(world.EndComponentsForRegeneration(Span<const ObjectHandle>(withActor, 2)).Error() ==
          ErrorCode::StaleHandle);
    CHECK(fixture.ComponentStateOf(live) == ComponentState::Initialized);
    CHECK(regenHooks.count == 0);

    // Constructed가 아닌 component에는 되쓰지 않고 생성 끝도 없다. remap이 없어도
    // InvalidArgument다.
    REQUIRE(world.CaptureComponentRegeneration(live, record));
    RegenRemap remap;
    CHECK(world.RestoreComponentRegeneration(live, record, &RegenRemap::Map, &remap).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(world.RestoreComponentRegeneration(early, record, nullptr, nullptr).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(world.FinishComponentRegeneration(live).Error() == ErrorCode::InvalidArgument);
    CHECK(world.FinishComponentRegeneration(host.Value()).Error() == ErrorCode::StaleHandle);

    // 깨지 않은 Actor의 component는 생성 끝이 아무것도 하지 않고 FinishSpawning이 진행한다.
    auto late = world.AddComponentForRegeneration(deferred.Value(), record.type, record);
    REQUIRE(late);
    REQUIRE(world.FinishComponentRegeneration(late.Value()));
    CHECK(fixture.ComponentStateOf(late.Value()) == ComponentState::Constructed);
    REQUIRE(world.FinishSpawning(deferred.Value()));
    CHECK(fixture.ComponentStateOf(late.Value()) == ComponentState::Initialized);
    REQUIRE(world.Shutdown());
}

// 편집 World의 component는 등록까지만 해 Constructed로 남는다 — 등록만 한 Actor의 등록된
// component는 기록·끝내기·다시 만들기·생성 끝(등록만)이 된다(ScriptRuntime 31장 32.64절 c5c4-D1).
TEST(ActorRegeneration_EditWorldComponentRoundTrip) {
    RegenFixture fixture(WorldKind::Editor);
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());

    auto host = world.SpawnActor<RegenActor>();
    REQUIRE(host);
    const ObjectHandle hostRoot = fixture.AddScene(host.Value(), true);
    const ObjectHandle arm = fixture.AddScene(host.Value(), false);
    REQUIRE(!hostRoot.IsNull() && !arm.IsNull());
    REQUIRE(fixture.Attach(arm, hostRoot, "Grip", Vec3d(0.0, 10.0, 0.0)));
    CHECK(fixture.ComponentStateOf(arm) == ComponentState::Constructed);

    ComponentRegenerationRecord record(fixture.allocator);
    REQUIRE(world.CaptureComponentRegeneration(arm, record));
    CHECK(record.position == 1);
    CHECK(record.parent == hostRoot);

    const ObjectHandle ended[] = {arm};
    REQUIRE(world.EndComponentsForRegeneration(Span<const ObjectHandle>(ended, 1)));
    CHECK(!world.GetComponentState(arm));

    auto fresh = world.AddComponentForRegeneration(host.Value(), record.type, record);
    REQUIRE(fresh);
    auto unregistered = world.With<Component>(
        fresh.Value(), [](Component& value) noexcept { return !value.IsRegistered(); });
    CHECK(unregistered && unregistered.Value());
    RegenRemap remap;
    remap.Add(arm, fresh.Value());
    REQUIRE(world.RestoreComponentRegeneration(fresh.Value(), record, &RegenRemap::Map, &remap));
    REQUIRE(world.FinishComponentRegeneration(fresh.Value()));
    auto registered = world.With<Component>(
        fresh.Value(), [](Component& value) noexcept { return value.IsRegistered(); });
    CHECK(registered && registered.Value());
    CHECK(fixture.ComponentStateOf(fresh.Value()) == ComponentState::Constructed);
    CHECK(fixture.ParentOf(fresh.Value()) == hostRoot);
    CHECK(fixture.SocketIs(fresh.Value(), "Grip"));
    CHECK(Near(fixture.RelativeOf(fresh.Value()), Vec3d(0.0, 10.0, 0.0)));

    // 아직 생성 중인 component(미등록)는 여전히 기록하지 않는다.
    auto early = world.AddComponentForRegeneration(host.Value(), record.type, record);
    REQUIRE(early);
    CHECK(world.CaptureComponentRegeneration(early.Value(), record).Error() ==
          ErrorCode::InvalidArgument);
    REQUIRE(world.Shutdown());
}

// 옛 root가 실행 중 component(SetRootComponent)이고 클래스 root가 그 아래 붙어 있던 Actor: 새
// 클래스 root를 옛 root 자리에 두지 않고, 새 실행 중 root가 root·옛 자리, 새 클래스 root는 그
// 아래 옛 상대 값이다(ScriptRuntime 31장 32.64절 c5c4-D2·D3).
TEST(ActorRegeneration_RuntimeRootKeepsClassRootBelow) {
    RegenFixture fixture;
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());

    auto old = world.SpawnActor<RegenActor>();
    REQUIRE(old);
    const ObjectHandle classRoot = fixture.AddScene(old.Value(), true);
    const ObjectHandle runtimeRoot = fixture.AddScene(old.Value(), true);
    REQUIRE(!classRoot.IsNull() && !runtimeRoot.IsNull());
    REQUIRE(fixture.RootOf(old.Value()) == runtimeRoot);
    REQUIRE(fixture.Place(runtimeRoot, Vec3d(0.0, 0.0, 40.0)));
    REQUIRE(fixture.Attach(classRoot, runtimeRoot, {}, Vec3d(5.0, 0.0, 0.0)));

    ActorRegenerationRecord record(fixture.allocator);
    REQUIRE(world.CaptureActorRegeneration(old.Value(), record));
    CHECK(record.root == runtimeRoot);
    ComponentRegenerationRecord part(fixture.allocator);
    REQUIRE(world.CaptureComponentRegeneration(runtimeRoot, part));
    CHECK(part.root);
    REQUIRE(part.children.Size() == 1);
    CHECK(part.children[0].child == classRoot);

    const ObjectHandle ended[] = {old.Value()};
    REQUIRE(world.EndForRegeneration(Span<const ObjectHandle>(ended, 1), {}));

    // 새 Actor: 클래스 root는 시험이 더하고(c5의 선언 subobject 대신) 실행 중 root를 끝에 만든다.
    auto fresh = world.SpawnActorForRegeneration(record.type, record);
    REQUIRE(fresh);
    const ObjectHandle freshClassRoot = fixture.AddScene(fresh.Value(), true);
    REQUIRE(!freshClassRoot.IsNull());
    auto freshRuntimeRoot = world.AddComponentForRegeneration(fresh.Value(), part.type, part);
    REQUIRE(freshRuntimeRoot);

    RegenRemap remap;
    remap.Add(old.Value(), fresh.Value());
    remap.Add(classRoot, freshClassRoot);
    remap.Add(runtimeRoot, freshRuntimeRoot.Value());
    REQUIRE(world.RestoreActorRegeneration(fresh.Value(), record, &RegenRemap::Map, &remap));
    // 클래스 root는 옛 root 자리(부모 없음·(0,0,40))에 놓이지 않았다.
    CHECK(Near(fixture.RelativeOf(freshClassRoot), Vec3d(0.0, 0.0, 0.0)));
    REQUIRE(world.RestoreComponentRegeneration(freshRuntimeRoot.Value(), part, &RegenRemap::Map,
                                               &remap));
    REQUIRE(world.FinishSpawning(fresh.Value()));

    CHECK(fixture.RootOf(fresh.Value()) == freshRuntimeRoot.Value());
    CHECK(fixture.ParentOf(freshRuntimeRoot.Value()).IsNull());
    CHECK(fixture.ParentOf(freshClassRoot) == freshRuntimeRoot.Value());
    CHECK(Near(fixture.WorldOf(freshRuntimeRoot.Value()), Vec3d(0.0, 0.0, 40.0)));
    CHECK(Near(fixture.WorldOf(freshClassRoot), Vec3d(5.0, 0.0, 40.0)));
    REQUIRE(world.Shutdown());
}

// 재생성 묶음의 native handle 옮기기(ScriptRuntime 31장 32.63절 c5d-D2): 모든 Actor의 owner·
// instigator와 재정의 handle이 짝의 새 객체로 가고, 짝 밖 handle은 그대로다.
struct HandleMove {
    ObjectHandle from;
    ObjectHandle to;

    static ObjectHandle Map(void* user, ObjectHandle old) noexcept {
        const HandleMove& move = *static_cast<const HandleMove*>(user);
        return old == move.from ? move.to : old;
    }
};

// World 장부 밖 객체(LocalPlayer 같은)의 handle 하나를 옮기는 listener다. 부르는 중 다시 더하면
// Busy다.
struct HandleListener {
    World* world = nullptr;
    ObjectHandle target;
    uint32 calls = 0;
    ErrorCode nested = ErrorCode::None;
    ErrorCode nestedRemap = ErrorCode::None;

    static uint32 Move(void* owner, ActorRegenerationRemap remap, void* user) noexcept {
        HandleListener& self = *static_cast<HandleListener*>(owner);
        ++self.calls;
        auto added = self.world->AddRegenerationHandleListener(&HandleListener::Move, owner);
        self.nested = added ? ErrorCode::None : added.Error();
        auto again = self.world->RemapRegeneratedHandles(&RegenIdentityRemap, nullptr);
        self.nestedRemap = again ? ErrorCode::None : again.Error();
        return RemapRegenerationHandle(self.target, remap, user);
    }
};

TEST(ActorRegeneration_RemapsNativeHandles) {
    RegenFixture fixture;
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());

    auto follower = world.SpawnActor<RegenActor>();
    auto old = world.SpawnActor<RegenActor>();
    auto fresh = world.SpawnActor<RegenActor>();
    auto bystander = world.SpawnActor<RegenActor>();
    REQUIRE(follower && old && fresh && bystander);
    const ObjectHandle oldHandle = old.Value();
    const ObjectHandle followerHandle = follower.Value();
    REQUIRE(world.With<RegenActor>(followerHandle, [oldHandle](RegenActor& actor) noexcept {
        actor.buddy = oldHandle;
        return actor.SetOwner(oldHandle).IsOk() && actor.SetInstigator(oldHandle).IsOk();
    }));
    REQUIRE(world.With<RegenActor>(bystander.Value(), [followerHandle](RegenActor& actor) noexcept {
        actor.buddy = followerHandle;
    }));

    // component 재정의, 생성 중(Constructed) Actor, 장부 밖 listener도 옮는다(32.65절).
    const ObjectHandle part = fixture.AddScene(followerHandle, false, true);
    REQUIRE(!part.IsNull());
    REQUIRE(world.With<RegenScene>(
        part, [oldHandle](RegenScene& scene) noexcept { scene.mate = oldHandle; }));
    auto pending = world.SpawnActorDeferred<RegenActor>();
    REQUIRE(pending);
    REQUIRE(world.With<RegenActor>(
        pending.Value(), [oldHandle](RegenActor& actor) noexcept { actor.buddy = oldHandle; }));
    HandleListener outside{&world, oldHandle};
    CHECK(world.AddRegenerationHandleListener(nullptr, &outside).Error() ==
          ErrorCode::InvalidArgument);
    REQUIRE(world.AddRegenerationHandleListener(&HandleListener::Move, &outside));
    CHECK(world.AddRegenerationHandleListener(&HandleListener::Move, &outside).Error() ==
          ErrorCode::AlreadyExists);
    HandleListener other{&world, {}};
    CHECK(world.RemoveRegenerationHandleListener(&HandleListener::Move, &other).Error() ==
          ErrorCode::NotFound);

    CHECK(world.RemapRegeneratedHandles(nullptr, nullptr).Error() == ErrorCode::InvalidArgument);
    HandleMove move{oldHandle, fresh.Value()};
    auto changed = world.RemapRegeneratedHandles(&HandleMove::Map, &move);
    REQUIRE(changed);
    CHECK(changed.Value() == 6);
    CHECK(outside.target == move.to);
    CHECK(outside.calls == 1);
    CHECK(outside.nested == ErrorCode::Busy);
    CHECK(outside.nestedRemap == ErrorCode::Busy);
    auto mated = world.With<RegenScene>(
        part, [&](RegenScene& scene) noexcept { return scene.mate == move.to; });
    CHECK(mated && mated.Value());
    auto pendingMoved = world.With<RegenActor>(
        pending.Value(), [&](RegenActor& actor) noexcept { return actor.buddy == move.to; });
    CHECK(pendingMoved && pendingMoved.Value());
    auto links = world.With<RegenActor>(followerHandle, [&](RegenActor& actor) noexcept {
        return actor.Owner() == move.to && actor.Instigator() == move.to && actor.buddy == move.to;
    });
    CHECK(links && links.Value());
    auto kept = world.With<RegenActor>(bystander.Value(), [&](RegenActor& actor) noexcept {
        return actor.buddy == followerHandle && actor.Owner().IsNull();
    });
    CHECK(kept && kept.Value());

    // 다시 부르면 바꿀 것이 없다. 지운 listener는 불리지 않는다.
    auto again = world.RemapRegeneratedHandles(&HandleMove::Map, &move);
    REQUIRE(again);
    CHECK(again.Value() == 0);
    CHECK(outside.calls == 2);
    REQUIRE(world.RemoveRegenerationHandleListener(&HandleListener::Move, &outside));
    REQUIRE(world.RemapRegeneratedHandles(&HandleMove::Map, &move));
    CHECK(outside.calls == 2);
    REQUIRE(world.Shutdown());
}

// 꺼낸 이동에는 이미 없어진 것이 남아 있을 수 있다. 그것을 뺀다.
void DropGone(World& world, Array<MovedActor>& moved) noexcept {
    for (usize index = moved.Size(); index-- != 0;) {
        if (!world.HasActor(moved[index].actor)) {
            CHECK(moved.TryRemoveAt(index));
        }
    }
}

void DropGone(World& world, Array<MovedComponent>& moved) noexcept {
    for (usize index = moved.Size(); index-- != 0;) {
        if (world.GetOwningActor(moved[index].component).IsNull()) {
            CHECK(moved.TryRemoveAt(index));
        }
    }
}

struct RegenNotices {
    static void Hear(void* context, World&, const ActorNotice& notice) noexcept {
        auto& self = *static_cast<RegenNotices*>(context);
        self.ending += notice.kind == ActorNoticeKind::Ending && notice.actor == self.old ? 1 : 0;
        self.ended += notice.kind == ActorNoticeKind::Ended && notice.actor == self.old ? 1 : 0;
        self.starting +=
            notice.kind == ActorNoticeKind::Starting && notice.actor == self.fresh ? 1 : 0;
        self.owner +=
            notice.kind == ActorNoticeKind::OwnerChanged && notice.actor == self.owned ? 1 : 0;
        ++self.total;
    }

    ObjectHandle old;
    ObjectHandle fresh;
    ObjectHandle owned;
    uint32 ending = 0;
    uint32 ended = 0;
    uint32 starting = 0;
    uint32 owner = 0;
    uint32 total = 0;
};

// 재생성은 관찰자에게 옛 Actor의 끝과 새 Actor의 시작이고, 그 Actor를 소유자로 둔 쪽은 소유자가 한
// 번 바뀐다. 복제로 받았다는 표시와 서버가 놓았다는
// 표시는 새 Actor가 이어받는다(엔진 런타임 44.9·44.13절).
TEST(ActorRegeneration_KeepsTheReceivedMarkAndTellsObservers) {
    for (const bool released : {false, true}) {
        RegenFixture fixture;
        REQUIRE(fixture.registered && fixture.world);
        World& world = *fixture.world;
        world.SetHasAuthority(false);
        REQUIRE(world.Initialize());
        REQUIRE(world.BeginPlay());
        auto old = world.SpawnActorDeferred<RegenActor>();
        REQUIRE(old);
        REQUIRE(world.MarkActorReceived(old.Value()));
        REQUIRE(!fixture.AddScene(old.Value(), true).IsNull());
        REQUIRE(world.SetActorMovedByServer(old.Value(), true));
        REQUIRE(world.TrackActorTransform(old.Value(), ActorTransformTracking::Own));
        REQUIRE(world.FinishSpawning(old.Value()));
        if (released) {
            REQUIRE(world.ReleaseReceivedActor(old.Value()));
        }

        Array<MovedActor> moved(fixture.allocator);
        REQUIRE(world.TakeMovedActors(moved));
        SpawnParams owned;
        owned.owner = old.Value();
        auto follower = world.SpawnActor<RegenActor>(owned);
        REQUIRE(follower);
        REQUIRE(world.Tick(FrameSeconds));
        CHECK(!world.HasActorAuthority(old.Value()) && world.HasActorAuthority(follower.Value()));

        RegenNotices heard;
        heard.old = old.Value();
        heard.owned = follower.Value();
        REQUIRE(world.AddActorObserver(&RegenNotices::Hear, &heard));
        ActorRegenerationRecord record(fixture.allocator);
        REQUIRE(world.CaptureActorRegeneration(old.Value(), record));
        const ObjectHandle ended[] = {old.Value()};
        REQUIRE(world.EndActorsForRegeneration(Span<const ObjectHandle>(ended, 1)));
        CHECK(heard.ending == 1 && heard.ended == 1 && heard.total == 2);
        auto fresh = world.SpawnActorForRegeneration(record.type, record);
        REQUIRE(fresh);
        heard.fresh = fresh.Value();
        CHECK(!world.HasActorAuthority(fresh.Value()));
        HandleMove move{old.Value(), fresh.Value()};
        REQUIRE(world.RestoreActorRegeneration(fresh.Value(), record, &HandleMove::Map, &move));
        REQUIRE(world.RemapRegeneratedHandles(&HandleMove::Map, &move));
        CHECK(heard.owner == 1 && heard.total == 3);
        REQUIRE(world.FinishSpawning(fresh.Value()));
        CHECK(heard.starting == 0);
        REQUIRE(world.Tick(FrameSeconds));
        CHECK(heard.starting == 1 && heard.ending == 1 && heard.owner == 1);
        CHECK(!world.HasActorAuthority(fresh.Value()) && world.HasActorAuthority(follower.Value()));
        CHECK((world.IsActorReceived(fresh.Value()) &&
               world.IsActorHeldByServer(fresh.Value()) == !released));
        // 배치의 추적과, 서버가 옮기는지도 새 루트가 이어받는다.
        CHECK(world.IsActorMovedByServer(fresh.Value()) == !released);
        const ObjectHandle root = fixture.AddScene(fresh.Value(), true);
        auto held = world.With<SceneComponent>(
            root, [](SceneComponent& value) noexcept { return value.IsMovedByServer(); });
        CHECK(held && held.Value() == !released);
        REQUIRE(world.TakeMovedActors(moved));
        DropGone(world, moved);
        REQUIRE(moved.Size() == 1);
        CHECK(moved[0].actor == fresh.Value());
        auto link = world.With<Actor>(follower.Value(),
                                      [](Actor& value) noexcept { return value.Owner(); });
        CHECK(link && link.Value() == fresh.Value());
        REQUIRE(world.RemoveActorObserver(&RegenNotices::Hear, &heard));
        REQUIRE(world.Shutdown());
    }
}

// 재생성한 받은 Actor와, 부모만 재생성해 다시 붙인 받은 Actor는 받은 배치를 다시 써야 한다.
TEST(ActorRegeneration_ReceivedActorsAskForTheirPlacement) {
    for (const bool parentOnly : {false, true}) {
        RegenFixture fixture;
        REQUIRE(fixture.registered && fixture.world);
        World& world = *fixture.world;
        world.SetHasAuthority(false);
        REQUIRE(world.Initialize());
        REQUIRE(world.BeginPlay());
        auto parent = world.SpawnActor<RegenActor>();
        auto rider = world.SpawnActorDeferred<RegenActor>();
        REQUIRE(parent && rider);
        const ObjectHandle parentRoot = fixture.AddScene(parent.Value(), true);
        REQUIRE(world.MarkActorReceived(rider.Value()));
        const ObjectHandle riderRoot = fixture.AddScene(rider.Value(), true);
        REQUIRE(!parentRoot.IsNull() && !riderRoot.IsNull());
        REQUIRE(world.SetActorMovedByServer(rider.Value(), true));
        REQUIRE(world.FinishSpawning(rider.Value()));
        REQUIRE(fixture.Attach(riderRoot, parentRoot, {}, Vec3d(5.0, 0.0, 0.0)));
        REQUIRE(world.Tick(FrameSeconds));
        Array<ObjectHandle> rerooted(fixture.allocator);
        REQUIRE(world.TakeRerootedActors(rerooted));

        const ObjectHandle old = parentOnly ? parent.Value() : rider.Value();
        ActorRegenerationRecord record(fixture.allocator);
        REQUIRE(world.CaptureActorRegeneration(old, record));
        REQUIRE(world.EndActorsForRegeneration(Span<const ObjectHandle>(&old, 1)));
        auto fresh = world.SpawnActorForRegeneration(record.type, record);
        REQUIRE(fresh);
        const ObjectHandle freshRoot = fixture.AddScene(fresh.Value(), true);
        RegenRemap remap;
        remap.Add(old, fresh.Value());
        remap.Add(parentOnly ? parentRoot : riderRoot, freshRoot);
        REQUIRE(world.RestoreActorRegeneration(fresh.Value(), record, &RegenRemap::Map, &remap));
        REQUIRE(world.FinishSpawning(fresh.Value()));
        REQUIRE(world.TakeRerootedActors(rerooted));
        REQUIRE(rerooted.Size() == 1);
        CHECK(rerooted[0] == (parentOnly ? rider.Value() : fresh.Value()));
        CHECK(fixture.ParentOf(parentOnly ? riderRoot : freshRoot) ==
              (parentOnly ? freshRoot : parentRoot));
        REQUIRE(world.Shutdown());
    }
}

// component 하나를 재생성하면 받은 표시, 배치를 받는 까닭, 추적을 새것이 이어받는다. 받은 배치는
// 다시 써야 하고, 처음 보는 것으로 적힌다. 놓은 Actor의 것은 까닭이 이미 풀려 있다.
TEST(ActorRegeneration_ReceivedComponentsKeepTheirMarks) {
    for (const bool released : {false, true}) {
        RegenFixture fixture;
        REQUIRE(fixture.registered && fixture.world);
        World& world = *fixture.world;
        REQUIRE(world.Initialize());
        REQUIRE(world.BeginPlay());
        auto owner = world.SpawnActorDeferred<RegenActor>();
        REQUIRE(owner && world.MarkActorReceived(owner.Value()));
        const ObjectHandle root = fixture.AddScene(owner.Value(), true);
        const ObjectHandle part = fixture.AddScene(owner.Value(), false);
        REQUIRE(!root.IsNull() && !part.IsNull());
        REQUIRE(world.SetComponentReceived(part, true));
        REQUIRE(world.SetComponentMovedByServer(part, true));
        REQUIRE(world.TrackComponentTransform(part, ComponentTransformTracking::Own));
        REQUIRE(world.FinishSpawning(owner.Value()));
        REQUIRE(fixture.Attach(part, root, {}, Vec3d(5.0, 0.0, 0.0)));
        REQUIRE(world.Tick(FrameSeconds));
        if (released) {
            REQUIRE(world.ReleaseReceivedActor(owner.Value()));
        }

        Array<MovedComponent> moved(fixture.allocator);
        Array<ObjectHandle> rerooted(fixture.allocator);
        REQUIRE(world.TakeMovedComponents(moved) && world.TakeRerootedActors(rerooted));
        ComponentRegenerationRecord record(fixture.allocator);
        REQUIRE(world.CaptureComponentRegeneration(part, record));
        CHECK(record.netReceived && record.movedByServer == !released);
        CHECK(record.transformTracking == ComponentTransformTracking::Own);
        REQUIRE(world.EndComponentsForRegeneration(Span<const ObjectHandle>(&part, 1)));
        auto fresh = world.AddComponentForRegeneration(owner.Value(), record.type, record);
        REQUIRE(fresh);
        RegenRemap remap;
        remap.Add(part, fresh.Value());
        REQUIRE(
            world.RestoreComponentRegeneration(fresh.Value(), record, &RegenRemap::Map, &remap));
        REQUIRE(world.FinishComponentRegeneration(fresh.Value()));
        CHECK(world.IsComponentReceived(fresh.Value()));
        auto held = world.With<SceneComponent>(fresh.Value(), [](SceneComponent& value) noexcept {
            return value.IsMovedByServer() && !value.IsRootMovedByServer();
        });
        CHECK(held && held.Value() == !released);
        REQUIRE(world.TakeMovedComponents(moved));
        DropGone(world, moved);
        CHECK(moved.Size() == 1 && moved[0].component == fresh.Value() &&
              moved[0].actor == owner.Value() && moved[0].isRelinked);
        REQUIRE(world.TakeRerootedActors(rerooted));
        CHECK(rerooted.Size() == (released ? 0u : 1u));
        CHECK((released || rerooted[0] == owner.Value()));
        // 추적도 이어진다.
        REQUIRE(fixture.Place(fresh.Value(), Vec3d(6.0, 0.0, 0.0)));
        REQUIRE(world.TakeMovedComponents(moved));
        CHECK(moved.Size() == 1 && moved[0].component == fresh.Value());
        record.Clear();
        CHECK(!record.netReceived && !record.movedByServer);
        CHECK(record.transformTracking == ComponentTransformTracking::None);
        REQUIRE(world.Shutdown());
    }
}

// Actor를 통째로 재생성하면 실행 중에 더한 component는 받은 표시, 서버가 옮기는 까닭, 추적을 잇지
// 않는다. 새 Actor의 선언 component와 같다.
TEST(ActorRegeneration_WholeActorsDropComponentMarks) {
    RegenFixture fixture;
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    REQUIRE(world.BeginPlay());
    auto owner = world.SpawnActorDeferred<RegenActor>();
    REQUIRE(owner && world.MarkActorReceived(owner.Value()));
    const ObjectHandle root = fixture.AddScene(owner.Value(), true);
    const ObjectHandle part = fixture.AddScene(owner.Value(), false);
    REQUIRE(!root.IsNull() && !part.IsNull());
    REQUIRE(world.SetComponentReceived(part, true));
    REQUIRE(world.SetComponentMovedByServer(part, true));
    REQUIRE(world.TrackComponentTransform(part, ComponentTransformTracking::Own));
    REQUIRE(world.FinishSpawning(owner.Value()));
    REQUIRE(world.Tick(FrameSeconds));

    const ObjectHandle old = owner.Value();
    ActorRegenerationRecord actorRecord(fixture.allocator);
    ComponentRegenerationRecord record(fixture.allocator);
    REQUIRE(world.CaptureActorRegeneration(old, actorRecord));
    REQUIRE(world.CaptureComponentRegeneration(part, record));
    REQUIRE(world.EndActorsForRegeneration(Span<const ObjectHandle>(&old, 1)));
    auto actor = world.SpawnActorForRegeneration(actorRecord.type, actorRecord);
    REQUIRE(actor);
    auto fresh = world.AddComponentForRegeneration(actor.Value(), record.type, record);
    REQUIRE(fresh);
    CHECK(world.IsActorHeldByServer(actor.Value()));
    CHECK(!world.IsComponentReceived(fresh.Value()));
    auto held = world.With<SceneComponent>(
        fresh.Value(), [](SceneComponent& value) noexcept { return value.IsMovedByServer(); });
    CHECK(held && !held.Value());
    Array<MovedComponent> moved(fixture.allocator);
    world.MarkComponentMoved(fresh.Value());
    REQUIRE(world.TakeMovedComponents(moved));
    CHECK(moved.IsEmpty());
    REQUIRE(world.Shutdown());
}

// 옛 → 새 객체 짝 둘을 옮긴다.
struct HandleMoves {
    HandleMove first;
    HandleMove second;

    static ObjectHandle Map(void* user, ObjectHandle old) noexcept {
        HandleMoves& moves = *static_cast<HandleMoves*>(user);
        const ObjectHandle mapped = HandleMove::Map(&moves.first, old);
        return mapped == old ? HandleMove::Map(&moves.second, old) : mapped;
    }
};

struct RegenSubobjectNotices {
    static void Hear(void* context, World& world, const ActorNotice& notice) noexcept {
        auto& self = *static_cast<RegenSubobjectNotices*>(context);
        if (notice.kind == ActorNoticeKind::Ending) {
            self.listedAtEnd += world.ReplicatedSubobjects(notice.actor).Size();
        }

        if (notice.kind == ActorNoticeKind::SubobjectAdded) {
            ++self.added;
            self.lastAdded = notice.object;
        } else if (notice.kind == ActorNoticeKind::SubobjectRemoved) {
            ++self.removed;
            self.lastRemoved = notice.object;
        }
    }

    uint32 added = 0;
    uint32 removed = 0;
    // Ending에서 읽은 목록의 길이를 모두 더한 것이다.
    usize listedAtEnd = 0;
    ObjectHandle lastAdded;
    ObjectHandle lastRemoved;
};

// 복제 설정·끝냄·포기와 함께 복제할 객체의 목록은 새 Actor가 이어받는다. 목록의 객체가 새로
// 만들어졌으면 새 handle로 가고, 옛 Actor와 함께 끝났으면 빠진다(게임 네트워킹 6.23절).
TEST(ActorRegeneration_KeepsReplicationAndItsSubobjects) {
    RegenFixture fixture;
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    REQUIRE(world.BeginPlay());
    auto old = world.SpawnActor<RegenActor>();
    auto bystander = world.SpawnActor<RegenActor>();
    REQUIRE(old && bystander);
    REQUIRE(world.Tick(FrameSeconds));
    const auto item = [&](ObjectHandle outer, StringView name) noexcept {
        auto made = world.Objects().NewObject<Object>(
            world.Access(), ObjectTypeIdOf<world_fixture::ReplicatedItem>(), outer, name);
        CHECK(made);
        return made ? Move(made.Value()) : RootRef<Object>();
    };
    const auto add = [&](ObjectHandle actor, ObjectHandle object) noexcept {
        return world.With<Actor>(actor, [object](Actor& value) noexcept {
            return value.AddReplicatedSubobject(object);
        });
    };
    RootRef<Object> carried = item(old.Value(), "Carried");
    RootRef<Object> ending = item(old.Value(), "Ending");
    RootRef<Object> other = item(bystander.Value(), "Other");
    RootRef<Object> replaced = item(bystander.Value(), "Replaced");
    REQUIRE(world.With<Actor>(old.Value(),
                              [](Actor& value) noexcept { return value.SetReplicated(true); }));
    REQUIRE(add(old.Value(), carried.Handle()));
    REQUIRE(add(old.Value(), ending.Handle()));
    REQUIRE(add(bystander.Value(), other.Handle()));
    REQUIRE(world.MarkActorReplicationRefused(old.Value()));
    RegenSubobjectNotices heard;
    REQUIRE(world.AddActorObserver(&RegenSubobjectNotices::Hear, &heard));

    ActorRegenerationRecord record(fixture.allocator);
    REQUIRE(world.CaptureActorRegeneration(old.Value(), record));
    const ObjectHandle ended[] = {old.Value()};
    REQUIRE(world.EndActorsForRegeneration(Span<const ObjectHandle>(ended, 1)));

    // 새 Actor를 한 번 버려도 목록은 자리로 돌아온다.
    auto dropped = world.SpawnActorForRegeneration(record.type, record);
    REQUIRE(dropped);
    CHECK(world.ReplicatedSubobjects(dropped.Value()).Size() == 2);
    const ObjectHandle droppedActors[] = {dropped.Value()};
    REQUIRE(world.EndActorsForRegeneration(Span<const ObjectHandle>(droppedActors, 1)));

    auto fresh = world.SpawnActorForRegeneration(record.type, record);
    REQUIRE(fresh);
    CHECK(world.ReplicatedSubobjects(fresh.Value()).Size() == 2);
    RootRef<Object> remade = item(fresh.Value(), "Remade");
    HandleMoves moves{{old.Value(), fresh.Value()}, {carried.Handle(), remade.Handle()}};
    REQUIRE(world.RestoreActorRegeneration(fresh.Value(), record, &HandleMoves::Map, &moves));
    REQUIRE(world.RemapRegeneratedHandles(&HandleMoves::Map, &moves));
    const Span<const ObjectHandle> kept = world.ReplicatedSubobjects(fresh.Value());
    REQUIRE(kept.Size() == 1);
    CHECK(kept[0] == remade.Handle());
    // 아직 시작하지 않은 Actor의 것은 알리지 않는다.
    CHECK(heard.added == 0 && heard.removed == 0);
    // 포기했다는 표시도 이어받는다.
    CHECK(!world.WantsActorReplication(fresh.Value()));
    REQUIRE(world.With<Actor>(fresh.Value(), [](Actor& value) noexcept {
        CHECK(value.Replication().enabled);
        return value.SetReplicated(true);
    }));
    CHECK(world.WantsActorReplication(fresh.Value()));
    REQUIRE(world.FinishSpawning(fresh.Value()));

    // 재생성하지 않은 Actor의 객체만 바뀌면 뺀 것과 더한 것을 알린다.
    HandleMove move{other.Handle(), replaced.Handle()};
    REQUIRE(world.RemapRegeneratedHandles(&HandleMove::Map, &move));
    CHECK(heard.removed == 1 && heard.lastRemoved == move.from);
    CHECK(heard.added == 1 && heard.lastAdded == move.to);
    REQUIRE(world.ReplicatedSubobjects(bystander.Value()).Size() == 1);
    CHECK(world.ReplicatedSubobjects(bystander.Value())[0] == move.to);
    REQUIRE(world.RemoveActorObserver(&RegenSubobjectNotices::Hear, &heard));
    // World가 닫히려면 객체를 쥔 참조가 없어야 한다.
    for (RootRef<Object>* held : {&carried, &ending, &other, &replaced, &remade}) {
        held->Reset();
    }

    REQUIRE(world.Shutdown());
}

// 묶음의 한 Actor를 정리하는 hook이 아직 끝나지 않은 다른 Actor의 복제를 바꾸면, 새 Actor는 바뀐
// 것을 이어받는다.
TEST(ActorRegeneration_KeepsReplicationChangedByAnotherActorsEnd) {
    RegenFixture fixture;
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    REQUIRE(world.BeginPlay());
    regenHooks.Clear();
    auto first = world.SpawnActor<RegenActor>();
    auto second = world.SpawnActor<RegenActor>();
    REQUIRE(first && second);
    REQUIRE(world.Tick(FrameSeconds));
    const auto item = [&](StringView name) noexcept {
        auto made = world.Objects().NewObject<Object>(
            world.Access(), ObjectTypeIdOf<world_fixture::ReplicatedItem>(), second.Value(), name);
        CHECK(made);
        return made ? Move(made.Value()) : RootRef<Object>();
    };
    RootRef<Object> dropped = item("Dropped");
    RootRef<Object> late = item("Late");
    REQUIRE(world.With<Actor>(second.Value(), [&](Actor& value) noexcept {
        CHECK(value.SetReplicated(true));
        return value.AddReplicatedSubobject(dropped.Handle());
    }));
    RegenSubobjectNotices heard;
    REQUIRE(world.AddActorObserver(&RegenSubobjectNotices::Hear, &heard));

    ActorRegenerationRecord records[] = {ActorRegenerationRecord(fixture.allocator),
                                         ActorRegenerationRecord(fixture.allocator)};
    REQUIRE(world.CaptureActorRegeneration(first.Value(), records[0]));
    REQUIRE(world.CaptureActorRegeneration(second.Value(), records[1]));
    struct Meddler {
        World& world;
        ObjectHandle first;
        ObjectHandle second;
        ObjectHandle dropped;
        ObjectHandle late;
        uint32 runs = 0;
    } meddler{world, first.Value(), second.Value(), dropped.Handle(), late.Handle()};
    regenHooks.onActorDestroyUser = &meddler;
    regenHooks.onActorDestroy = [](void* user, ObjectHandle actor) noexcept {
        Meddler& self = *static_cast<Meddler*>(user);
        if (actor != self.first) {
            return;
        }

        ++self.runs;
        CHECK(self.world.With<Actor>(self.second, [&](Actor& value) noexcept {
            CHECK(value.RemoveReplicatedSubobject(self.dropped));
            CHECK(value.AddReplicatedSubobject(self.late));
            return value.StopReplication(true);
        }));
    };
    const ObjectHandle ended[] = {first.Value(), second.Value()};
    REQUIRE(world.EndActorsForRegeneration(Span<const ObjectHandle>(ended, 2)));
    regenHooks.Clear();
    CHECK(meddler.runs == 1);
    // Ending에서도 목록을 읽을 수 있다.
    CHECK((heard.removed == 1 && heard.added == 1 && heard.listedAtEnd == 1));

    auto fresh = world.SpawnActorForRegeneration(records[1].type, records[1]);
    REQUIRE(fresh);
    const Span<const ObjectHandle> kept = world.ReplicatedSubobjects(fresh.Value());
    CHECK((kept.Size() == 1 && kept[0] == late.Handle()));
    HandleMove move{second.Value(), fresh.Value()};
    REQUIRE(world.RestoreActorRegeneration(fresh.Value(), records[1], &HandleMove::Map, &move));
    // 켜져 있지만 게임이 끝낸 상태다.
    CHECK(!world.WantsActorReplication(fresh.Value()));
    CHECK(world.With<Actor>(fresh.Value(), [](Actor& value) noexcept {
        CHECK(value.Replication().enabled);
        return value.SetReplicated(true);
    }));
    CHECK(world.WantsActorReplication(fresh.Value()));

    // 새 Actor를 만들지 않은 자리가 열린 채 World가 끝나도 된다.
    REQUIRE(world.RemoveActorObserver(&RegenSubobjectNotices::Hear, &heard));
    dropped.Reset();
    late.Reset();
    REQUIRE(world.Shutdown());
}

// 다른 Actor의 ProjectileMovementComponent가 갱신·유도 대상으로 쓰던 component를 재생성하면 두
// handle이 새 component로 가고, 갱신 대상은 setter로 다시 걸린다(새 component의
// physicsVolumeChanged 구독) — 다음 Tick에도 풀리지 않는다(ScriptRuntime 31장 32.65절 c5d2-D2).
TEST(ActorRegeneration_MovementFollowsRegeneratedComponent) {
    RegenFixture fixture;
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    REQUIRE(world.BeginPlay());

    auto host = world.SpawnActor<RegenActor>();
    auto mover = world.SpawnActor<RegenActor>();
    REQUIRE(host && mover);
    const ObjectHandle hostRoot = fixture.AddScene(host.Value(), true);
    const ObjectHandle body = fixture.AddScene(host.Value(), false);
    REQUIRE(!hostRoot.IsNull() && !body.IsNull());
    REQUIRE(fixture.Attach(body, hostRoot, {}, Vec3d(0.0, 0.0, 10.0)));
    auto projectile = world.AddComponent<ProjectileMovementComponent>(mover.Value());
    REQUIRE(projectile);
    const auto setUpMovement = [body](ProjectileMovementComponent& movement) noexcept {
        movement.SetHomingTargetComponent(body);
#if !ROCKS_WITH_EDITOR_DATA
        // 편집 데이터 없는 빌드: 이동 설정이 켜짐이다 — 새 대상 기본값(꺼짐)과 달라 다시 두기가
        // 보인다(c5e5).
        movement.SetComponentShouldUpdatePhysicsVolume(true);
#endif
        if (auto set = movement.SetUpdatedComponent(body); !set) {
            return set;
        }

        // 게임이 멈춰 둔 이동이다 — 재생성이 다시 켜지 않는다(c5d3-D2).
        return movement.SetTickEnabled(false);
    };
    REQUIRE(world.With<ProjectileMovementComponent>(projectile.Value(), setUpMovement));
#if ROCKS_WITH_EDITOR_DATA
    // 편집 데이터 빌드: 게임이 대상의 볼륨 추적을 켰다(이동 설정은 꺼짐 — 기본값과 달라 옮긴다,
    // c5e3-D2·c5e4).
    REQUIRE(world.With<SceneComponent>(
        body, [](SceneComponent& scene) noexcept { scene.SetShouldUpdatePhysicsVolume(true); }));
#endif

    ComponentRegenerationRecord record(fixture.allocator);
    REQUIRE(world.CaptureComponentRegeneration(body, record));
    const ObjectHandle ended[] = {body};
    REQUIRE(world.EndComponentsForRegeneration(Span<const ObjectHandle>(ended, 1)));
    auto fresh = world.AddComponentForRegeneration(host.Value(), record.type, record);
    REQUIRE(fresh);
    RegenRemap remap;
    remap.Add(body, fresh.Value());
    REQUIRE(world.RestoreComponentRegeneration(fresh.Value(), record, &RegenRemap::Map, &remap));

    auto changed = world.RemapRegeneratedHandles(&RegenRemap::Map, &remap);
    REQUIRE(changed);
    CHECK(changed.Value() == 2);
    REQUIRE(world.FinishComponentRegeneration(fresh.Value()));
    auto follows = world.With<ProjectileMovementComponent>(
        projectile.Value(), [&](ProjectileMovementComponent& movement) noexcept {
            return movement.UpdatedComponent() == fresh.Value() &&
                   movement.HomingTargetComponent() == fresh.Value() && !movement.IsTickEnabled();
        });
    CHECK(follows && follows.Value());
    auto subscribed = world.With<SceneComponent>(fresh.Value(), [](SceneComponent& scene) noexcept {
        return scene.physicsVolumeChanged.IsBound();
    });
    CHECK(subscribed && subscribed.Value());
    // 편집 데이터 빌드는 게임이 켠 값을 옮기고, 없는 빌드는 이동 설정(켜짐)을 다시 둔다 — 둘 다
    // 새 대상 기본값(꺼짐)과 다르다(c5e3-D2·c5e5).
    auto tracking = world.With<SceneComponent>(fresh.Value(), [](SceneComponent& scene) noexcept {
        return scene.ShouldUpdatePhysicsVolume();
    });
    CHECK(tracking && tracking.Value());

    REQUIRE(world.Tick(FrameSeconds));
    auto kept = world.With<ProjectileMovementComponent>(
        projectile.Value(), [&](ProjectileMovementComponent& movement) noexcept {
            return movement.UpdatedComponent() == fresh.Value();
        });
    CHECK(kept && kept.Value());
    REQUIRE(world.Shutdown());
}

// 함께 재생성하다 잃은 자식(쌍에 없는 끝난 옛 객체)은 부모 되쓰기를 실패시키지 않는다 — Actor
// 기록의 자식과 component 기록의 자식 모두(ScriptRuntime 31장 32.67절 c5d3-D1).
TEST(ActorRegeneration_LostChildKeepsParent) {
    RegenFixture fixture;
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());

    auto parent = world.SpawnActor<RegenActor>();
    auto rider = world.SpawnActor<RegenActor>();
    auto host = world.SpawnActor<RegenActor>();
    auto badge = world.SpawnActor<RegenActor>();
    REQUIRE(parent && rider && host && badge);
    const ObjectHandle parentRoot = fixture.AddScene(parent.Value(), true);
    const ObjectHandle riderRoot = fixture.AddScene(rider.Value(), true);
    const ObjectHandle hostRoot = fixture.AddScene(host.Value(), true);
    const ObjectHandle arm = fixture.AddScene(host.Value(), false);
    const ObjectHandle badgeRoot = fixture.AddScene(badge.Value(), true);
    REQUIRE(!parentRoot.IsNull() && !riderRoot.IsNull() && !hostRoot.IsNull() && !arm.IsNull() &&
            !badgeRoot.IsNull());
    REQUIRE(fixture.Attach(riderRoot, parentRoot, {}, Vec3d(1.0, 0.0, 0.0)));
    REQUIRE(fixture.Attach(arm, hostRoot, {}, Vec3d(0.0, 1.0, 0.0)));
    REQUIRE(fixture.Attach(badgeRoot, arm, {}, Vec3d(0.0, 0.0, 1.0)));

    ActorRegenerationRecord parentRecord(fixture.allocator);
    ComponentRegenerationRecord armRecord(fixture.allocator);
    REQUIRE(world.CaptureActorRegeneration(parent.Value(), parentRecord));
    REQUIRE(world.CaptureComponentRegeneration(arm, armRecord));
    REQUIRE(parentRecord.children.Size() == 1);
    REQUIRE(armRecord.children.Size() == 1);

    // rider와 badge도 함께 끝났지만 다시 만들지 못했다(쌍에 없다).
    const ObjectHandle actors[] = {parent.Value(), rider.Value(), badge.Value()};
    const ObjectHandle components[] = {arm};
    REQUIRE(world.EndForRegeneration(Span<const ObjectHandle>(actors, 3),
                                     Span<const ObjectHandle>(components, 1)));

    auto freshParent = world.SpawnActorForRegeneration(parentRecord.type, parentRecord);
    REQUIRE(freshParent);
    const ObjectHandle freshParentRoot = fixture.AddScene(freshParent.Value(), true);
    auto freshArm = world.AddComponentForRegeneration(host.Value(), armRecord.type, armRecord);
    REQUIRE(!freshParentRoot.IsNull() && freshArm);
    RegenRemap remap;
    remap.Add(parent.Value(), freshParent.Value());
    remap.Add(parentRoot, freshParentRoot);
    remap.Add(arm, freshArm.Value());
    CHECK(
        world.RestoreActorRegeneration(freshParent.Value(), parentRecord, &RegenRemap::Map, &remap)
            .IsOk());
    CHECK(world.RestoreComponentRegeneration(freshArm.Value(), armRecord, &RegenRemap::Map, &remap)
              .IsOk());
    REQUIRE(world.FinishSpawning(freshParent.Value()));
    REQUIRE(world.FinishComponentRegeneration(freshArm.Value()));
    CHECK(fixture.ParentOf(freshArm.Value()) == hostRoot);
    CHECK(fixture.ChildAt(freshParentRoot, 0).IsNull());
    REQUIRE(world.Shutdown());
}

// 살아 있는 자식(쌍 밖 — 끝나지 않았다)을 다시 붙이지 못하면 부모 되쓰기가 실패한다(c5d3-D1의
// 건너뛰기는 끝난 자식만 — ScriptRuntime 31장 32.69절 c5d4 시험).
TEST(ActorRegeneration_LiveChildAttachFailureFails) {
    RegenFixture fixture;
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());

    auto parent = world.SpawnActor<RegenActor>();
    auto rider = world.SpawnActor<RegenActor>();
    REQUIRE(parent && rider);
    const ObjectHandle parentRoot = fixture.AddScene(parent.Value(), true);
    const ObjectHandle riderRoot = fixture.AddScene(rider.Value(), true);
    REQUIRE(!parentRoot.IsNull() && !riderRoot.IsNull());
    REQUIRE(fixture.Attach(riderRoot, parentRoot, {}, Vec3d(1.0, 0.0, 0.0)));

    ActorRegenerationRecord record(fixture.allocator);
    REQUIRE(world.CaptureActorRegeneration(parent.Value(), record));
    REQUIRE(record.children.Size() == 1);
    // 붙이기가 거부할 상대 transform(길이 0 회전)이다 — 자식은 살아 있다.
    record.children[0].relative.rotation = Quatd(0.0, 0.0, 0.0, 0.0);
    const ObjectHandle ended[] = {parent.Value()};
    REQUIRE(world.EndForRegeneration(Span<const ObjectHandle>(ended, 1), {}));

    auto fresh = world.SpawnActorForRegeneration(record.type, record);
    REQUIRE(fresh);
    const ObjectHandle freshRoot = fixture.AddScene(fresh.Value(), true);
    REQUIRE(!freshRoot.IsNull());
    RegenRemap remap;
    remap.Add(parent.Value(), fresh.Value());
    remap.Add(parentRoot, freshRoot);
    auto restored = world.RestoreActorRegeneration(fresh.Value(), record, &RegenRemap::Map, &remap);
    REQUIRE(!restored);
    CHECK(restored.Error() == ErrorCode::InvalidArgument);
    const ObjectHandle discard[] = {fresh.Value()};
    REQUIRE(world.EndActorsForRegeneration(Span<const ObjectHandle>(discard, 1)));
    REQUIRE(world.Shutdown());
}

// 옛 실행 중 root가 옮겨 간 새 객체가 SceneComponent가 아니면(새 revision에서 바뀌었다) 클래스
// root가 옛 root 자리에 놓인다(ScriptRuntime 31장 32.67절 c5d3-D4).
TEST(ActorRegeneration_NonSceneRuntimeRootPlacesClassRoot) {
    RegenFixture fixture;
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());

    auto old = world.SpawnActor<RegenActor>();
    REQUIRE(old);
    const ObjectHandle classRoot = fixture.AddScene(old.Value(), true);
    const ObjectHandle runtimeRoot = fixture.AddScene(old.Value(), true);
    REQUIRE(!classRoot.IsNull() && !runtimeRoot.IsNull());
    REQUIRE(fixture.RootOf(old.Value()) == runtimeRoot);
    REQUIRE(fixture.Place(runtimeRoot, Vec3d(0.0, 0.0, 40.0)));
    REQUIRE(fixture.Attach(classRoot, runtimeRoot, {}, Vec3d(5.0, 0.0, 0.0)));

    ActorRegenerationRecord record(fixture.allocator);
    REQUIRE(world.CaptureActorRegeneration(old.Value(), record));
    REQUIRE(record.root == runtimeRoot);
    const ObjectHandle ended[] = {old.Value()};
    REQUIRE(world.EndForRegeneration(Span<const ObjectHandle>(ended, 1), {}));

    auto fresh = world.SpawnActorForRegeneration(record.type, record);
    REQUIRE(fresh);
    const ObjectHandle freshClassRoot = fixture.AddScene(fresh.Value(), true);
    auto moved = world.AddComponent<ProjectileMovementComponent>(fresh.Value());
    REQUIRE(!freshClassRoot.IsNull() && moved);

    RegenRemap remap;
    remap.Add(old.Value(), fresh.Value());
    remap.Add(classRoot, freshClassRoot);
    remap.Add(runtimeRoot, moved.Value());
    REQUIRE(world.RestoreActorRegeneration(fresh.Value(), record, &RegenRemap::Map, &remap));
    REQUIRE(world.FinishSpawning(fresh.Value()));
    CHECK(fixture.RootOf(fresh.Value()) == freshClassRoot);
    CHECK(fixture.ParentOf(freshClassRoot).IsNull());
    CHECK(Near(fixture.WorldOf(freshClassRoot), Vec3d(0.0, 0.0, 40.0)));
    REQUIRE(world.Shutdown());
}

// PrimitiveComponent 이동 무시 목록의 Actor·component가 짝의 새 객체로 간다(32.65절 c5d2-D2 표).
TEST(ActorRegeneration_RemapsMoveIgnoreLists) {
    RegenFixture fixture;
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());

    auto mover = world.SpawnActor<RegenActor>();
    auto old = world.SpawnActor<RegenActor>();
    auto fresh = world.SpawnActor<RegenActor>();
    REQUIRE(mover && old && fresh);
    const ObjectHandle oldPart = fixture.AddScene(old.Value(), true);
    const ObjectHandle freshPart = fixture.AddScene(fresh.Value(), true);
    auto box = world.AddComponent<BoxComponent>(mover.Value());
    REQUIRE(!oldPart.IsNull() && !freshPart.IsNull() && box);
    const ObjectHandle oldActor = old.Value();
    REQUIRE(world.With<BoxComponent>(box.Value(), [&](BoxComponent& value) noexcept {
        return value.IgnoreActorWhenMoving(oldActor, true).IsOk() &&
               value.IgnoreComponentWhenMoving(oldPart, true).IsOk();
    }));

    RegenRemap remap;
    remap.Add(oldActor, fresh.Value());
    remap.Add(oldPart, freshPart);
    auto changed = world.RemapRegeneratedHandles(&RegenRemap::Map, &remap);
    REQUIRE(changed);
    CHECK(changed.Value() == 2);
    auto moved = world.With<BoxComponent>(box.Value(), [&](BoxComponent& value) noexcept {
        return value.MoveIgnoreActors().Size() == 1 &&
               value.MoveIgnoreActors()[0] == fresh.Value() &&
               value.MoveIgnoreComponents().Size() == 1 &&
               value.MoveIgnoreComponents()[0] == freshPart;
    });
    CHECK(moved && moved.Value());
    REQUIRE(world.Shutdown());
}

// component와 Actor를 함께 끝낸다(ScriptRuntime 31장 32.61절 c5b5-D1): 두 목록을 먼저 모두 검사해
// 하나라도 틀리면 아무것도 끝내지 않고, 끝나는 component의 hook이 묶음의 Actor에 파괴를 요청해도
// 그 Actor까지 끝낸다.
TEST(ActorRegeneration_EndsComponentsAndActorsTogether) {
    RegenFixture fixture;
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());

    auto host = world.SpawnActor<RegenActor>();
    auto victim = world.SpawnActor<RegenActor>();
    auto doomed = world.SpawnActor<RegenActor>();
    REQUIRE(host && victim && doomed);
    const ObjectHandle part = fixture.AddScene(host.Value(), false, true);
    const ObjectHandle target = victim.Value();
    REQUIRE(!part.IsNull());
    REQUIRE(world.DestroyActor(doomed.Value()));

    // 파괴 대기 Actor가 목록에 있으면 component도 끝내지 않는다.
    const ObjectHandle stale[] = {victim.Value(), doomed.Value()};
    CHECK(world
              .EndForRegeneration(Span<const ObjectHandle>(stale, 2),
                                  Span<const ObjectHandle>(&part, 1))
              .Error() == ErrorCode::Destroyed);
    CHECK(world.EndForRegeneration(Span<const ObjectHandle>(), Span<const ObjectHandle>(&target, 1))
              .Error() == ErrorCode::StaleHandle);
    CHECK(fixture.ComponentStateOf(part) == ComponentState::Initialized);
    CHECK(world.GetActorState(victim.Value()));

    regenHooks.count = 0;
    regenHooks.destroyWorld = &world;
    regenHooks.destroyTarget = victim.Value();
    REQUIRE(world.EndForRegeneration(Span<const ObjectHandle>(&target, 1),
                                     Span<const ObjectHandle>(&part, 1)));
    regenHooks.destroyWorld = nullptr;
    CHECK(!world.GetComponentState(part));
    CHECK(!world.GetActorState(victim.Value()));
    CHECK(world.GetActorState(host.Value()));
    // component의 Destroy가 먼저, 그 뒤 Actor다.
    REQUIRE(regenHooks.count >= 2);
    CHECK(regenHooks.entries[0].hook == RegenHook::Disable);
    CHECK(regenHooks.entries[0].actor == part);
    bool victimEnded = false;
    for (usize index = 0; index < regenHooks.count; ++index) {
        victimEnded = victimEnded || (regenHooks.entries[index].hook == RegenHook::Destroy &&
                                      regenHooks.entries[index].actor == victim.Value());
    }

    CHECK(victimEnded);
    REQUIRE(world.Shutdown());
}

#if ROCKS_WITH_EDITOR_DATA
// 엔진 필드의 강한 참조(32.56절 c5b2-D1): 같은 묶음의 대상은 새 객체로 옮기고, 재생성되지 않고 끝난
// 대상을 가리키는 필드는 그 필드만 버린다(같은 객체의 값 필드는 옮긴다).
TEST(ActorRegeneration_ReferenceFieldsRemapOrDropAlone) {
    RegenFixture fixture;
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    using world_fixture::ReferenceProbeComponent;

    auto host = world.SpawnActor<RegenActor>();
    auto victim = world.SpawnActor<RegenActor>();
    REQUIRE(host && victim);
    auto first = world.AddComponent<ReferenceProbeComponent>(host.Value());
    auto second = world.AddComponent<ReferenceProbeComponent>(host.Value());
    REQUIRE(first && second);
    const auto point = [&](ObjectHandle holder, ObjectHandle target) noexcept {
        return world
            .With<ReferenceProbeComponent>(holder,
                                           [&](ReferenceProbeComponent& probe) noexcept {
                                               return world.Objects().SetReference(
                                                   world.Access(), holder, probe.strong, target);
                                           })
            .IsOk();
    };
    REQUIRE(point(first.Value(), second.Value()));
    REQUIRE(point(second.Value(), victim.Value()));
    REQUIRE(world.With<Component>(
        second.Value(), [](Component& value) noexcept { return value.SetEnabled(false); }));

    ComponentRegenerationRecord firstRecord(fixture.allocator);
    ComponentRegenerationRecord secondRecord(fixture.allocator);
    REQUIRE(world.CaptureComponentRegeneration(first.Value(), firstRecord));
    REQUIRE(world.CaptureComponentRegeneration(second.Value(), secondRecord));
    REQUIRE(firstRecord.fields.Size() == 1 && secondRecord.fields.Size() == 1);
    CHECK(firstRecord.fields[0].references.Size() == 1);
    CHECK(secondRecord.fields[0].references.Size() == 1);
    CHECK(!secondRecord.fields[0].values.IsEmpty());

    const ObjectHandle ended[] = {first.Value(), second.Value()};
    REQUIRE(world.EndComponentsForRegeneration(Span<const ObjectHandle>(ended, 2)));
    // 둘째의 참조 대상은 재생성되지 않고 끝난다.
    REQUIRE(world.DestroyActor(victim.Value()));
    REQUIRE(world.Settle());

    auto freshFirst =
        world.AddComponentForRegeneration(host.Value(), firstRecord.type, firstRecord);
    auto freshSecond =
        world.AddComponentForRegeneration(host.Value(), secondRecord.type, secondRecord);
    REQUIRE(freshFirst && freshSecond);
    RegenRemap remap;
    remap.Add(first.Value(), freshFirst.Value());
    remap.Add(second.Value(), freshSecond.Value());
    ActorRegenerationFieldOutcome firstCarried;
    ActorRegenerationFieldOutcome secondCarried;
    REQUIRE(world.RestoreComponentRegeneration(freshFirst.Value(), firstRecord, &RegenRemap::Map,
                                               &remap, &firstCarried));
    REQUIRE(world.RestoreComponentRegeneration(freshSecond.Value(), secondRecord, &RegenRemap::Map,
                                               &remap, &secondCarried));
    CHECK(firstCarried.written == 1 && firstCarried.dropped == 0 && firstCarried.lost == 0);
    const uint32 secondValues = static_cast<uint32>(secondRecord.fields[0].values.Size());
    CHECK(secondCarried.written == secondValues);
    CHECK(secondCarried.dropped == 1 && secondCarried.lost == 0);
    const auto strongOf = [&](ObjectHandle holder) noexcept {
        auto target = world.With<ReferenceProbeComponent>(
            holder, [](ReferenceProbeComponent& probe) noexcept { return probe.strong.Handle(); });
        return target ? target.Value() : ObjectHandle{};
    };
    CHECK(strongOf(freshFirst.Value()) == freshSecond.Value());
    CHECK(strongOf(freshSecond.Value()).IsNull());
    CHECK(!fixture.EnabledOf(freshSecond.Value()));

    REQUIRE(world.FinishComponentRegeneration(freshFirst.Value()));
    REQUIRE(world.FinishComponentRegeneration(freshSecond.Value()));
    REQUIRE(world.Shutdown());
}

// 다른 타입 기록의 필드(32.56절 c5b2-D5): RegenScene에서 잡은 엔진 필드 상자를 SceneComponent의
// 같은 필드에 다시 묶어 쓴다(상속 필드는 타입마다 스키마 사본이라 묶음이 다르다).
TEST(ActorRegeneration_FieldsRebindToAnotherType) {
    RegenFixture fixture;
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());

    auto host = world.SpawnActor<RegenActor>();
    REQUIRE(host);
    const ObjectHandle arm = fixture.AddScene(host.Value(), false, true);
    REQUIRE(!arm.IsNull());
    REQUIRE(world.With<Component>(
        arm, [](Component& value) noexcept { return value.SetEnabled(false); }));
    ComponentRegenerationRecord record(fixture.allocator);
    REQUIRE(world.CaptureComponentRegeneration(arm, record));
    REQUIRE(record.fields.Size() == 1);
    const uint32 total =
        static_cast<uint32>(record.fields[0].values.Size() + record.fields[0].references.Size());
    REQUIRE(total != 0);

    const ObjectHandle ended[] = {arm};
    REQUIRE(world.EndComponentsForRegeneration(Span<const ObjectHandle>(ended, 1)));
    auto fresh =
        world.AddComponentForRegeneration(host.Value(), ObjectTypeIdOf<SceneComponent>(), record);
    REQUIRE(fresh);
    RegenRemap remap;
    remap.Add(arm, fresh.Value());
    ActorRegenerationFieldOutcome carried;
    REQUIRE(world.RestoreComponentRegeneration(fresh.Value(), record, &RegenRemap::Map, &remap,
                                               &carried));
    CHECK(carried.written == total && carried.dropped == 0 && carried.lost == 0);
    CHECK(!fixture.EnabledOf(fresh.Value()));
    REQUIRE(world.FinishComponentRegeneration(fresh.Value()));
    REQUIRE(world.Shutdown());
}
#endif

} // namespace world_actor_regeneration_tests_file
