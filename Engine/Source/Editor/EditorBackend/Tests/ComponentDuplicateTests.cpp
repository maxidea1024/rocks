#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorBackend/RegistryEditing.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <EditorBackend/WorldEditing/ComponentActions.h>
#include <EditorBackend/WorldEditing/ComponentDuplicate.h>
#include <Object/EventOps.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/ActorDuplicateContext.h>
#include <World/ChildActorComponent.generated.h>
#include <World/ChildActorComponent.h>
#include <World/Component.generated.h>
#include <World/LightBake/LightBakePortalComponent.generated.h>
#include <World/Primitives/TriggerBox.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>
#include <WorldTestFixtures/EditorOnlyFixture.generated.h>
#include <WorldTestFixtures/NativeEditDataFixture.generated.h>
#include <WorldTestFixtures/PrefabFixture.generated.h>
#include <WorldTestFixtures/SkipFixture.generated.h>
#include <WorldTestFixtures/SubobjectFixture.generated.h>
#include <WorldTestFixtures/TransientSceneFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// 컴포넌트 복제 시험이다(Docs/Design/RocksStrata/62-ComponentDuplicate.ko.md 62.8절): 값, 하위
// 객체, 참조, 이벤트, 부착, 이름, 차례, 거부, undo와 redo, 실패.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace component_duplicate_tests_file {

using editor::CheckComponentDuplicate;
using editor::ComponentActions;
using editor::ComponentDuplicateRefusal;
using editor::DuplicateComponentsRecorded;
using editor::RegistryEditing;
using editor::TransactionHistory;
using editor::TransactionScope;
using world_fixture::NativeInnerComponent;
using world_fixture::NativePayloadComponent;
using world_fixture::NativePayloadObject;
using world_fixture::PrefabEventComponent;
using world_fixture::ReferenceProbeComponent;
using world_fixture::SubobjectActor;
using world_fixture::SubobjectSceneComponent;
using world_fixture::SubobjectUniqueComponent;
using world_fixture::TransientSceneComponent;

namespace {

constexpr double PlaceTolerance = 1.0e-6;

class HostActor final : public Actor {
    ROCKS_NATIVE_TYPE(HostActor, Actor, 0x3c1f8a5d27e6b094ull, 0xa94d7e02c5b81f63ull)

public:
    explicit HostActor(Allocator& allocator) noexcept : Actor(allocator) {
    }
};

// 자기 타입을 막는 component다(하나만 둘 수 있다).
class LonelyComponent final : public Component {
    ROCKS_NATIVE_TYPE(LonelyComponent, Component, 0x62e9d04b8f13c7a5ull, 0x91b6f3e87d2a504cull)

public:
    explicit LonelyComponent(Allocator& allocator) noexcept : Component(allocator) {
    }

    ComponentTypeRules TypeRules() const noexcept override {
        static const TypeId blocked[] = {ObjectTypeIdOf<LonelyComponent>()};
        ComponentTypeRules rules;
        rules.excluded = blocked;
        return rules;
    }
};

// 복제 hook과 등록 hook이 본 것이다.
struct HookWatch {
    // 0이 아니면 그 차례의 hook이 실패한다(1부터).
    uint32 failDuplicatedAt = 0;
    uint32 failRegisterAt = 0;
    uint32 duplicated = 0;
    uint32 registered = 0;
    // 복제 hook이 등록 뒤에 불렸거나 주인을 사본으로 봤으면 참이다.
    bool wrongDuplicated = false;
    // 등록할 때 부모가 등록돼 있지 않았으면 참이다.
    bool parentMissing = false;
    Guid fresh{};
};

HookWatch g_hookWatch;

class WatchedPart final : public SceneComponent {
    ROCKS_NATIVE_TYPE(WatchedPart, SceneComponent, 0xb7250fc94ae8613dull, 0xc80e5a9361d7f42bull)

public:
    explicit WatchedPart(Allocator& allocator) noexcept : SceneComponent(allocator) {
    }

    Result<void> OnDuplicated(ActorDuplicateContext& context) noexcept override {
        ++g_hookWatch.duplicated;
        if (g_hookWatch.failDuplicatedAt == g_hookWatch.duplicated) {
            return Result<void>::Failure(ErrorCode::DependencyFailed);
        }

        g_hookWatch.wrongDuplicated =
            g_hookWatch.wrongDuplicated || IsRegistered() || !context.SourceOf(GetOwner()).IsNull();
        auto fresh = context.FreshGuid(GetOwner(), Guid{0xAB, 1});
        if (!fresh) {
            return Result<void>::Failure(fresh.Error());
        }

        g_hookWatch.fresh = fresh.Value();
        return SceneComponent::OnDuplicated(context);
    }

    Result<void> OnRegister() noexcept override {
        ++g_hookWatch.registered;
        if (g_hookWatch.failRegisterAt == g_hookWatch.registered) {
            return Result<void>::Failure(ErrorCode::DependencyFailed);
        }

        if (!Parent().IsNull()) {
            auto registered = GetWorld().With<Component>(
                Parent(), [](Component& value) noexcept { return value.IsRegistered(); });
            g_hookWatch.parentMissing =
                g_hookWatch.parentMissing || !registered || !registered.Value();
        }

        return SceneComponent::OnRegister();
    }
};

template <class T>
ErrorCode ErrorOf(const Result<T>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
}

// 편집 World 하나와 그 Registry의 편집 기반이다. 편집 기반은 실패를 넣을 수 있는 allocator를 쓴다.
struct Fixture {
    Fixture() noexcept : failing(allocator), types(allocator), modules(types, allocator) {
        g_hookWatch = {};
        registered = RegisterWorldTypes(modules).IsOk() &&
                     generated::WorldTestFixtures::RegisterModuleTypes(modules).IsOk();
        Register<HostActor>();
        Register<LonelyComponent>();
        Register<WatchedPart>();
        WorldDesc desc;
        desc.name = "ComponentDuplicate";
        desc.context = {0x44555043ull, 2u};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        desc.kind = WorldKind::Editor;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (!created) {
            return;
        }

        world = Move(created.Value());
        auto made = UniquePtr<RegistryEditing>::TryMake(allocator, failing, world->Objects(),
                                                        world->Access());
        if (made) {
            editing = Move(made.Value());
        }
    }

