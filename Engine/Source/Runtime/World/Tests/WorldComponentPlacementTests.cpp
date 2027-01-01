#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Math/Rotator.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/ActorObserver.h>
#include <World/ActorPlacement.h>
#include <World/Component.generated.h>
#include <World/Movement/MovementComponent.generated.h>
#include <World/Movement/RotatingMovementComponent.generated.h>
#include <World/Movement/RotatingMovementComponent.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/Primitives/BoxComponent.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/ScopedMovementUpdate.h>
#include <World/World.h>
#include <WorldTestFixtures/ReplicatedActorFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>
#include <math.h>

// 루트가 아닌 component의 복제를 위해 World가 하는 일이다(Docs/Design/EngineRuntime 44.15절, 게임
// 네트워킹 6.35절): 바뀐 component 찾기, 복제 표지와 그 알림, 서버가 옮기는 까닭 둘, 시작 미루기.
namespace rocks::test::world_component_placement_tests_file {

using world_fixture::ReplicatedComponent;

namespace {

constexpr double Tolerance = 1.0e-6;
constexpr double FrameSeconds = 1.0 / 60.0;

bool NearVector(const Vec3d& value, const Vec3d& expected) noexcept {
    return fabs(value.x - expected.x) <= Tolerance && fabs(value.y - expected.y) <= Tolerance &&
           fabs(value.z - expected.z) <= Tolerance;
}

Transform At(double x, double y, double z) noexcept {
    return Transform(Quatd::Identity(), Vec3d(x, y, z), Vec3d::One());
}

// HookScene이 적는 것과, hook 안에서 할 일이다.
struct HookRecord {
    uint32 registered = 0;
    uint32 awake = 0;
    uint32 enabled = 0;
    uint32 started = 0;
    uint32 destroyed = 0;
    Vec3d atRegister;
    bool replicateOnAwake = false;
    bool replicateOnEnable = false;
};

// hook이 불린 수와 등록할 때의 자리를 적는다. 고르면 hook 안에서 복제 표지를 켠다.
class HookScene final : public SceneComponent {
    ROCKS_NATIVE_TYPE(HookScene, SceneComponent, 0x7d21c0b84fa9e635ull, 0x9e5b36f1a80d472cull)

public:
    explicit HookScene(Allocator& allocator) noexcept : SceneComponent(allocator) {
    }

    static inline HookRecord record;

protected:
    Result<void> OnRegister() noexcept override {
        ++record.registered;
        record.atRegister = WorldLocation();
        return SceneComponent::OnRegister();
    }

    Result<void> OnAwake() noexcept override {
        ++record.awake;
        CHECK((!record.replicateOnAwake || SetReplicated(true).IsOk()));
        return SceneComponent::OnAwake();
    }

    void OnEnable() noexcept override {
        SceneComponent::OnEnable();
        ++record.enabled;
        CHECK((!record.replicateOnEnable || SetReplicated(true).IsOk()));
    }

    void OnStart() noexcept override {
        SceneComponent::OnStart();
        ++record.started;
    }

    void OnDestroy(EndPlayReason reason) noexcept override {
        ++record.destroyed;
        SceneComponent::OnDestroy(reason);
    }
};

// 클래스 기본값이 다른 component다.
class DefaultReplicatedScene final : public SceneComponent {
    ROCKS_NATIVE_TYPE(DefaultReplicatedScene, SceneComponent, 0x43b8e7105dc2fa96ull,
                      0xa60f92d47b1c83e5ull)

public:
    explicit DefaultReplicatedScene(Allocator& allocator) noexcept : SceneComponent(allocator) {
        InitializeReplicated(true);
        InitializeReplicateTransform(false);
    }
};

struct ComponentWorld {
    explicit ComponentWorld(WorldKind kind = WorldKind::Game) noexcept
        : failing(system), types(failing), modules(types, failing) {
        HookScene::record = HookRecord{};
        ready = RegisterWorldTypes(modules).IsOk() &&
                generated::WorldTestFixtures::RegisterModuleTypes(modules).IsOk();
        if (ready) {
            auto hooked = RegisterNativeClass<HookScene>(types);
            auto defaulted = RegisterNativeClass<DefaultReplicatedScene>(types);
            ready = hooked && defaulted;
            if (ready) {
                hookToken = hooked.Value();
                defaultToken = defaulted.Value();
                hasTokens = true;
            }
        }

        WorldDesc desc;
        desc.name = "ComponentPlacement";
        desc.context = {0x434f4d50504c4143ull, 1};
        desc.timeStep = {FrameSeconds, 0.25, 8};
        desc.kind = kind;
        auto created = UniquePtr<World>::TryMake(failing, failing, types, desc);
        ready = ready && created;
        if (ready) {
            world = Move(created.Value());
            ready = world->Initialize().IsOk() &&
                    (kind != WorldKind::Game || world->BeginPlay().IsOk());
        }
    }

    ~ComponentWorld() {
        failing.DisableFailure();
        world.Reset();
        if (hasTokens) {
            CHECK(types.Unregister(defaultToken).IsOk());
            CHECK(types.Unregister(hookToken).IsOk());
        }

        CHECK(modules.Unregister().IsOk());
    }

    // 원점에 루트가 있는, 아직 끝내지 않은 Actor다. received면 서버에서 받았다.
    ObjectHandle Begin(bool received) noexcept {
        auto actor = world->SpawnActorDeferred<Actor>();
        CHECK(actor);
        if (!actor) {
            return {};
        }

        CHECK((!received || world->MarkActorReceived(actor.Value()).IsOk()));
        SetRoot(actor.Value(), Add<SceneComponent>(actor.Value()));
        return actor.Value();
    }

    ObjectHandle Spawn(bool received = false) noexcept {
        const ObjectHandle actor = Begin(received);
        CHECK(world->FinishSpawning(actor));
        return actor;
    }

    template <class T>
    ObjectHandle Add(ObjectHandle actor) noexcept {
        auto added = world->AddComponent<T>(actor);
        CHECK(added);
        return added ? added.Value() : ObjectHandle{};
    }

    // actor의 루트에 붙은 component를 at(상대)에 더한다.
    template <class T = SceneComponent>
    ObjectHandle AddPart(ObjectHandle actor, const Vec3d& at) noexcept {
        const ObjectHandle part = Add<T>(actor);
        Attach(part, Root(actor));
        MoveTo(part, at);
        return part;
    }

    ObjectHandle Root(ObjectHandle actor) noexcept {
        auto root =
            world->With<Actor>(actor, [](Actor& value) noexcept { return value.RootComponent(); });
        return root ? root.Value() : ObjectHandle{};
    }

    void SetRoot(ObjectHandle actor, ObjectHandle root) noexcept {
        CHECK(world->With<Actor>(
            actor, [root](Actor& value) noexcept { return value.SetRootComponent(root); }));
    }

    template <class Call>
    bool On(ObjectHandle scene, Call&& call) noexcept {
        return world
            ->With<SceneComponent>(scene, [&](SceneComponent& value) noexcept { call(value); })
            .IsOk();
    }

    void Attach(ObjectHandle child, ObjectHandle parent) noexcept {
        CHECK(On(child, [parent](SceneComponent& value) noexcept {
            CHECK(value.AttachTo(parent, AttachmentRules::KeepRelativeTransform()));
        }));
    }

    void MoveTo(ObjectHandle scene, const Vec3d& at) noexcept {
        CHECK(On(scene,
                 [&](SceneComponent& value) noexcept { CHECK(value.SetRelativeLocation(at)); }));
    }

    Vec3d LocationOf(ObjectHandle scene) noexcept {
        Vec3d location;
        CHECK(On(scene, [&](SceneComponent& value) noexcept { location = value.WorldLocation(); }));
        return location;
    }

    ObjectHandle ParentOf(ObjectHandle scene) noexcept {
        ObjectHandle parent;
        CHECK(On(scene, [&](SceneComponent& value) noexcept { parent = value.Parent(); }));
        return parent;
    }

    bool Held(ObjectHandle scene) noexcept {
        bool held = false;
        CHECK(On(scene, [&](SceneComponent& value) noexcept { held = value.IsMovedByServer(); }));
        return held;
    }

    Result<void> Apply(ObjectHandle scene, const ReceivedPlacement& placement) noexcept {
        return world->With<SceneComponent>(scene, [&](SceneComponent& value) noexcept {
            return value.ApplyReceivedPlacement(placement);
        });
    }