    ~Fixture() {
        failing.DisableFailure();
        editing.Reset();
        world.Reset();
        while (tokenCount > 0) {
            CHECK(types.Unregister(tokens[--tokenCount]).IsOk());
        }

        CHECK(modules.Unregister().IsOk());
    }

    template <class T>
    void Register() noexcept {
        auto token = RegisterNativeClass<T>(types);
        registered = registered && token.IsOk();
        if (token) {
            tokens[tokenCount++] = token.Value();
        }
    }

    // World와 편집을 시작하고 루트가 있는 Actor 하나(host·root)를 둔다.
    bool Start() noexcept {
        if (!registered || !world || !editing || !world->Initialize() || !editing->Start()) {
            return false;
        }

        auto actor = world->SpawnActor<HostActor>();
        if (!actor) {
            return false;
        }

        host = actor.Value();
        root = AddScene({}, Vec3d(100.0, 0.0, 0.0));
        return !root.IsNull() &&
               world
                   ->With<Actor>(
                       host, [&](Actor& value) noexcept { return value.SetRootComponent(root); })
                   .IsOk();
    }

    TransactionHistory& History() noexcept {
        return editing->History();
    }

    bool IsAlive(ObjectHandle handle) noexcept {
        auto state = world->Objects().InspectLifecycle(world->Access(), handle);
        return state && state.Value() == ObjectLifecycle::Alive;
    }

    template <class T>
    ObjectHandle Add() noexcept {
        auto made = world->AddComponent<T>(host);
        return made ? made.Value() : ObjectHandle{};
    }

    // parent의 socket에 붙고 상대 자리가 location인 scene component다. parent가 null이면 붙이지
    // 않는다.
    template <class T = SceneComponent>
    ObjectHandle AddScene(ObjectHandle parent, const Vec3d& location,
                          StringView socket = {}) noexcept {
        const ObjectHandle made = Add<T>();
        if (made.IsNull()) {
            return {};
        }

        auto placed = world->With<SceneComponent>(made, [&](SceneComponent& value) noexcept {
            if (auto detached = value.Detach(AttachmentRule::KeepRelative); !detached) {
                return detached;
            }

            if (auto moved = value.SetRelativeLocation(location); !moved) {
                return moved;
            }

            return parent.IsNull()
                       ? Result<void>::Success()
                       : value.AttachTo(parent, AttachmentRules::KeepRelativeTransform(), socket);
        });
        return placed ? made : ObjectHandle{};
    }

    bool Name(ObjectHandle component, StringView label) noexcept {
        return world
            ->With<Component>(component,
                              [&](Component& value) noexcept { return value.SetLabel(label); })
            .IsOk();
    }

    bool NameIs(ObjectHandle component, StringView name) noexcept {
        String shown(allocator);
        return ComponentActions::NameOf(*world, component, shown) && shown.View() == name;
    }

    // Registry의 객체 이름이다.
    String ObjectName(ObjectHandle object) noexcept {
        String name(allocator);
        CHECK(world->Objects().GetName(world->Access(), object, name));
        return name;
    }

    Array<ObjectHandle> Components() noexcept {
        Array<ObjectHandle> components(allocator);
        CHECK(world->With<Actor>(
            host, [&](Actor& value) noexcept { return components.TryAppend(value.Components()); }));
        return components;
    }

    ObjectHandle ParentOf(ObjectHandle scene) noexcept {
        auto parent = world->With<SceneComponent>(
            scene, [](SceneComponent& value) noexcept { return value.Parent(); });
        return parent ? parent.Value() : ObjectHandle{};
    }

    // parent의 자식 목록이 expected인지다.
    bool ChildrenAre(ObjectHandle parent, std::initializer_list<ObjectHandle> expected) noexcept {
        auto same = world->With<SceneComponent>(parent, [&](SceneComponent& value) noexcept {
            const Span<const ObjectHandle> children = value.Children();
            if (children.Size() != expected.size()) {
                return false;
            }

            usize at = 0;
            for (const ObjectHandle child : expected) {
                if (!(children[at++] == child)) {
                    return false;
                }
            }

            return true;
        });
        return same && same.Value();
    }

    bool SocketIs(ObjectHandle scene, StringView socket) noexcept {
        auto same = world->With<SceneComponent>(scene, [&](SceneComponent& value) noexcept {
            return value.AttachSocketName() == socket;
        });
        return same && same.Value();
    }

    // scene의 상대 자리가 location인지다.
    bool IsPlaced(ObjectHandle scene, const Vec3d& location) noexcept {
        auto same = world->With<SceneComponent>(scene, [&](SceneComponent& value) noexcept {
            return (value.RelativeTransform().translation - location).Length() <= PlaceTolerance;
        });
        return same && same.Value();
    }

    // probe의 강한 참조와 weak 참조를 기록 없이 둔다.
    bool Point(ObjectHandle probe, ObjectHandle strong, ObjectHandle weak = {}) noexcept {
        return world
            ->With<ReferenceProbeComponent>(
                probe,
                [&](ReferenceProbeComponent& value) noexcept {
                    if (auto set = world->Objects().SetReference(world->Access(), probe,
                                                                 value.strong, strong);
                        !set) {
                        return set;
                    }

                    value.weak = WeakObjectRef<Object>(weak);
                    return Result<void>::Success();
                })
            .IsOk();
    }

    ObjectHandle StrongOf(ObjectHandle probe) noexcept {
        auto target = world->With<ReferenceProbeComponent>(
            probe, [](ReferenceProbeComponent& value) noexcept { return value.strong.Handle(); });
        return target ? target.Value() : ObjectHandle{};
    }

    ObjectHandle WeakOf(ObjectHandle probe) noexcept {
        auto target = world->With<ReferenceProbeComponent>(
            probe, [](ReferenceProbeComponent& value) noexcept { return value.weak.Handle(); });
        return target ? target.Value() : ObjectHandle{};
    }

    // Transaction 하나 안에서 복제한다.
    template <usize Count>
    Result<void> Duplicate(const ObjectHandle (&sources)[Count],
                           ObjectHandle (&copies)[Count]) noexcept {
        TransactionScope scope(History(), "Duplicate Component");
        return DuplicateComponentsRecorded(History(), *world, sources, copies);
    }

    // 하나를 복제한 사본이다. 실패하면 null이다.
    ObjectHandle DuplicateOne(ObjectHandle source) noexcept {
        const ObjectHandle sources[] = {source};
        ObjectHandle copies[1];
        CHECK(Duplicate(sources, copies));
        return copies[0];
    }

    ComponentDuplicateRefusal RefusalOf(ObjectHandle component) noexcept {
        auto refusal = CheckComponentDuplicate(*world, component);
        CHECK(refusal);
        return refusal ? refusal.Value() : ComponentDuplicateRefusal::None;
    }

    SystemAllocator allocator;
    test::NFailAllocator failing;
    TypeRegistry types;
    ModuleRegistration modules;
    TypeRegistrationToken tokens[4] = {};
    usize tokenCount = 0;
    bool registered = false;
    UniquePtr<World> world;
    UniquePtr<RegistryEditing> editing;
    ObjectHandle host{};
    ObjectHandle root{};
};

// PrefabEventComponent::Add를 publisher의 이벤트에 잇는다.
bool BindAdd(Fixture& fixture, ObjectHandle publisher, ObjectHandle target) noexcept {
    auto function = fixture.types.FindFunctionByName(ObjectTypeIdOf<PrefabEventComponent>(), "Add");
    if (!function) {
        return false;
    }

    const Guid id = function.Value().Schema().id;
    World& world = *fixture.world;
    auto bound =
        world.With<PrefabEventComponent>(publisher, [&](PrefabEventComponent& value) noexcept {
            return value.fired.TryBind(world.Objects(), world.Access(), target, id).IsOk();
        });
    return bound && bound.Value();
}

// publisher의 이벤트를 부르고 target이 받은 합을 돌려준다.
int32 FireInto(Fixture& fixture, ObjectHandle publisher, ObjectHandle target) noexcept {
    World& world = *fixture.world;
    (void)world.With<PrefabEventComponent>(
        target, [](PrefabEventComponent& value) noexcept { value.total = 0; });
    (void)world.With<PrefabEventComponent>(publisher, [&](PrefabEventComponent& value) noexcept {
        value.fired.Broadcast({world.Objects(), world.Access(), publisher}, 5);
    });
    auto total = world.With<PrefabEventComponent>(
        target, [](PrefabEventComponent& value) noexcept { return value.total; });
    return total ? total.Value() : -1;
}

// 편집 기반이 남긴 Warning과 Error를 센다.
class EditorWarningSink final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.category == "EditorBackend" &&
            (event.level == LogLevel::Warning || event.level == LogLevel::Error)) {
            ++count;
        }

        return Result<void>::Success();
    }

    uint32 count = 0;
};

// 로그를 부른 자리에서 바로 세는 LogSystem이다(시험 하나 동안 설치).
struct WarningCounter {
    WarningCounter() noexcept : logs(allocator, MakeConfig()) {
    }

    static LogSystemConfig MakeConfig() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Trace;
        return config;
    }

    bool Start() noexcept {
        return logs.AddSink(sink).IsOk() && logs.Start().IsOk();
    }

    uint32 Count() noexcept {
        CHECK(logs.Flush());
        return sink.count;
    }

    SystemAllocator allocator;
    EditorWarningSink sink;
    LogSystem logs;
};

bool SameList(Span<const ObjectHandle> left, Span<const ObjectHandle> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (!(left[index] == right[index])) {
            return false;
        }
    }

    return true;
}

} // namespace

// 값과 편집 데이터가 같고, 객체 이름과 보이는 이름은 새것이다. Actor의 목록 끝에 등록돼 있다.
TEST(ComponentDuplicate_CopiesValues) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    const ObjectHandle source = fixture.Add<NativePayloadComponent>();
    REQUIRE(fixture.Name(source, "Payload"));
    REQUIRE(world.With<NativePayloadComponent>(source, [](NativePayloadComponent& value) noexcept {
        value.level = 7;
        const uint8 bytes[] = {4, 5, 6};
        return value.payload.TryAppend(Span<const uint8>(bytes, 3));
    }));
    const ObjectHandle copy = fixture.DuplicateOne(source);
    REQUIRE(fixture.IsAlive(copy));
    CHECK(!(copy == source));
    CHECK(world.GetOwningActor(copy) == fixture.host);
    CHECK(fixture.NameIs(copy, "Payload1"));
    CHECK(fixture.NameIs(source, "Payload"));
    CHECK(!(fixture.ObjectName(copy).View() == fixture.ObjectName(source).View()));
    const Array<ObjectHandle> components = fixture.Components();
    CHECK(components.Size() == 3 && components[2] == copy);
    REQUIRE(world.With<NativePayloadComponent>(copy, [](NativePayloadComponent& value) noexcept {
        CHECK(value.level == 7);
        CHECK(value.payload.Size() == 3 && value.payload[2] == 6);
        CHECK(value.reads == 1);
        CHECK(!value.readWhileRegistered);
        CHECK(value.readPurpose == NativeEditDataPurpose::Duplicate);
        CHECK(value.IsRegistered());
    }));
    CHECK(fixture.History().UndoCount() == 1);
}