    Result<void> SetReplicated(ObjectHandle component, bool replicated) noexcept {
        return world->With<Component>(component, [replicated](Component& value) noexcept {
            return value.SetReplicated(replicated);
        });
    }

    bool IsReplicated(ObjectHandle component) noexcept {
        auto replicated = world->With<Component>(
            component, [](Component& value) noexcept { return value.IsReplicated(); });
        return replicated && replicated.Value();
    }

    Result<void> SetReplicateTransform(ObjectHandle scene, bool replicated) noexcept {
        return world->With<SceneComponent>(scene, [replicated](SceneComponent& value) noexcept {
            return value.SetReplicateTransform(replicated);
        });
    }

    // 편집 화면처럼 필드 경로로 쓴다.
    bool Edit(ObjectHandle object, StringView field, bool on) noexcept {
        auto type = world->Objects().AcquireType(world->Access(), object);
        PropertyPathBuffer path;
        if (!type || !ParsePropertyPath(type.Value(), field, path)) {
            return false;
        }

        FieldValue value(system);
        value.kind = ValueKind::Bool;
        value.boolean = on;
        return PathWrite(world->Objects(), world->Access(), object, path.View(), value).IsOk();
    }

    ComponentState StateOf(ObjectHandle component) noexcept {
        auto state = world->GetComponentState(component);
        return state ? state.Value() : ComponentState::PendingDestroy;
    }

    bool Frames(uint32 count) noexcept {
        bool complete = true;
        for (uint32 frame = 0; frame < count; ++frame) {
            complete = world->Tick(FrameSeconds).IsOk() && complete;
        }

        return complete;
    }

    SystemAllocator system;
    NFailAllocator failing;
    TypeRegistry types;
    ModuleRegistration modules;
    TypeRegistrationToken hookToken;
    TypeRegistrationToken defaultToken;
    bool hasTokens = false;
    UniquePtr<World> world;
    bool ready = false;
};

struct ComponentMoves {
    explicit ComponentMoves(ComponentWorld& fixture) noexcept
        : owner(fixture), list(fixture.system) {
    }

    // 이미 없어진 것도 나올 수 있다. 그것은 뺀다.
    usize Take() noexcept {
        Array<MovedComponent> taken(owner.system);
        CHECK(owner.world->TakeMovedComponents(taken));
        list.Clear();
        for (const MovedComponent& moved : taken) {
            CHECK(
                (owner.world->GetOwningActor(moved.component).IsNull() || list.TryPushBack(moved)));
        }

        return list.Size();
    }

    // 꺼낸 목록이 component 하나뿐인지 본다. 소유 Actor도 맞아야 한다.
    bool Only(ObjectHandle component, bool teleported = false) noexcept {
        return Take() == 1 && list[0].component == component &&
               list[0].actor == owner.world->GetOwningActor(component) &&
               list[0].teleported == teleported;
    }

    bool Has(ObjectHandle component) const noexcept {
        uint32 found = 0;
        for (const MovedComponent& moved : list) {
            found += moved.component == component ? 1 : 0;
        }

        return found == 1;
    }

    ComponentWorld& owner;
    Array<MovedComponent> list;
};

// World 범주의 경고 가운데 text가 든 것을 센다.
class WarningText final : public RuntimeLogSink {
public:
    explicit WarningText(StringView text) noexcept : text_(text) {
    }

    Result<void> Write(const LogEvent& event) noexcept override {
        count += event.level == LogLevel::Warning && event.category == StringView("World") &&
                         StringView(event.message).Contains(text_, StringComparison::CaseSensitive)
                     ? 1
                     : 0;
        return Result<void>::Success();
    }

    uint32 count = 0;

private:
    StringView text_;
};

struct WarningLog {
    explicit WarningLog(StringView text) noexcept
        : warnings(text), logs(allocator, MakeConfig()),
          started(logs.Start() && logs.AddSink(warnings)), installed(logs) {
        CHECK(started);
    }

    static LogSystemConfig MakeConfig() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Debug;
        return config;
    }

    uint32 Count() noexcept {
        (void)logs.Pump();
        return warnings.count;
    }

    SystemAllocator allocator;
    WarningText warnings;
    LogSystem logs;
    // 시작한 뒤에 설치한다.
    bool started;
    LogInstallScope installed;
};

// component의 알림만 적는다.
struct ComponentNotices {
    static constexpr usize Capacity = 16;

    static void Hear(void* context, World&, const ActorNotice& notice) noexcept {
        auto& self = *static_cast<ComponentNotices*>(context);
        if (notice.kind != ActorNoticeKind::ComponentReplicationChanged &&
            notice.kind != ActorNoticeKind::ComponentAdded) {
            return;
        }

        CHECK(self.count < Capacity);
        if (self.count < Capacity) {
            self.heard[self.count++] = notice;
        }
    }

    // 적은 것이 component의 kinds 차례대로인지다. 보고 나면 비운다.
    bool Are(ObjectHandle component, std::initializer_list<ActorNoticeKind> kinds) noexcept {
        bool same = kinds.size() == count;
        usize index = 0;
        for (const ActorNoticeKind kind : kinds) {
            same = same && heard[index].kind == kind && heard[index].object == component;
            ++index;
        }

        count = 0;
        return same;
    }

    ActorNotice heard[Capacity];
    usize count = 0;
};

} // namespace

// 배치를 쓰는 자리마다 그 component가 한 번 적힌다. 속도는 배치와 함께 보내지 않으므로 적지
// 않는다.
TEST(WorldComponentPlacement_EveryWriteIsTracked) {
    ComponentWorld fixture;
    REQUIRE(fixture.ready);
    World& world = *fixture.world;
    ComponentMoves moves(fixture);
    const ObjectHandle actor = fixture.Spawn();
    const ObjectHandle other = fixture.Root(fixture.Spawn());
    const ObjectHandle part = fixture.AddPart(actor, Vec3d(1.0, 0.0, 0.0));
    const ObjectHandle untracked = fixture.AddPart(actor, Vec3d());
    CHECK(world.TrackComponentTransform(ObjectHandle{}, ComponentTransformTracking::Own).Error() ==
          ErrorCode::StaleHandle);
    CHECK(world.TrackComponentTransform(actor, ComponentTransformTracking::Own).Error() ==
          ErrorCode::StaleHandle);
    // 켜기만 해서는 적지 않는다.
    REQUIRE(world.TrackComponentTransform(part, ComponentTransformTracking::Own));
    CHECK(moves.Take() == 0);
    const auto marks = [&](auto&& write) noexcept {
        CHECK(fixture.On(part, write));
        CHECK(moves.Only(part));
        CHECK(moves.Take() == 0);
    };
    marks([](SceneComponent& scene) noexcept {
        CHECK(scene.SetRelativeLocation(Vec3d(2.0, 0.0, 0.0)));
    });
    // 월드 행렬을 읽지 않아 이미 dirty여도 적는다.
    marks([](SceneComponent& scene) noexcept {
        CHECK(scene.SetRelativeLocation(Vec3d(3.0, 0.0, 0.0)));
    });
    marks([](SceneComponent& scene) noexcept {
        CHECK(scene.SetRelativeRotation(Rotator<double>(0.0, 90.0, 0.0).ToQuaternion()));
    });
    marks([](SceneComponent& scene) noexcept {
        CHECK(scene.SetRelativeScale(Vec3d(2.0, 2.0, 2.0)));
    });
    marks([](SceneComponent& scene) noexcept {
        CHECK(scene.SetWorldLocationAndRotation(Vec3d(5.0, 0.0, 0.0), Quatd::Identity()));
    });
    marks([&](SceneComponent& scene) noexcept { CHECK(scene.AttachTo(other)); });
    marks([&](SceneComponent& scene) noexcept {
        CHECK(scene.AttachTo(other, AttachmentRules::KeepRelativeTransform(), "hand"));
    });
    marks([](SceneComponent& scene) noexcept { CHECK(scene.SetAbsolute(false, true, false)); });
    marks([](SceneComponent& scene) noexcept { CHECK(scene.Detach(AttachmentRule::KeepWorld)); });
    // 묶은 이동 안에서 갔다가 제자리로 돌아와도 적는다.
    {
        const ScopedMovementUpdate scope(world, part);
        fixture.MoveTo(part, Vec3d(50.0, 0.0, 0.0));
        fixture.MoveTo(part, Vec3d(5.0, 0.0, 0.0));
    }

    CHECK(moves.Only(part));
    CHECK(fixture.On(part, [](SceneComponent& scene) noexcept {
        scene.SetComponentVelocity(Vec3d(10.0, 0.0, 0.0));
    }));
    CHECK(moves.Take() == 0);

    // 추적하지 않는 것은 들지 않고, 끄면 남은 표시도 버린다.
    fixture.MoveTo(untracked, Vec3d(1.0, 1.0, 1.0));
    world.MarkComponentMoved(untracked);
    world.MarkComponentMoved(ObjectHandle{});
    CHECK(moves.Take() == 0);
    world.MarkComponentMoved(part, true);
    REQUIRE(world.TrackComponentTransform(part, ComponentTransformTracking::None));
    CHECK(!world.TakeComponentTeleport(part) && moves.Take() == 0);
    // 다시 켜도 버린 표시는 돌아오지 않고, 새로 쓴 것은 적힌다.
    REQUIRE(world.TrackComponentTransform(part, ComponentTransformTracking::Own));
    CHECK(moves.Take() == 0);
    fixture.MoveTo(part, Vec3d(6.0, 0.0, 0.0));
    CHECK(moves.Only(part));
    // 루트의 추적과는 따로다.
    Array<MovedActor> actors(fixture.system);
    REQUIRE(world.TakeMovedActors(actors));
    CHECK(actors.IsEmpty());
}