// 하위 객체도 함께 복제한다. 하위 객체의 이름은 그대로다.
TEST(ComponentDuplicate_CopiesSubobjects) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    const ObjectHandle source = fixture.Add<NativeInnerComponent>();
    auto made = world.Objects().NewObject<NativePayloadObject>(
        world.Access(), ObjectTypeIdOf<NativePayloadObject>(), source, "Inner");
    REQUIRE(made);
    const ObjectHandle inner = made.Value().Handle();
    REQUIRE(world.With<NativePayloadObject>(inner, [](NativePayloadObject& value) noexcept {
        value.level = 9;
        return value.payload.TryPushBack(8);
    }));
    REQUIRE(world.With<NativeInnerComponent>(source, [&](NativeInnerComponent& value) noexcept {
        return world.Objects().SetReference(world.Access(), source, value.inner, inner);
    }));
    const ObjectHandle copy = fixture.DuplicateOne(source);
    auto copied = world.With<NativeInnerComponent>(
        copy, [](NativeInnerComponent& value) noexcept { return value.inner.Handle(); });
    REQUIRE(copied && fixture.IsAlive(copied.Value()));
    CHECK(!(copied.Value() == inner));
    CHECK(fixture.ObjectName(copied.Value()).View() == fixture.ObjectName(inner).View());
    REQUIRE(
        world.With<NativePayloadObject>(copied.Value(), [](NativePayloadObject& value) noexcept {
            CHECK(value.level == 9);
            CHECK(value.payload.Size() == 1 && value.payload[0] == 8);
        }));
}

// 선언 컴포넌트의 사본은 더한 컴포넌트다. 원래 것과 달리 지우고 이름을 바꿀 수 있다.
TEST(ComponentDuplicate_DeclaredComponentBecomesAdded) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    auto actor = world.SpawnActor<SubobjectActor>();
    REQUIRE(actor);
    fixture.host = actor.Value();
    auto part = world.With<SubobjectActor>(
        actor.Value(), [](SubobjectActor& value) noexcept { return value.Part(); });
    REQUIRE(part);
    REQUIRE(world.With<SubobjectSceneComponent>(
        part.Value(), [](SubobjectSceneComponent& value) noexcept { value.setting = 21; }));
    const ObjectHandle copy = fixture.DuplicateOne(part.Value());
    REQUIRE(fixture.IsAlive(copy));
    auto origin = world.Objects().GetOrigin(world.Access(), copy);
    CHECK(origin && origin.Value() != ObjectOrigin::ClassSubobject);
    CHECK(fixture.NameIs(part.Value(), "part"));
    CHECK(fixture.NameIs(copy, "part1"));
    CHECK(fixture.ParentOf(copy) == fixture.ParentOf(part.Value()));
    CHECK(world.With<SubobjectSceneComponent>(
        copy, [](SubobjectSceneComponent& value) noexcept { CHECK(value.setting == 21); }));
    // 주인의 선언 필드는 원래 것을 가리킨다.
    CHECK(world.With<SubobjectActor>(actor.Value(), [&](SubobjectActor& value) noexcept {
        CHECK(value.Part() == part.Value());
    }));
}

// prefab 인스턴스에서도 복제한다. 원형에서 온 컴포넌트의 사본은 원형의 것이 아니라 인스턴스에 더한
// 컴포넌트다(출처가 Default라 저장이 더한 것으로 적는다).
TEST(ComponentDuplicate_PrefabComponentBecomesAdded) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    const ObjectHandle source = fixture.AddScene(fixture.root, Vec3d(1.0, 2.0, 3.0));
    for (const ObjectHandle object : {fixture.host, fixture.root, source}) {
        REQUIRE(world.Objects().SetOrigin(world.Access(), object, ObjectOrigin::PrefabNode));
    }

    CHECK(fixture.RefusalOf(source) == ComponentDuplicateRefusal::None);
    const ObjectHandle copy = fixture.DuplicateOne(source);
    auto origin = world.Objects().GetOrigin(world.Access(), copy);
    CHECK(origin && origin.Value() == ObjectOrigin::Default);
    CHECK(fixture.ParentOf(copy) == fixture.root);
    CHECK(fixture.IsPlaced(copy, Vec3d(1.0, 2.0, 3.0)));
    REQUIRE(fixture.History().Undo());
    REQUIRE(fixture.History().Redo());
    origin = world.Objects().GetOrigin(world.Access(), copy);
    CHECK(origin && origin.Value() == ObjectOrigin::Default);
}

// 사본끼리의 참조는 사본을, 밖의 참조는 밖을 가리킨다. 서로 가리키는 강한 참조도 undo와 redo를
// 견딘다.
TEST(ComponentDuplicate_ReferencesFollowCopies) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle a = fixture.Add<ReferenceProbeComponent>();
    const ObjectHandle b = fixture.Add<ReferenceProbeComponent>();
    REQUIRE(fixture.Point(a, b, fixture.root));
    REQUIRE(fixture.Point(b, a, a));
    const ObjectHandle sources[] = {a, b};
    ObjectHandle copies[2];
    REQUIRE(fixture.Duplicate(sources, copies));
    const auto linked = [&]() noexcept {
        return fixture.StrongOf(copies[0]) == copies[1] &&
               fixture.WeakOf(copies[0]) == fixture.root &&
               fixture.StrongOf(copies[1]) == copies[0] && fixture.WeakOf(copies[1]) == copies[0];
    };
    CHECK(linked());
    CHECK(fixture.StrongOf(a) == b && fixture.StrongOf(b) == a);
    for (uint32 round = 0; round < 2; ++round) {
        auto undone = fixture.History().Undo();
        REQUIRE(undone && undone.Value().structuralFailed == 0);
        CHECK(!fixture.IsAlive(copies[0]) && !fixture.IsAlive(copies[1]));
        auto redone = fixture.History().Redo();
        REQUIRE(redone && redone.Value().structuralFailed == 0);
        CHECK(fixture.IsAlive(copies[0]) && fixture.IsAlive(copies[1]));
        CHECK(linked());
    }

    // 하나만 복제하면 밖이 된 상대를 그대로 가리킨다. 자기는 자기 사본이다.
    REQUIRE(fixture.Point(b, b, a));
    const ObjectHandle single = fixture.DuplicateOne(b);
    CHECK(fixture.StrongOf(single) == single && fixture.WeakOf(single) == a);
}

// 이벤트 연결도 사본끼리 잇는다. 밖을 부르던 연결은 그대로 밖을 부른다.
TEST(ComponentDuplicate_EventsFollowCopies) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle a = fixture.Add<PrefabEventComponent>();
    const ObjectHandle b = fixture.Add<PrefabEventComponent>();
    REQUIRE(BindAdd(fixture, a, b));
    REQUIRE(BindAdd(fixture, b, a));
    const ObjectHandle sources[] = {a, b};
    ObjectHandle copies[2];
    REQUIRE(fixture.Duplicate(sources, copies));
    CHECK(FireInto(fixture, copies[0], copies[1]) == 5);
    CHECK(FireInto(fixture, copies[1], copies[0]) == 5);
    CHECK(FireInto(fixture, copies[0], b) == 0);
    CHECK(FireInto(fixture, a, copies[1]) == 0);
    REQUIRE(fixture.History().Undo());
    REQUIRE(fixture.History().Redo());
    CHECK(FireInto(fixture, copies[0], copies[1]) == 5);
    CHECK(FireInto(fixture, copies[1], copies[0]) == 5);

    const ObjectHandle single = fixture.DuplicateOne(a);
    CHECK(FireInto(fixture, single, b) == 5);
}

// 원래 것과 같은 부모에 같은 socket과 상대 자리로 붙는다. 자식은 복제하지 않는다.
TEST(ComponentDuplicate_AttachesToSameParent) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle arm = fixture.AddScene(fixture.root, Vec3d(10.0, 0.0, 0.0));
    const ObjectHandle hand = fixture.AddScene(arm, Vec3d(0.0, 5.0, 0.0), "grip");
    const ObjectHandle finger = fixture.AddScene(hand, Vec3d(0.0, 0.0, 1.0));
    REQUIRE(!arm.IsNull() && !hand.IsNull() && !finger.IsNull());
    const ObjectHandle copy = fixture.DuplicateOne(hand);
    CHECK(fixture.ParentOf(copy) == arm);
    CHECK(fixture.SocketIs(copy, "grip"));
    CHECK(fixture.IsPlaced(copy, Vec3d(0.0, 5.0, 0.0)));
    CHECK(fixture.ChildrenAre(copy, {}));
    CHECK(fixture.ChildrenAre(arm, {hand, copy}));
    CHECK(fixture.ChildrenAre(hand, {finger}));
    REQUIRE(fixture.History().Undo());
    CHECK(fixture.ChildrenAre(arm, {hand}));
    REQUIRE(fixture.History().Redo());
    CHECK(fixture.ChildrenAre(arm, {hand, copy}));
    CHECK(fixture.SocketIs(copy, "grip"));
    CHECK(fixture.IsPlaced(copy, Vec3d(0.0, 5.0, 0.0)));
}

// 부모와 자식을 함께 복제하면 자식의 사본이 부모의 사본에 붙는다. 자식을 먼저 골라도 부모를 먼저
// 넣고 등록한다. copies는 고른 차례다. undo와 redo 뒤에도 자식의 차례가 같다.
TEST(ComponentDuplicate_AttachesToCopies) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle parent = fixture.AddScene<WatchedPart>(fixture.root, Vec3d(1.0, 0.0, 0.0));
    const ObjectHandle first = fixture.AddScene<WatchedPart>(parent, Vec3d(2.0, 0.0, 0.0), "a");
    const ObjectHandle second = fixture.AddScene<WatchedPart>(parent, Vec3d(3.0, 0.0, 0.0));
    const ObjectHandle grandchild = fixture.AddScene<WatchedPart>(first, Vec3d(4.0, 0.0, 0.0));
    REQUIRE(!parent.IsNull() && !first.IsNull() && !second.IsNull() && !grandchild.IsNull());
    const ObjectHandle sources[] = {grandchild, second, first, parent};
    ObjectHandle copies[4];
    g_hookWatch = {};
    REQUIRE(fixture.Duplicate(sources, copies));
    CHECK(g_hookWatch.duplicated == 4 && g_hookWatch.registered == 4);
    CHECK(!g_hookWatch.wrongDuplicated && !g_hookWatch.parentMissing);
    CHECK((!(g_hookWatch.fresh == Guid{}) && !(g_hookWatch.fresh == Guid{0xAB, 1})));
    const Array<ObjectHandle> after = fixture.Components();
    // 넣은 차례: 손자를 부모부터 풀면 parent, first, grandchild이고 그 뒤가 second다.
    REQUIRE(after.Size() == 9);
    CHECK(after[5] == copies[3] && after[6] == copies[2] && after[7] == copies[0] &&
          after[8] == copies[1]);
    const auto placed = [&]() noexcept {
        return fixture.ParentOf(copies[3]) == fixture.root &&
               fixture.ChildrenAre(copies[3], {copies[2], copies[1]}) &&
               fixture.ChildrenAre(copies[2], {copies[0]}) && fixture.SocketIs(copies[2], "a") &&
               fixture.IsPlaced(copies[2], Vec3d(2.0, 0.0, 0.0)) &&
               fixture.IsPlaced(copies[0], Vec3d(4.0, 0.0, 0.0)) &&
               fixture.ChildrenAre(fixture.root, {parent, copies[3]}) &&
               fixture.ChildrenAre(parent, {first, second});
    };
    CHECK(placed());
    // 자식의 차례를 맞추지 못하면 Warning이 난다.
    WarningCounter warnings;
    REQUIRE(warnings.Start());
    for (uint32 round = 0; round < 2; ++round) {
        auto undone = fixture.History().Undo();
        REQUIRE(undone && undone.Value().structuralFailed == 0);
        CHECK(fixture.Components().Size() == 5);
        CHECK(fixture.ChildrenAre(fixture.root, {parent}));
        auto redone = fixture.History().Redo();
        REQUIRE(redone && redone.Value().structuralFailed == 0);
        CHECK(SameList(fixture.Components().View(), after.View()));
        CHECK(placed());
    }

    CHECK(warnings.Count() == 0);
}