// 켜짐, 보임, 게임에서 숨김은 State부터 적고 이동은 Own부터 적는다. SceneComponent가 아니어도
// 켜짐은 적는다.
TEST(WorldComponentPlacement_StateIsTrackedWithoutMoves) {
    ComponentWorld fixture;
    REQUIRE(fixture.ready);
    World& world = *fixture.world;
    ComponentMoves moves(fixture);
    const ObjectHandle actor = fixture.Spawn();
    const ObjectHandle part = fixture.AddPart(actor, Vec3d());
    const ObjectHandle plain = fixture.Add<ReplicatedComponent>(actor);
    REQUIRE(world.TrackComponentTransform(plain, ComponentTransformTracking::State));
    const auto enable = [&](ObjectHandle component, bool on) noexcept {
        CHECK(world.With<Component>(
            component, [on](Component& value) noexcept { return value.SetEnabled(on); }));
    };
    for (const ComponentTransformTracking tracking :
         {ComponentTransformTracking::State, ComponentTransformTracking::Own,
          ComponentTransformTracking::WithParent}) {
        REQUIRE(world.TrackComponentTransform(part, tracking));
        (void)fixture.LocationOf(part);
        (void)moves.Take();
        for (const bool on : {false, true}) {
            const auto show = [on](SceneComponent& scene) noexcept { scene.SetVisibility(on); };
            CHECK(fixture.On(part, show));
            CHECK(moves.Only(part));
            // 같은 값은 적지 않는다.
            CHECK(fixture.On(part, show));
            CHECK(moves.Take() == 0);
            CHECK(fixture.On(part,
                             [on](SceneComponent& scene) noexcept { scene.SetHiddenInGame(!on); }));
            CHECK(moves.Only(part));
            enable(part, on);
            CHECK(moves.Only(part));
            enable(plain, on);
            CHECK(moves.Only(plain));
        }

        // 편집하듯 필드 경로로 바꿔도 같다.
        for (const StringView field :
             {StringView("visible"), StringView("hiddenInGame"), StringView("enabled")}) {
            const bool now = field != StringView("hiddenInGame");
            CHECK(fixture.Edit(part, field, !now));
            CHECK(moves.Only(part));
            CHECK(fixture.Edit(part, field, now));
            CHECK(moves.Only(part));
        }

        world.FlushDeferredEditEffects();
        (void)moves.Take();
        fixture.MoveTo(part, Vec3d(static_cast<double>(tracking), 1.0, 0.0));
        CHECK((moves.Take() == 1) == (tracking != ComponentTransformTracking::State));
    }

    // 부모에게서 내려온 숨김도 자식의 값이 바뀐 것이다.
    CHECK(fixture.On(fixture.Root(actor),
                     [](SceneComponent& scene) noexcept { scene.SetVisibility(false, true); }));
    CHECK(moves.Only(part));
}

// 부모의 이동은 WithParent만 적고, 읽은 뒤마다 다시 적는다.
TEST(WorldComponentPlacement_ParentMovesAreTrackedOnRequest) {
    ComponentWorld fixture;
    REQUIRE(fixture.ready);
    World& world = *fixture.world;
    ComponentMoves moves(fixture);
    const ObjectHandle actor = fixture.Spawn();
    const ObjectHandle middle = fixture.AddPart(actor, Vec3d());
    const ObjectHandle part = fixture.AddPart(actor, Vec3d(1.0, 0.0, 0.0));
    fixture.Attach(part, middle);
    double x = 0.0;
    const auto shove = [&]() noexcept {
        x += 1.0;
        fixture.MoveTo(fixture.Root(actor), Vec3d(x, 0.0, 0.0));
    };
    REQUIRE(world.TrackComponentTransform(part, ComponentTransformTracking::Own));
    (void)fixture.LocationOf(part);
    shove();
    CHECK(moves.Take() == 0);
    REQUIRE(world.TrackComponentTransform(part, ComponentTransformTracking::WithParent));
    (void)fixture.LocationOf(part);
    for (uint32 round = 0; round < 3; ++round) {
        shove();
        shove();
        CHECK(moves.Only(part));
        CHECK(NearVector(fixture.LocationOf(part), Vec3d(x + 1.0, 0.0, 0.0)));
    }
}

// 루트를 바꾸면 그 Actor의 추적하는 component를 모두 적는다. 옛 루트와 새 루트에 붙은 것은 다른
// Actor의 것도 적는다. 한 component가 루트이면서 추적될 수 있다.
TEST(WorldComponentPlacement_RootChangesMarkEveryTrackedComponent) {
    ComponentWorld fixture;
    REQUIRE(fixture.ready);
    World& world = *fixture.world;
    ComponentMoves moves(fixture);
    const ObjectHandle actor = fixture.Spawn();
    const ObjectHandle guest = fixture.Spawn();
    const ObjectHandle root = fixture.Root(actor);
    const ObjectHandle next = fixture.AddPart(actor, Vec3d(5.0, 0.0, 0.0));
    const ObjectHandle plain = fixture.Add<ReplicatedComponent>(actor);
    const ObjectHandle onRoot = fixture.AddPart(guest, Vec3d());
    const ObjectHandle onNext = fixture.AddPart(guest, Vec3d());
    const ObjectHandle elsewhere = fixture.AddPart(guest, Vec3d());
    fixture.Attach(onRoot, root);
    fixture.Attach(onNext, next);
    for (const ObjectHandle component : {root, next, plain, onRoot, onNext, elsewhere}) {
        REQUIRE(world.TrackComponentTransform(component, ComponentTransformTracking::State));
    }

    REQUIRE(world.TrackActorTransform(actor, ActorTransformTracking::Own));
    CHECK(moves.Take() == 0);
    fixture.SetRoot(actor, next);
    CHECK(moves.Take() == 5 && !moves.Has(elsewhere));
    for (const ObjectHandle component : {root, next, plain, onRoot, onNext}) {
        CHECK(moves.Has(component));
    }

    // 루트를 없애도 남은 것을 적는다. 없어진 것은 목록에서 빠진다.
    REQUIRE(world.DestroyComponent(next) && fixture.Frames(1));
    CHECK(fixture.Root(actor).IsNull());
    (void)moves.Take();
    CHECK(moves.Has(root) && moves.Has(plain) && !moves.Has(next));

    // 루트의 배치는 Actor의 추적과 component의 추적에 따로 적힌다.
    fixture.SetRoot(actor, root);
    REQUIRE(world.TrackComponentTransform(root, ComponentTransformTracking::Own));
    Array<MovedActor> actors(fixture.system);
    REQUIRE(world.TakeMovedActors(actors));
    (void)moves.Take();
    fixture.MoveTo(root, Vec3d(1.0, 0.0, 0.0));
    CHECK(moves.Only(root));
    REQUIRE(world.TakeMovedActors(actors));
    CHECK(actors.Size() == 1 && actors[0].actor == actor);
}