// 루트의 사본은 루트에 겹쳐 붙는다. 절대인 값은 원래 값을 지킨다. 루트는 그대로 루트다.
TEST(ComponentDuplicate_RootCopyAttachesToRoot) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    REQUIRE(world.With<SceneComponent>(fixture.root, [](SceneComponent& value) noexcept {
        return value.SetRelativeScale(Vec3d(2.0, 2.0, 2.0));
    }));
    const ObjectHandle copy = fixture.DuplicateOne(fixture.root);
    CHECK(fixture.ParentOf(copy) == fixture.root);
    CHECK(fixture.IsPlaced(copy, Vec3d::Zero()));
    REQUIRE(world.With<SceneComponent>(copy, [](SceneComponent& value) noexcept {
        CHECK((value.RelativeTransform().scale - Vec3d(1.0, 1.0, 1.0)).Length() <= PlaceTolerance);
        CHECK((value.WorldLocation() - Vec3d(100.0, 0.0, 0.0)).Length() <= PlaceTolerance);
    }));
    CHECK(world.With<Actor>(fixture.host, [&](Actor& value) noexcept {
        CHECK(value.RootComponent() == fixture.root);
    }));

    REQUIRE(world.With<SceneComponent>(fixture.root, [](SceneComponent& value) noexcept {
        return value.SetAbsolute(true, false, true);
    }));
    const ObjectHandle absolute = fixture.DuplicateOne(fixture.root);
    CHECK(fixture.ParentOf(absolute) == fixture.root);
    REQUIRE(world.With<SceneComponent>(absolute, [](SceneComponent& value) noexcept {
        CHECK(value.IsAbsoluteLocation() && !value.IsAbsoluteRotation() && value.IsAbsoluteScale());
        CHECK((value.WorldLocation() - Vec3d(100.0, 0.0, 0.0)).Length() <= PlaceTolerance);
        CHECK((value.RelativeTransform().scale - Vec3d(2.0, 2.0, 2.0)).Length() <= PlaceTolerance);
    }));

    // 루트와 그 자식을 함께 복제하면 자식의 사본은 루트의 사본에 붙는다.
    const ObjectHandle child = fixture.AddScene(fixture.root, Vec3d(0.0, 7.0, 0.0));
    const ObjectHandle sources[] = {child, fixture.root};
    ObjectHandle copies[2];
    REQUIRE(fixture.Duplicate(sources, copies));
    CHECK(fixture.ParentOf(copies[1]) == fixture.root);
    CHECK(fixture.ParentOf(copies[0]) == copies[1]);
    CHECK(fixture.IsPlaced(copies[0], Vec3d(0.0, 7.0, 0.0)));
}

// 붙지 않은 component의 사본은 붙지 않는다. 저장하지 않는 부모에는 그대로 붙는다.
TEST(ComponentDuplicate_UnattachedAndUnsaveableParent) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle loose = fixture.AddScene({}, Vec3d(3.0, 0.0, 0.0));
    REQUIRE(!loose.IsNull());
    const ObjectHandle looseCopy = fixture.DuplicateOne(loose);
    CHECK(fixture.IsAlive(looseCopy) && fixture.ParentOf(looseCopy).IsNull());
    CHECK(fixture.IsPlaced(looseCopy, Vec3d(3.0, 0.0, 0.0)));

    const ObjectHandle passing =
        fixture.AddScene<TransientSceneComponent>(fixture.root, Vec3d(1.0, 0.0, 0.0));
    const ObjectHandle child = fixture.AddScene(passing, Vec3d(0.0, 2.0, 0.0));
    REQUIRE(!passing.IsNull() && !child.IsNull());
    const ObjectHandle childCopy = fixture.DuplicateOne(child);
    CHECK(fixture.ParentOf(childCopy) == passing);
    CHECK(fixture.IsPlaced(childCopy, Vec3d(0.0, 2.0, 0.0)));
}

// 자식 Actor 안에 붙어 있던 component의 사본은 자식을 만든 컴포넌트에 World 자리를 지켜 붙는다.
TEST(ComponentDuplicate_LeavesChildActor) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    const ObjectHandle mount =
        fixture.AddScene<ChildActorComponent>(fixture.root, Vec3d(1.0, 0.0, 0.0));
    REQUIRE(!mount.IsNull());
    REQUIRE(world.With<ChildActorComponent>(mount, [](ChildActorComponent& value) noexcept {
        return value.SetChildActorClass(ClassRef<Actor>(ObjectTypeIdOf<TriggerBox>()));
    }));
    auto inner = world.With<Actor>(world.ChildActorOf(mount),
                                   [](Actor& value) noexcept { return value.RootComponent(); });
    REQUIRE(inner && !inner.Value().IsNull());
    REQUIRE(world.With<SceneComponent>(inner.Value(), [](SceneComponent& value) noexcept {
        return value.SetRelativeLocation(Vec3d(0.0, 4.0, 0.0));
    }));
    const ObjectHandle part = fixture.AddScene(inner.Value(), Vec3d(0.0, 0.0, 2.0), "Hand");
    REQUIRE(!part.IsNull());
    const ObjectHandle copy = fixture.DuplicateOne(part);
    const auto placed = [&]() noexcept {
        return fixture.ParentOf(copy) == mount && fixture.SocketIs(copy, "") &&
               fixture.IsPlaced(copy, Vec3d(0.0, 4.0, 2.0));
    };
    CHECK(placed());
    REQUIRE(fixture.History().Undo());
    REQUIRE(fixture.History().Redo());
    CHECK(placed());

    // 자식의 component는 복제하지 못한다.
    auto refusal = CheckComponentDuplicate(world, inner.Value());
    CHECK(refusal && refusal.Value() != ComponentDuplicateRefusal::None);
}

// 끝 숫자를 올린다. 앞의 0은 이름의 일부다.
TEST(ComponentDuplicate_Labels) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle lamp = fixture.Add<SceneComponent>();
    const auto copyNamed = [&](StringView label, StringView expected) noexcept {
        CHECK(fixture.Name(lamp, label));
        const ObjectHandle copy = fixture.DuplicateOne(lamp);
        CHECK(fixture.NameIs(copy, expected));
    };
    copyNamed("Light", "Light1");
    // Light1이 있으므로 다음 수다.
    copyNamed("Light", "Light2");
    copyNamed("light", "light3");
    copyNamed("Light7", "Light8");
    copyNamed("Bulb01", "Bulb02");
    copyNamed("Bulb09", "Bulb010");
    copyNamed("Dim00", "Dim01");
    copyNamed("Dim0", "Dim1");
    copyNamed("9", "10");
    // 9자리를 넘으면 숫자로 읽지 않는다.
    copyNamed("Big1234567890", "Big12345678901");
    copyNamed("Max999999999", "Max1000000000");

    // 가장 긴 이름은 글자 경계에서 줄인다("가"는 3 byte다).
    String longest(fixture.allocator);
    for (usize count = 0; count < Component::MaxLabelBytes / 3; ++count) {
        REQUIRE(longest.TryAppend("가"));
    }

    REQUIRE(longest.TryAppend("x"));
    REQUIRE(longest.ByteCount() == Component::MaxLabelBytes);
    String expected(fixture.allocator);
    REQUIRE(expected.TryAssign(StringView(longest.View().Data(), longest.ByteCount() - 1)));
    REQUIRE(expected.TryAppend("1"));
    copyNamed(longest.View(), expected.View());

    // 여럿이면 서로 다른 이름을 받은 차례로 짓는다.
    const ObjectHandle other = fixture.Add<SceneComponent>();
    REQUIRE(fixture.Name(lamp, "Row") && fixture.Name(other, "Row"));
    const ObjectHandle sources[] = {other, lamp};
    ObjectHandle copies[2];
    REQUIRE(fixture.Duplicate(sources, copies));
    CHECK(fixture.NameIs(copies[0], "Row1") && fixture.NameIs(copies[1], "Row2"));
}

// 복제할 수 없는 까닭마다 거부하고 아무것도 만들지 않는다.
TEST(ComponentDuplicate_Refusals) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    const ObjectHandle good = fixture.Add<SceneComponent>();
    const ObjectHandle unique = fixture.Add<SubobjectUniqueComponent>();
    const ObjectHandle lonely = fixture.Add<LonelyComponent>();
    const ObjectHandle passing = fixture.Add<TransientSceneComponent>();
    const ObjectHandle hidden = fixture.Add<LightBakePortalComponent>();
    REQUIRE(!good.IsNull() && !unique.IsNull() && !lonely.IsNull() && !passing.IsNull() &&
            !hidden.IsNull());
    CHECK(fixture.RefusalOf(good) == ComponentDuplicateRefusal::None);
    CHECK(fixture.RefusalOf(unique) == ComponentDuplicateRefusal::OnlyOne);
    CHECK(fixture.RefusalOf(lonely) == ComponentDuplicateRefusal::OnlyOne);
    CHECK(fixture.RefusalOf(passing) == ComponentDuplicateRefusal::Transient);
    CHECK(fixture.RefusalOf(hidden) == ComponentDuplicateRefusal::TypeRefuses);

    auto other = world.SpawnActor<HostActor>();
    REQUIRE(other);
    auto stranger = world.AddComponent<SceneComponent>(other.Value());
    REQUIRE(stranger);
    const usize count = fixture.Components().Size();
    const auto refuses = [&](const ObjectHandle(&sources)[2], ErrorCode error) noexcept {
        ObjectHandle copies[2] = {fixture.host, fixture.host};
        CHECK(ErrorOf(fixture.Duplicate(sources, copies)) == error);
        CHECK(copies[0].IsNull() && copies[1].IsNull());
        CHECK(fixture.Components().Size() == count);
        CHECK(fixture.History().UndoCount() == 0);
    };
    refuses({good, unique}, ErrorCode::Unsupported);
    refuses({good, passing}, ErrorCode::Unsupported);
    refuses({good, good}, ErrorCode::InvalidArgument);
    refuses({good, stranger.Value()}, ErrorCode::InvalidArgument);
    refuses({good, fixture.host}, ErrorOf(world.GetComponentState(fixture.host)));

    TransactionHistory& history = fixture.History();
    CHECK(ErrorOf(DuplicateComponentsRecorded(history, world, {}, {})) ==
          ErrorCode::InvalidArgument);
    const ObjectHandle one[] = {good};
    ObjectHandle two[2];
    CHECK(ErrorOf(DuplicateComponentsRecorded(history, world, one, two)) ==
          ErrorCode::InvalidArgument);

    // 저장하지 않는 Actor의 컴포넌트다. 저장하면 밖의 참조가 빈다.
    SpawnParams unsaved;
    unsaved.transient = true;
    auto temporary = world.SpawnActor<HostActor>(unsaved);
    REQUIRE(temporary);
    auto inTemporary = world.AddComponent<SceneComponent>(temporary.Value());
    REQUIRE(inTemporary);
    CHECK(fixture.RefusalOf(inTemporary.Value()) == ComponentDuplicateRefusal::Transient);

    // World Settings에는 컴포넌트를 더할 수 없다. 이미 든 것이 있어도 복제하지 않는다.
    auto inSettings = world.AddComponent<SceneComponent>(world.WorldSettingsActor());
    REQUIRE(inSettings);
    CHECK(ErrorOf(CheckComponentDuplicate(world, inSettings.Value())) ==
          ErrorCode::InvalidArgument);

    // 파괴 대기인 컴포넌트와 파괴 대기인 Actor의 컴포넌트다.
    REQUIRE(world.DestroyComponent(good));
    CHECK(!CheckComponentDuplicate(world, good));
    REQUIRE(world.DestroyActor(other.Value()));
    CHECK(!CheckComponentDuplicate(world, stranger.Value()));
}

// undo가 끊을 수 없는 Required 참조가 사본끼리 있으면 거부한다. 대상이 밖이면 된다.
TEST(ComponentDuplicate_RefusesRequiredReferenceBetweenCopies) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    const ObjectHandle target = fixture.Add<SceneComponent>();
    const ObjectHandle needy = fixture.Add<world_fixture::NeedyComponent>();
    REQUIRE(world.With<world_fixture::NeedyComponent>(
        needy, [&](world_fixture::NeedyComponent& value) noexcept {
            return world.Objects().SetReference(world.Access(), needy, value.needed, target);
        }));
    const usize count = fixture.Components().Size();
    const ObjectHandle both[] = {needy, target};
    ObjectHandle copies[2];
    CHECK(ErrorOf(fixture.Duplicate(both, copies)) == ErrorCode::Unsupported);
    REQUIRE(world.Settle());
    CHECK(copies[0].IsNull() && fixture.Components().Size() == count);
    CHECK(fixture.IsAlive(fixture.DuplicateOne(needy)));
}