// 붙은 것을 적을 때는 추적하지 않는 component를 사이에 두고 붙은 것도 적는다. 자기는 적지 않는다.
TEST(WorldComponentPlacement_AttachedMarksReachPastOthers) {
    ComponentWorld fixture;
    REQUIRE(fixture.ready);
    World& world = *fixture.world;
    ComponentMoves moves(fixture);
    const ObjectHandle actor = fixture.Spawn();
    const ObjectHandle guest = fixture.Spawn();
    const ObjectHandle root = fixture.Root(actor);
    const ObjectHandle middle = fixture.AddPart(actor, Vec3d(1.0, 0.0, 0.0));
    const ObjectHandle inner = fixture.AddPart(actor, Vec3d(2.0, 0.0, 0.0));
    const ObjectHandle deep = fixture.AddPart(actor, Vec3d(3.0, 0.0, 0.0));
    const ObjectHandle beside = fixture.AddPart(actor, Vec3d(4.0, 0.0, 0.0));
    const ObjectHandle cargo = fixture.AddPart(guest, Vec3d(5.0, 0.0, 0.0));
    fixture.Attach(inner, middle);
    fixture.Attach(deep, inner);
    fixture.Attach(fixture.Root(guest), inner);
    for (const ObjectHandle component : {root, middle, deep, beside, cargo}) {
        REQUIRE(world.TrackComponentTransform(component, ComponentTransformTracking::Own));
    }

    REQUIRE(world.TrackActorTransform(actor, ActorTransformTracking::Own));
    REQUIRE(world.TrackActorTransform(guest, ActorTransformTracking::Own));
    Array<MovedActor> actors(fixture.system);
    REQUIRE(world.TakeMovedActors(actors));
    (void)moves.Take();
    world.MarkAttachedMoved(middle);
    CHECK(moves.Take() == 2 && moves.Has(deep) && moves.Has(cargo));
    REQUIRE(world.TakeMovedActors(actors));
    CHECK(actors.Size() == 1 && actors[0].actor == guest && !actors[0].teleported);

    // 붙은 것이 없거나 SceneComponent가 아니거나 없는 것이면 할 일이 없다.
    world.MarkAttachedMoved(deep);
    world.MarkAttachedMoved(fixture.Add<ReplicatedComponent>(actor));
    world.MarkAttachedMoved(ObjectHandle{});
    CHECK(moves.Take() == 0);

    // 루트를 바꿀 때도 끝까지 내려간다.
    fixture.SetRoot(actor, beside);
    REQUIRE(world.TakeMovedActors(actors));
    CHECK(actors.Size() == 2);
    CHECK(moves.Take() == 5 && moves.Has(cargo));
}

// 부모가 바뀌면 그 아래에 붙은 것도 적는다. 부모의 이동을 따로 적지 않거나 이미 다시 계산할 것으로
// 적혔어도 그렇다.
TEST(WorldComponentPlacement_ChangingAParentMarksWhatIsAttached) {
    ComponentWorld fixture;
    REQUIRE(fixture.ready);
    World& world = *fixture.world;
    ComponentMoves moves(fixture);
    const ObjectHandle actor = fixture.Spawn();
    const ObjectHandle guest = fixture.Spawn();
    const ObjectHandle carrier = fixture.Spawn();
    const ObjectHandle middle = fixture.AddPart(actor, Vec3d(1.0, 0.0, 0.0));
    const ObjectHandle cargo = fixture.AddPart(guest, Vec3d(5.0, 0.0, 0.0));
    fixture.Attach(fixture.Root(guest), middle);
    REQUIRE(world.TrackComponentTransform(cargo, ComponentTransformTracking::Own));
    REQUIRE(world.TrackActorTransform(guest, ActorTransformTracking::Own));
    Array<MovedActor> actors(fixture.system);
    const auto told = [&]() noexcept {
        CHECK(world.TakeMovedActors(actors));
        const bool part = moves.Take() == 1 && moves.Has(cargo);
        return part && actors.Size() == 1 && actors[0].actor == guest && !actors[0].teleported;
    };
    REQUIRE(world.TakeMovedActors(actors));
    (void)moves.Take();
    // 아무도 자리를 읽지 않으므로 두 번째부터는 이미 다시 계산할 것으로 적혀 있다.
    fixture.Attach(middle, fixture.Root(carrier));
    CHECK(told());
    fixture.Attach(middle, fixture.Root(actor));
    CHECK(told());
    CHECK(world.With<SceneComponent>(
        middle, [](SceneComponent& scene) noexcept { return scene.Detach(); }));
    CHECK(told());
    // 부모가 움직이기만 한 것은 적지 않는다.
    fixture.MoveTo(middle, Vec3d(9.0, 0.0, 0.0));
    REQUIRE(world.TakeMovedActors(actors));
    CHECK((actors.IsEmpty() && moves.Take() == 0));

    // 부모가 없어져 떼어질 때도 그렇다.
    fixture.Attach(middle, fixture.Root(carrier));
    CHECK(told());
    REQUIRE(world.DestroyActor(carrier));
    REQUIRE(fixture.Frames(1));
    CHECK(told());
}

// 부모가 없어져 옮겨 붙은 component도 적는다.
TEST(WorldComponentPlacement_LosingTheParentIsTracked) {
    ComponentWorld fixture;
    REQUIRE(fixture.ready);
    World& world = *fixture.world;
    ComponentMoves moves(fixture);
    const ObjectHandle actor = fixture.Spawn();
    const ObjectHandle carrier = fixture.Spawn();
    fixture.MoveTo(fixture.Root(carrier), Vec3d(100.0, 0.0, 0.0));
    const ObjectHandle middle = fixture.AddPart(actor, Vec3d(10.0, 0.0, 0.0));
    const ObjectHandle inner = fixture.AddPart(actor, Vec3d(1.0, 0.0, 0.0));
    const ObjectHandle outer = fixture.AddPart(actor, Vec3d(1.0, 0.0, 0.0));
    fixture.Attach(inner, middle);
    fixture.Attach(outer, fixture.Root(carrier));
    for (const ObjectHandle part : {inner, outer}) {
        REQUIRE(world.TrackComponentTransform(part, ComponentTransformTracking::Own));
    }

    REQUIRE(world.DestroyComponent(middle) && fixture.Frames(1));
    CHECK((moves.Only(inner) && moves.list[0].isRelinked));
    CHECK(fixture.ParentOf(inner) == fixture.Root(actor));
    CHECK(NearVector(fixture.LocationOf(inner), Vec3d(11.0, 0.0, 0.0)));
    REQUIRE(world.DestroyActor(carrier) && fixture.Frames(1));
    CHECK((moves.Only(outer) && moves.list[0].isRelinked));
    CHECK(fixture.ParentOf(outer).IsNull());
    CHECK(NearVector(fixture.LocationOf(outer), Vec3d(101.0, 0.0, 0.0)));
    // 어디에도 붙지 않은 component가 없어지면 옮겨 붙을 곳이 없다.
    const ObjectHandle loose = fixture.AddPart(actor, Vec3d(5.0, 0.0, 0.0));
    CHECK(fixture.On(loose, [](SceneComponent& scene) noexcept { CHECK(scene.Detach()); }));
    fixture.Attach(outer, loose);
    CHECK(moves.Only(outer));
    REQUIRE(world.DestroyComponent(loose) && fixture.Frames(1));
    CHECK((moves.Only(outer) && moves.list[0].isRelinked));
    CHECK(fixture.ParentOf(outer).IsNull());
    // 없어진 component와 Actor의 것은 목록에서 빠진다.
    world.MarkComponentMoved(inner);
    world.MarkComponentMoved(outer);
    REQUIRE(world.DestroyComponent(inner) && fixture.Frames(1));
    CHECK(moves.Only(outer));
    world.MarkComponentMoved(outer);
    REQUIRE(world.DestroyActor(actor) && fixture.Frames(1));
    CHECK(moves.Take() == 0);
}

// 이동 함수의 순간이동 방식이 적히고, 먼저 따로 꺼낼 수 있다.
TEST(WorldComponentPlacement_TeleportsAreMarked) {
    ComponentWorld fixture;
    REQUIRE(fixture.ready);
    World& world = *fixture.world;
    ComponentMoves moves(fixture);
    const ObjectHandle actor = fixture.Spawn();
    const ObjectHandle box = fixture.AddPart<BoxComponent>(actor, Vec3d());
    REQUIRE(world.TrackComponentTransform(box, ComponentTransformTracking::Own));
    const auto move = [&](TeleportMode mode) noexcept {
        CHECK(world.With<PrimitiveComponent>(box, [mode](PrimitiveComponent& value) noexcept {
            MoveOptions options;
            options.teleport = mode;
            CHECK(value.MoveComponent(Vec3d(10.0, 0.0, 0.0), Quatd::Identity(), false, nullptr,
                                      options));
        }));
    };
    for (const TeleportMode mode :
         {TeleportMode::None, TeleportMode::TeleportPhysics, TeleportMode::ResetPhysics}) {
        move(mode);
        CHECK(moves.Only(box, mode != TeleportMode::None));
    }

    // 뒤의 이동이 앞의 순간이동을 지우지 않는다. 꺼내면 이동만 남는다.
    move(TeleportMode::TeleportPhysics);
    move(TeleportMode::None);
    CHECK(world.TakeComponentTeleport(box) && !world.TakeComponentTeleport(box));
    CHECK(!world.TakeComponentTeleport(ObjectHandle{}));
    CHECK(moves.Only(box));
}

// 자리만 바뀐 것과, 붙은 곳이나 상태를 다시 읽어야 하는 것을 가른다. 섞이면 뒤의 것이다.
TEST(WorldComponentPlacement_RelinkedMovesAreToldApart) {
    ComponentWorld fixture;
    REQUIRE(fixture.ready);
    World& world = *fixture.world;
    ComponentMoves moves(fixture);
    const ObjectHandle actor = fixture.Spawn();
    const ObjectHandle other = fixture.Spawn();
    const ObjectHandle middle = fixture.AddPart(actor, Vec3d());
    const ObjectHandle part = fixture.AddPart(actor, Vec3d());
    fixture.Attach(part, middle);
    REQUIRE(world.TrackComponentTransform(part, ComponentTransformTracking::WithParent));
    double x = 0.0;
    const auto move = [&](ObjectHandle scene) noexcept {
        x += 1.0;
        fixture.MoveTo(scene, Vec3d(x, 0.0, 0.0));
    };
    const auto is = [&](bool relinked) noexcept {
        const bool same = moves.Only(part) && moves.list[0].isRelinked == relinked;
        (void)fixture.LocationOf(part);
        return same;
    };
    (void)fixture.LocationOf(part);
    REQUIRE(moves.Take() == 0);
    move(part);
    CHECK(is(false));
    move(middle);
    CHECK(is(false));
    const auto relinks = [&](ObjectHandle scene, auto&& change) noexcept {
        move(part);
        CHECK(fixture.On(scene, change));
        move(part);
        CHECK(is(true));
        move(part);
        CHECK(is(false));
    };
    relinks(part,
            [&](SceneComponent& scene) noexcept { CHECK(scene.AttachTo(fixture.Root(other))); });
    relinks(part, [&](SceneComponent& scene) noexcept { CHECK(scene.AttachTo(middle)); });
    relinks(part, [&](SceneComponent& scene) noexcept {
        CHECK(scene.AttachTo(middle, AttachmentRules::KeepRelativeTransform(), "hand"));
    });
    relinks(part,
            [](SceneComponent& scene) noexcept { CHECK(scene.SetAbsolute(true, false, false)); });
    relinks(part,
            [](SceneComponent& scene) noexcept { CHECK(scene.SetAbsolute(false, false, false)); });
    relinks(middle,
            [&](SceneComponent& scene) noexcept { CHECK(scene.AttachTo(fixture.Root(other))); });
    // 사이의 것이 같은 부모의 다른 socket으로 옮겼다. 아래의 것이 그 socket을 쓸 수 있다.
    relinks(middle, [&](SceneComponent& scene) noexcept {
        CHECK(
            scene.AttachTo(fixture.Root(other), AttachmentRules::KeepRelativeTransform(), "hand"));
    });
    relinks(middle,
            [](SceneComponent& scene) noexcept { CHECK(scene.SetAbsolute(true, false, false)); });
    // 같은 값을 다시 쓴 것은 자리만 바뀐 것과 같다.
    move(part);
    CHECK(fixture.On(middle, [](SceneComponent& scene) noexcept {
        CHECK(scene.SetAbsolute(true, false, false));
    }));
    CHECK(is(false));
    relinks(part, [](SceneComponent& scene) noexcept { scene.SetVisibility(false); });
    relinks(part, [](SceneComponent& scene) noexcept { CHECK(scene.SetEnabled(false)); });
    relinks(part, [](SceneComponent& scene) noexcept { CHECK(scene.Detach()); });
    relinks(part, [&](SceneComponent& scene) noexcept { CHECK(scene.AttachTo(middle)); });
    // 필드 경로로 쓴 절대 플래그도 그렇다. 자리는 미뤄 두었다가 바꾸지만 이것은 바로 적는다.
    for (const ObjectHandle scene : {part, middle}) {
        CHECK(fixture.Edit(scene, "absoluteScale", true));
        CHECK(is(true));
        world.FlushDeferredEditEffects();
        CHECK(is(false));
    }

    // 부모가 없어져 옮겨 붙은 것이다.
    move(part);
    REQUIRE(world.DestroyComponent(middle) && fixture.Frames(1));
    CHECK(is(true));
    move(part);
    CHECK(is(false));

    // 꺼낸 것을 되돌려 적으면 그대로다.
    world.MarkComponentMoved(moves.list[0]);
    CHECK(is(false));
    world.MarkComponentMoved(MovedComponent{.component = part, .teleported = true});
    world.MarkComponentMoved(MovedComponent{.component = part, .isRelinked = true});
    CHECK((moves.Only(part, true) && moves.list[0].isRelinked));
    const uint64 before = world.MoveMarks();
    world.MarkComponentMoved(part);
    world.MarkComponentMoved(part);
    world.MarkComponentMoved(actor);
    CHECK(world.MoveMarks() == before + 2);
    // 아무것도 움직이지 않은 파괴 요청도 센다. 두 번 요청해도 하나다.
    const ObjectHandle spare = fixture.AddPart(actor, Vec3d());
    const uint64 built = world.MoveMarks();
    CHECK((world.DestroyComponent(spare) && world.DestroyComponent(spare)));
    CHECK(world.MoveMarks() == built + 1);
}

// 목록에 넣을 메모리가 없어도 순간이동까지 남는다. 꺼낼 메모리가 없으면 그대로 있다.
TEST(WorldComponentPlacement_MarksSurviveMemoryFailure) {
    ComponentWorld fixture;
    REQUIRE(fixture.ready);
    World& world = *fixture.world;
    ComponentMoves moves(fixture);
    constexpr uint32 Count = 40;
    const ObjectHandle actor = fixture.Spawn();
    ObjectHandle parts[Count];
    for (ObjectHandle& part : parts) {
        part = fixture.AddPart(actor, Vec3d());
        REQUIRE(world.TrackComponentTransform(part, ComponentTransformTracking::Own));
    }

    fixture.failing.FailFromAttempt(1);
    for (uint32 index = 0; index < Count; ++index) {
        world.MarkComponentMoved(
            MovedComponent{.component = parts[index], .teleported = index % 2 == 1});
        world.MarkComponentMoved(
            MovedComponent{.component = parts[index], .isRelinked = index % 3 == 0});
    }

    Array<MovedComponent> starved(fixture.failing);
    CHECK(world.TakeMovedComponents(starved).Error() == ErrorCode::OutOfMemory);
    fixture.failing.DisableFailure();
    REQUIRE(moves.Take() == Count);
    for (uint32 index = 0; index < Count; ++index) {
        CHECK(moves.Has(parts[index]));
        for (const MovedComponent& moved : moves.list) {
            CHECK((moved.component != parts[index] ||
                   (moved.teleported == (index % 2 == 1) && moved.isRelinked == (index % 3 == 0) &&
                    moved.actor == actor)));
        }
    }

    CHECK(moves.Take() == 0);
    // 메모리가 돌아오면 목록이 다시 쓰인다.
    fixture.MoveTo(parts[3], Vec3d(1.0, 0.0, 0.0));
    CHECK(moves.Only(parts[3]));

    // 장부에 적힌 것도 끄면 지워진다. 뒤의 것일수록 목록에 자리가 없었다.
    fixture.failing.FailFromAttempt(1);
    for (const ObjectHandle part : parts) {
        world.MarkComponentMoved(part, true);
    }

    CHECK(fixture.failing.Attempts() != 0);
    fixture.failing.DisableFailure();
    for (uint32 index = 1; index < Count; ++index) {
        REQUIRE(world.TrackComponentTransform(parts[index], ComponentTransformTracking::None));
        REQUIRE(world.TrackComponentTransform(parts[index], ComponentTransformTracking::Own));
        CHECK(!world.TakeComponentTeleport(parts[index]));
    }

    CHECK(moves.Only(parts[0], true));
}