// Transaction 없이도 만든다. 기록은 남지 않는다.
TEST(ComponentDuplicate_WithoutTransaction) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle source = fixture.Add<ReferenceProbeComponent>();
    const ObjectHandle sources[] = {source};
    ObjectHandle copies[1];
    REQUIRE(DuplicateComponentsRecorded(fixture.History(), *fixture.world, sources, copies));
    CHECK(fixture.IsAlive(copies[0]));
    CHECK(fixture.History().UndoCount() == 0);
}

// hook이 실패하면 이미 넣거나 등록한 사본도 남지 않는다.
TEST(ComponentDuplicate_HookFailuresLeaveNothing) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    const ObjectHandle parent = fixture.AddScene<WatchedPart>(fixture.root, Vec3d::Zero());
    const ObjectHandle child = fixture.AddScene<WatchedPart>(parent, Vec3d::Zero());
    REQUIRE(!parent.IsNull() && !child.IsNull());
    const Array<ObjectHandle> before = fixture.Components();
    const ObjectHandle sources[] = {child, parent};
    const auto fails = [&](uint32 duplicatedAt, uint32 registerAt) noexcept {
        g_hookWatch = {};
        g_hookWatch.failDuplicatedAt = duplicatedAt;
        g_hookWatch.failRegisterAt = registerAt;
        ObjectHandle copies[2];
        CHECK(ErrorOf(fixture.Duplicate(sources, copies)) == ErrorCode::DependencyFailed);
        CHECK(world.Settle());
        CHECK(copies[0].IsNull() && copies[1].IsNull());
        CHECK(SameList(fixture.Components().View(), before.View()));
        CHECK(fixture.ChildrenAre(fixture.root, {parent}));
        CHECK(fixture.ChildrenAre(parent, {child}));
        CHECK(fixture.History().UndoCount() == 0);
    };
    fails(1, 0);
    fails(2, 0);
    fails(0, 1);
    fails(0, 2);
    g_hookWatch = {};
    ObjectHandle copies[2];
    CHECK(fixture.Duplicate(sources, copies));
}

// 편집 데이터를 쓰지 못하거나 읽지 못하면 사본이 남지 않는다.
TEST(ComponentDuplicate_NativeDataFailureLeavesNothing) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    const ObjectHandle first = fixture.Add<NativePayloadComponent>();
    const ObjectHandle second = fixture.Add<NativePayloadComponent>();
    const Array<ObjectHandle> before = fixture.Components();
    const ObjectHandle sources[] = {first, second};
    const auto refuses = [&](ErrorCode failWrite, uint8 firstByte, ErrorCode error) noexcept {
        CHECK(
            world.With<NativePayloadComponent>(second, [&](NativePayloadComponent& value) noexcept {
                value.failWrite = failWrite;
                value.payload.Clear();
                return value.payload.TryPushBack(firstByte);
            }));
        ObjectHandle copies[2];
        CHECK(ErrorOf(fixture.Duplicate(sources, copies)) == error);
        CHECK(world.Settle());
        CHECK(copies[0].IsNull() == (error != ErrorCode::None));
        CHECK(fixture.History().UndoCount() == (error == ErrorCode::None ? 1u : 0u));
        if (error != ErrorCode::None) {
            CHECK(SameList(fixture.Components().View(), before.View()));
        }
    };
    refuses(ErrorCode::TypeMismatch, 1, ErrorCode::TypeMismatch);
    refuses(ErrorCode::None, world_fixture::NativePayloadPoison, ErrorCode::CorruptData);
    refuses(ErrorCode::None, 1, ErrorCode::None);
}

// 편집 기반의 할당이 어느 자리에서 실패해도 사본이 남지 않는다.
TEST(ComponentDuplicate_AllocationFailuresLeaveNothing) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    const ObjectHandle parent = fixture.AddScene(fixture.root, Vec3d(1.0, 0.0, 0.0));
    const ObjectHandle child = fixture.AddScene(parent, Vec3d(2.0, 0.0, 0.0), "tip");
    const ObjectHandle probe = fixture.Add<ReferenceProbeComponent>();
    const ObjectHandle payload = fixture.Add<NativePayloadComponent>();
    REQUIRE(!child.IsNull() && !payload.IsNull());
    REQUIRE(fixture.Point(probe, child));
    const Array<ObjectHandle> before = fixture.Components();
    const ObjectHandle sources[] = {child, probe, parent, payload};
    // 상한은 무한 반복을 막을 뿐이다.
    constexpr usize MaxAttempts = 5000;
    usize attempt = 1;
    bool done = false;
    for (; attempt < MaxAttempts && !done; ++attempt) {
        ObjectHandle copies[4];
        TransactionHistory& history = fixture.History();
        bool made = false;
        bool failed = false;
        {
            TransactionScope scope(history, "Duplicate Component");
            fixture.failing.FailOnAttempt(attempt);
            const Result<void> result =
                DuplicateComponentsRecorded(history, world, sources, copies);
            failed = fixture.failing.Attempts() >= attempt;
            fixture.failing.DisableFailure();
            made = result.IsOk();
            CHECK(made || result.Error() == ErrorCode::OutOfMemory);
        }

        if (made) {
            // 실패를 넘기고 성공한 자리는 없거나, 다 지난 뒤다.
            done = !failed;
            CHECK(fixture.ParentOf(copies[0]) == copies[2]);
            CHECK(fixture.StrongOf(copies[1]) == copies[0]);
            REQUIRE(history.Undo());
        } else {
            CHECK(copies[0].IsNull() && copies[3].IsNull());
        }

        REQUIRE(world.Settle());
        CHECK(SameList(fixture.Components().View(), before.View()));
    }

    CHECK(done);
    CHECK(attempt > 10);
}

} // namespace component_duplicate_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