// 복제 표지는 시작한 Actor의, OnAwake가 끝난 component에서만 알린다. 그 앞의 것은 ComponentAdded가
// 알린다.
TEST(WorldComponentPlacement_ReplicationChangesAreAnnounced) {
    ComponentWorld fixture;
    REQUIRE(fixture.ready);
    World& world = *fixture.world;
    ComponentNotices notices;
    REQUIRE(world.AddActorObserver(&ComponentNotices::Hear, &notices));
    const ObjectHandle actor = fixture.Spawn();
    const ObjectHandle part = fixture.AddPart(actor, Vec3d());
    bool transforms = false;
    CHECK(fixture.On(
        part, [&](SceneComponent& scene) noexcept { transforms = scene.ReplicatesTransform(); }));
    CHECK(!fixture.IsReplicated(part) && transforms);
    // Starting 앞이다.
    REQUIRE(fixture.SetReplicated(part, true));
    CHECK(notices.Are(part, {}) && fixture.IsReplicated(part));
    REQUIRE(fixture.Frames(1));
    CHECK(notices.Are(part, {}));
    REQUIRE(fixture.SetReplicated(part, true));
    CHECK(notices.Are(part, {}));
    constexpr ActorNoticeKind Changed = ActorNoticeKind::ComponentReplicationChanged;
    REQUIRE(fixture.SetReplicated(part, false));
    CHECK(notices.Are(part, {Changed}) && !fixture.IsReplicated(part));
    REQUIRE(fixture.SetReplicateTransform(part, false));
    REQUIRE(fixture.SetReplicateTransform(part, false));
    CHECK(notices.Are(part, {Changed}));
    CHECK(fixture.Edit(part, "replicated", true) && fixture.Edit(part, "replicateTransform", true));
    CHECK(notices.Are(part, {Changed, Changed}) && fixture.IsReplicated(part));

    HookScene::record.replicateOnAwake = true;
    const ObjectHandle early = fixture.Add<HookScene>(actor);
    CHECK(notices.Are(early, {ActorNoticeKind::ComponentAdded}) && fixture.IsReplicated(early));
    HookScene::record.replicateOnAwake = false;
    HookScene::record.replicateOnEnable = true;
    const ObjectHandle late = fixture.Add<HookScene>(actor);
    CHECK(notices.Are(late, {Changed, ActorNoticeKind::ComponentAdded}));

    // 끝내기 전에 정한 것도 ComponentAdded가 알린다.
    auto deferred = world.AddComponentDeferred<SceneComponent>(actor);
    REQUIRE(deferred && fixture.SetReplicated(deferred.Value(), true));
    CHECK(notices.Are(deferred.Value(), {}));
    REQUIRE(world.FinishAddingComponent(deferred.Value()));
    CHECK(notices.Are(deferred.Value(), {ActorNoticeKind::ComponentAdded}));

    const ObjectHandle defaulted = fixture.Add<DefaultReplicatedScene>(actor);
    CHECK(fixture.On(defaulted, [](SceneComponent& scene) noexcept {
        CHECK(scene.IsReplicated() && !scene.ReplicatesTransform());
    }));
    REQUIRE(world.RemoveActorObserver(&ComponentNotices::Hear, &notices));
}

// 서버에서 받은 것과 없어지는 것의 표지는 바꾸지 못한다. World 밖에서는 된다.
TEST(WorldComponentPlacement_ReplicationChangesAreRefused) {
    WarningLog log("can only be changed on the server");
    ComponentWorld fixture;
    REQUIRE(fixture.ready);
    World& world = *fixture.world;
    const ObjectHandle received = fixture.AddPart(fixture.Spawn(true), Vec3d());
    CHECK(fixture.SetReplicated(received, true).Error() == ErrorCode::InvalidArgument);
    CHECK(fixture.SetReplicateTransform(received, false).Error() == ErrorCode::InvalidArgument);
    CHECK(log.Count() == 1);
    CHECK(fixture.On(received, [](SceneComponent& scene) noexcept {
        CHECK(!scene.IsReplicated() && scene.ReplicatesTransform());
    }));

    const ObjectHandle actor = fixture.Spawn();
    const ObjectHandle part = fixture.AddPart(actor, Vec3d());
    const ObjectHandle orphan = fixture.AddPart(actor, Vec3d());
    REQUIRE(world.DestroyComponent(part));
    REQUIRE(fixture.SetReplicated(orphan, true));
    REQUIRE(world.DestroyActor(actor));
    for (const ObjectHandle gone : {part, orphan}) {
        CHECK(fixture.SetReplicated(gone, gone == part).Error() == ErrorCode::Destroyed);
        CHECK(fixture.SetReplicateTransform(gone, false).Error() == ErrorCode::Destroyed);
        CHECK(fixture.On(gone, [&](SceneComponent& scene) noexcept {
            CHECK(scene.IsReplicated() == (gone == orphan) && scene.ReplicatesTransform());
        }));
    }

    ObjectRegistry objects(fixture.system, fixture.types, ContextId{0x4f55545349444501ull, 1});
    auto made =
        objects.NewObject<SceneComponent>(objects.OwnerAccess(), ObjectTypeIdOf<SceneComponent>());
    REQUIRE(made);
    auto borrow = objects.Resolve<SceneComponent>(objects.OwnerAccess(), made.Value().Handle());
    REQUIRE(borrow);
    auto value = borrow.Value().Get();
    REQUIRE(value);
    SceneComponent& loose = *value.Value();
    CHECK(loose.SetReplicated(true) && loose.SetReplicateTransform(false));
    CHECK(loose.IsReplicated() && !loose.ReplicatesTransform());
    loose.SetVisibility(false);
    CHECK(!loose.IsVisible());
}

// 서버가 옮기는 까닭 둘은 따로 켜지고 꺼진다.
TEST(WorldComponentPlacement_ServerReasonsAreSeparate) {
    ComponentWorld fixture;
    REQUIRE(fixture.ready);
    World& world = *fixture.world;
    const ObjectHandle local = fixture.AddPart(fixture.Spawn(), Vec3d());
    const ObjectHandle actor = fixture.Spawn(true);
    const ObjectHandle root = fixture.Root(actor);
    const ObjectHandle part = fixture.AddPart(actor, Vec3d(1.0, 0.0, 0.0));
    const ObjectHandle plain = fixture.Add<ReplicatedComponent>(actor);
    CHECK(world.SetComponentMovedByServer(ObjectHandle{}, true).Error() == ErrorCode::StaleHandle);
    CHECK(world.SetComponentMovedByServer(local, true).Error() == ErrorCode::InvalidArgument);
    CHECK(world.SetComponentMovedByServer(plain, true).Error() == ErrorCode::TypeMismatch);
    CHECK(world.SetComponentMovedByServer(local, false));
    const auto rootHeld = [&](ObjectHandle scene) noexcept {
        bool held = false;
        CHECK(fixture.On(
            scene, [&](SceneComponent& value) noexcept { held = value.IsRootMovedByServer(); }));
        return held;
    };

    // 배치를 받는 component는 루트의 까닭과 상관없다.
    REQUIRE(world.SetComponentMovedByServer(part, true));
    CHECK(fixture.Held(part) && !rootHeld(part) && !fixture.Held(root));
    CHECK(!world.IsActorMovedByServer(actor));
    REQUIRE(world.SetActorMovedByServer(actor, true));
    CHECK(fixture.Held(root) && rootHeld(root));
    // 루트가 돼도, 루트에서 물러나도 자기 까닭은 남는다.
    fixture.SetRoot(actor, part);
    CHECK(rootHeld(part) && fixture.Held(part) && !fixture.Held(root));
    fixture.SetRoot(actor, root);
    CHECK(!rootHeld(part) && fixture.Held(part) && rootHeld(root));
    // 둘 다일 때 하나만 끄면 남는다.
    REQUIRE(world.SetComponentMovedByServer(root, true));
    REQUIRE(world.SetActorMovedByServer(actor, false));
    CHECK(fixture.Held(root) && !rootHeld(root));
    REQUIRE(world.SetActorMovedByServer(actor, true));
    REQUIRE(world.SetComponentMovedByServer(root, false));
    CHECK(fixture.Held(root) && rootHeld(root));

    // 놓으면 모두 풀리고 다시 켜지 못한다.
    REQUIRE(world.SetComponentMovedByServer(root, true));
    REQUIRE(world.ReleaseReceivedActor(actor));
    CHECK(!fixture.Held(root) && !fixture.Held(part));
    CHECK(world.SetComponentMovedByServer(part, true).Error() == ErrorCode::InvalidArgument);
    CHECK(world.SetComponentMovedByServer(part, false));
}

// 놓을 때의 통지에서 component를 더하고 없애도 남은 것이 모두 풀린다.
TEST(WorldComponentPlacement_ReleaseSurvivesListChanges) {
    enum class Reaction : uint8 {
        Add,
        Destroy,
        DestroyActor
    };
    for (const Reaction reaction : {Reaction::Add, Reaction::Destroy, Reaction::DestroyActor}) {
        ComponentWorld fixture;
        REQUIRE(fixture.ready);
        World& world = *fixture.world;
        constexpr uint32 Count = 4;
        const ObjectHandle actor = fixture.Begin(true);
        // 시작하지 않은 것도 목록에 있다.
        auto pending = world.AddComponentDeferred<SceneComponent>(actor);
        REQUIRE(pending && world.HoldComponentStart(pending.Value()));
        ObjectHandle parts[Count];
        for (ObjectHandle& part : parts) {
            part = fixture.AddPart<BoxComponent>(actor, Vec3d());
            CHECK(world.With<BoxComponent>(
                part, [](BoxComponent& box) noexcept { box.SetSimulatePhysics(true); }));
            REQUIRE(world.SetComponentMovedByServer(part, true));
        }

        REQUIRE(world.FinishSpawning(actor));
        uint32 reactions = 0;
        const auto react = [&]() noexcept {
            ++reactions;
            if (reaction == Reaction::Add) {
                (void)fixture.Add<SceneComponent>(actor);
            } else if (reactions == 1) {
                CHECK((reaction == Reaction::Destroy ? world.DestroyComponent(pending.Value())
                                                     : world.DestroyActor(actor)));
            }

            // 놓은 뒤에는 다시 받을 수 없다.
            CHECK(!world.SetComponentMovedByServer(parts[0], true));
        };
        for (const ObjectHandle part : parts) {
            // 받는 동안에는 시뮬레이션을 켜 두었어도 떼이지 않는다.
            CHECK(fixture.ParentOf(part) == fixture.Root(actor));
            CHECK(fixture.On(part, [&react](SceneComponent& value) noexcept {
                CHECK(value.transformUpdated.TryAddLambda(
                    [&react](WeakObjectRef<SceneComponent>) noexcept { react(); }));
            }));
        }

        REQUIRE(world.ReleaseReceivedActor(actor));
        CHECK(reactions == Count);
        for (const ObjectHandle part : parts) {
            CHECK(!fixture.Held(part) && fixture.ParentOf(part).IsNull());
        }

        REQUIRE(fixture.Frames(2));
        CHECK(world.HasActor(actor) == (reaction != Reaction::DestroyActor));
    }
}

// 배치를 받는 component를 옮기던 이동 component는 이쪽에서 멈추고, 풀면 다시 돈다. 배치는 받은
// 대로다.
TEST(WorldComponentPlacement_MovementWaitsForTheServer) {
    ComponentWorld fixture;
    REQUIRE(fixture.ready);
    World& world = *fixture.world;
    const ObjectHandle actor = fixture.Begin(true);
    const ObjectHandle blades = fixture.AddPart(actor, Vec3d(3.0, 0.0, 0.0));
    const ObjectHandle spin = fixture.Add<RotatingMovementComponent>(actor);
    CHECK(world.With<RotatingMovementComponent>(
        spin, [&](RotatingMovementComponent& movement) noexcept {
            CHECK(movement.SetRotationRate(Rotator<double>(0.0, 90.0, 0.0)));
            CHECK(movement.SetUpdatedComponent(blades));
        }));
    REQUIRE(world.SetComponentMovedByServer(blades, true));
    REQUIRE(world.FinishSpawning(actor));
    const auto forward = [&]() noexcept {
        Vec3d axis;
        CHECK(fixture.On(blades, [&](SceneComponent& value) noexcept {
            axis = value.WorldQuaternion().RotateVector(Vec3d(1.0, 0.0, 0.0));
        }));
        return axis;
    };
    REQUIRE(fixture.Frames(5));
    CHECK(NearVector(forward(), Vec3d(1.0, 0.0, 0.0)));
    const Transform turned(Rotator<double>(0.0, 90.0, 0.0).ToQuaternion(), Vec3d(4.0, 0.0, 0.0),
                           Vec3d::One());
    REQUIRE(fixture.Apply(blades, {.parent = fixture.Root(actor), .transform = turned}));
    REQUIRE(fixture.Frames(5));
    CHECK(NearVector(forward(), Vec3d(0.0, 1.0, 0.0)));
    CHECK(NearVector(fixture.LocationOf(blades), Vec3d(4.0, 0.0, 0.0)));
    REQUIRE(world.SetComponentMovedByServer(blades, false));
    REQUIRE(fixture.Frames(5));
    CHECK(forward().x < -0.1);
    CHECK(NearVector(fixture.LocationOf(blades), Vec3d(4.0, 0.0, 0.0)));
}

// 배치를 받는 component를 이쪽 코드가 옮기면 component를 말하는 경고가 타입마다 한 번 난다. 받은
// 배치와 부모의 이동은 세지 않는다.
TEST(WorldComponentPlacement_LocalMovesNameTheComponent) {
    WarningLog log("Turn off replicateTransform of the component");
    ComponentWorld fixture;
    REQUIRE(fixture.ready);
    World& world = *fixture.world;
    const ObjectHandle actor = fixture.Spawn(true);
    const ObjectHandle first = fixture.AddPart(actor, Vec3d());
    const ObjectHandle second = fixture.AddPart(actor, Vec3d());
    const ObjectHandle box = fixture.AddPart<BoxComponent>(actor, Vec3d());
    for (const ObjectHandle part : {first, second, box}) {
        REQUIRE(world.SetComponentMovedByServer(part, true));
    }

    REQUIRE(fixture.Apply(first, {.parent = fixture.Root(actor), .transform = At(5.0, 0.0, 0.0)}));
    fixture.MoveTo(fixture.Root(actor), Vec3d(1.0, 0.0, 0.0));
    CHECK(log.Count() == 0);
    fixture.MoveTo(first, Vec3d(6.0, 0.0, 0.0));
    fixture.MoveTo(first, Vec3d(7.0, 0.0, 0.0));
    fixture.MoveTo(second, Vec3d(7.0, 0.0, 0.0));
    fixture.MoveTo(box, Vec3d(7.0, 0.0, 0.0));
    // 막지는 않는다. 다음에 받을 때 맞춰진다.
    CHECK(NearVector(fixture.LocationOf(first), Vec3d(8.0, 0.0, 0.0)));
#if ROCKS_BUILD_RELEASE
    constexpr uint32 Expected = 0;
#else
    constexpr uint32 Expected = 2;
#endif
    CHECK(log.Count() == Expected);
}

// 배치를 받는 component가 엔진 때문에 부모를 잃거나 다시 붙으면 그 Actor를 다시 놓게 한다. 이쪽
// 코드가 옮긴 것으로 세지 않는다.
TEST(WorldComponentPlacement_EngineRepairsAskForThePlacement) {
    WarningLog log("was moved locally");
    ComponentWorld fixture;
    REQUIRE(fixture.ready);
    World& world = *fixture.world;
    const ObjectHandle actor = fixture.Spawn(true);
    const ObjectHandle carrier = fixture.Spawn();
    const ObjectHandle part = fixture.AddPart(actor, Vec3d());
    const ObjectHandle free = fixture.AddPart(actor, Vec3d());
    REQUIRE(world.SetComponentMovedByServer(part, true));
    fixture.Attach(free, fixture.Root(carrier));
    REQUIRE(fixture.Apply(part, {.parent = fixture.Root(carrier), .transform = At(5.0, 0.0, 0.0)}));
    Array<ObjectHandle> rerooted(fixture.system);
    REQUIRE(world.TakeRerootedActors(rerooted));
    const auto restore = [&](ObjectHandle scene) noexcept {
        CHECK(fixture.On(scene, [&](SceneComponent& value) noexcept {
            CHECK(value.RestoreAttachment(fixture.Root(carrier), {}, At(1.0, 0.0, 0.0), 0));
        }));
        CHECK(world.TakeRerootedActors(rerooted));
        return rerooted.Size() == 1 && rerooted[0] == actor;
    };
    CHECK(restore(part) && !restore(free));
    REQUIRE(world.DestroyActor(carrier) && fixture.Frames(1));
    CHECK(fixture.ParentOf(part).IsNull() && fixture.ParentOf(free).IsNull());
    REQUIRE(world.TakeRerootedActors(rerooted));
    CHECK(rerooted.Size() == 1 && rerooted[0] == actor);
    CHECK(log.Count() == 0);
}

// 받은 표시는 받은 Actor의 것에만 켠다. 끄기는 언제나 된다.
TEST(WorldComponentPlacement_ReceivedMarkBelongsToReceivedActors) {
    ComponentWorld fixture;
    REQUIRE(fixture.ready);
    World& world = *fixture.world;
    const ObjectHandle local = fixture.AddPart(fixture.Spawn(), Vec3d());
    const ObjectHandle part = fixture.AddPart(fixture.Spawn(true), Vec3d());
    CHECK(world.SetComponentReceived(ObjectHandle{}, true).Error() == ErrorCode::StaleHandle);
    CHECK(world.SetComponentReceived(local, true).Error() == ErrorCode::InvalidArgument);
    CHECK(world.SetComponentReceived(local, false));
    CHECK(!world.IsComponentReceived(part) && !world.IsComponentReceived(ObjectHandle{}));
    REQUIRE(world.SetComponentReceived(part, true));
    CHECK(world.IsComponentReceived(part) && !world.IsComponentReceived(local));
    REQUIRE(world.SetComponentReceived(part, false));
    CHECK(!world.IsComponentReceived(part));
}

// 미룬 component는 소유 Actor를 끝내도 시작하지 않는다. 끝내면 그때의 자리에서 시작한다.
TEST(WorldComponentPlacement_HeldStartsWait) {
    ComponentWorld fixture;
    REQUIRE(fixture.ready);
    World& world = *fixture.world;
    ComponentNotices notices;
    REQUIRE(world.AddActorObserver(&ComponentNotices::Hear, &notices));
    const ObjectHandle actor = fixture.Begin(false);
    auto held = world.AddComponentDeferred<HookScene>(actor);
    REQUIRE(held);
    REQUIRE(world.HoldComponentStart(held.Value()));
    REQUIRE(world.HoldComponentStart(held.Value()));
    // 뒤에 있는 component는 그대로 시작한다.
    const ObjectHandle after = fixture.AddPart(actor, Vec3d());
    REQUIRE(world.FinishSpawning(actor));
    REQUIRE(fixture.Frames(2));
    const HookRecord& record = HookScene::record;
    CHECK(record.registered + record.awake + record.enabled + record.started == 0);
    CHECK(fixture.StateOf(held.Value()) == ComponentState::Constructed);
    CHECK(fixture.StateOf(after) == ComponentState::Playing);
    CHECK(notices.Are({}, {}));
    // 미루는 동안에도 값은 쓸 수 있다.
    fixture.MoveTo(held.Value(), Vec3d(7.0, 0.0, 0.0));
    REQUIRE(world.FinishAddingComponent(held.Value()));
    CHECK(record.registered == 1 && record.awake == 1 && record.enabled == 1);
    CHECK(NearVector(record.atRegister, Vec3d(7.0, 0.0, 0.0)));
    CHECK(notices.Are(held.Value(), {ActorNoticeKind::ComponentAdded}));
    REQUIRE(fixture.Frames(1));
    CHECK(record.started == 1 && fixture.StateOf(held.Value()) == ComponentState::Playing);
    CHECK(world.HoldComponentStart(held.Value()).Error() == ErrorCode::InvalidArgument);
    CHECK(world.HoldComponentStart(ObjectHandle{}).Error() == ErrorCode::StaleHandle);
    REQUIRE(world.RemoveActorObserver(&ComponentNotices::Hear, &notices));
}

// 미룬 이동 component는 돌지 않는다. 끝낸 다음부터 돈다.
TEST(WorldComponentPlacement_HeldComponentsDoNotTick) {
    ComponentWorld fixture;
    REQUIRE(fixture.ready);
    World& world = *fixture.world;
    const ObjectHandle actor = fixture.Begin(false);
    auto spin = world.AddComponentDeferred<RotatingMovementComponent>(actor);
    REQUIRE(spin);
    CHECK(world.With<RotatingMovementComponent>(
        spin.Value(), [&](RotatingMovementComponent& movement) noexcept {
            CHECK(movement.SetRotationRate(Rotator<double>(0.0, 90.0, 0.0)));
            CHECK(movement.SetUpdatedComponent(fixture.Root(actor)));
        }));
    REQUIRE(world.HoldComponentStart(spin.Value()));
    REQUIRE(world.FinishSpawning(actor));
    const auto turned = [&]() noexcept {
        double sine = 0.0;
        CHECK(fixture.On(fixture.Root(actor), [&](SceneComponent& value) noexcept {
            sine = value.WorldQuaternion().RotateVector(Vec3d(1.0, 0.0, 0.0)).y;
        }));
        return fabs(sine) > Tolerance;
    };
    REQUIRE(fixture.Frames(5));
    CHECK(!turned());
    REQUIRE(world.FinishAddingComponent(spin.Value()));
    REQUIRE(fixture.Frames(5));
    CHECK(turned());
}

// 소유 Actor보다 먼저 풀면 함께 시작한다. 미룬 채 없애면 시작하지 않고 사라진다.
TEST(WorldComponentPlacement_HeldStartsEndCleanly) {
    enum class End : uint8 {
        Finish,
        DestroyComponent,
        DestroyActor,
        Shutdown
    };
    for (const End end : {End::Finish, End::DestroyComponent, End::DestroyActor, End::Shutdown}) {
        ComponentWorld fixture;
        REQUIRE(fixture.ready);
        World& world = *fixture.world;
        const ObjectHandle actor = fixture.Begin(false);
        auto held = world.AddComponentDeferred<HookScene>(actor);
        REQUIRE(held && world.HoldComponentStart(held.Value()));
        const HookRecord& record = HookScene::record;
        if (end == End::Finish) {
            REQUIRE(world.FinishAddingComponent(held.Value()));
            CHECK(record.registered == 0);
        }

        REQUIRE(world.FinishSpawning(actor));
        REQUIRE(fixture.Frames(1));
        switch (end) {
        case End::Finish:
            CHECK(record.registered == 1 && record.awake == 1 && record.started == 1);
            continue;
        case End::DestroyComponent:
            REQUIRE(world.DestroyComponent(held.Value()));
            CHECK(world.HoldComponentStart(held.Value()).Error() == ErrorCode::Destroyed);
            CHECK(!world.FinishAddingComponent(held.Value()));
            break;
        case End::DestroyActor:
            REQUIRE(world.DestroyActor(actor));
            break;
        case End::Shutdown:
            break;
        }

        if (end == End::Shutdown) {
            REQUIRE(world.Shutdown());
        } else {
            REQUIRE(fixture.Frames(2));
            CHECK(!world.GetComponentState(held.Value()));
            CHECK(world.HasActor(actor) == (end == End::DestroyComponent));
        }

        CHECK(record.registered + record.awake + record.started + record.destroyed == 0);
    }
}

// 등록까지만 하는 편집 World도 미룬다.
TEST(WorldComponentPlacement_EditorWorldsHoldRegistration) {
    ComponentWorld fixture(WorldKind::Editor);
    REQUIRE(fixture.ready);
    World& world = *fixture.world;
    const ObjectHandle actor = fixture.Begin(false);
    auto held = world.AddComponentDeferred<HookScene>(actor);
    REQUIRE(held && world.HoldComponentStart(held.Value()));
    REQUIRE(world.FinishSpawning(actor));
    CHECK(HookScene::record.registered == 0);
    REQUIRE(world.FinishAddingComponent(held.Value()));
    CHECK(HookScene::record.registered == 1 && HookScene::record.awake == 0);
    CHECK(world.HoldComponentStart(held.Value()).Error() == ErrorCode::InvalidArgument);
}

} // namespace rocks::test::world_component_placement_tests_file
