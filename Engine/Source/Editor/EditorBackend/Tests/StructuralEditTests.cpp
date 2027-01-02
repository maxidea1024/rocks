#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorBackend/RegistryEditing.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <EditorBackend/WorldEditing/StructuralEdits.h>
#include <Object/EditObjects.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/ChildActorComponent.generated.h>
#include <World/ChildActorComponent.h>
#include <World/Component.generated.h>
#include <World/Level.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>
#include <WorldTestFixtures/EditorOnlyFixture.generated.h>
#include <WorldTestFixtures/NativeEditDataFixture.generated.h>
#include <WorldTestFixtures/SubobjectFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

#include "PackageTrackerTestSupport.h"

// World 구조 기록 시험이다(Docs/Design/RocksStrata/17-StructuralChanges.ko.md 17.11절 ST4c3c c2·
// c2 리뷰): SpawnActorRecorded·DestroyActorsRecorded의 undo·redo 왕복(같은 handle·Level 순서·Entity
// ID), 들어오는 강한 참조와 루트 사이 참조 끊기, 부착 규칙, 통지 목록, 스냅샷 예산, 기록부 전체
// 덮개·import 고정·부분 되살리기, 오류, 리플렉션 밖 native 편집 데이터 왕복·읽기 실패(40장 40.6절
// NP1).
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace structural_edit_tests_file {

using editor::DestroyActorsRecorded;
using editor::RegistryEditing;
using editor::SpawnActorRecorded;
using editor::TransactionEvent;
using editor::TransactionEventKind;
using editor::TransactionHistory;
using editor::TransactionLimits;
using editor::TransactionListener;
using editor::TransactionScope;
using world_fixture::EditorMarkerScene;
using world_fixture::NativePayloadComponent;
using world_fixture::ReferenceProbeComponent;
using world_fixture::SubobjectActor;

namespace {

constexpr double FrameSeconds = 1.0 / 60.0;

class EditActor final : public Actor {
    ROCKS_NATIVE_TYPE(EditActor, Actor, 0x6b2e94d1c7a03f58ull, 0xa41f7c09e3d25b86ull)

public:
    explicit EditActor(Allocator& allocator) noexcept : Actor(allocator) {
    }
};

// World 장부 밖의 객체다(지운 Actor만 강하게 가리키는 바깥 대상 — import 고정 시험).
class LooseThing final : public Object {
    ROCKS_NATIVE_TYPE(LooseThing, Object, 0x2f8d61c4a95e07b3ull, 0xc7a3e0b51d4f9628ull)
};

// 등록 해제 때 열린 Transaction을 End로 닫는 hook이다(진입점 도중 hook이 닫는 경우 — 17.11절 c2
// 재검토 중 1). 한 번만 닫는다.
struct HookClose {
    TransactionHistory* history = nullptr;
    uint64 id = 0;
    bool ran = false;
    // 참이면 등록(OnRegister) 때 닫는다(추가 기록 실패 시험).
    bool onRegister = false;
};

HookClose g_hookClose;

class HookComponent final : public Component {
    ROCKS_NATIVE_TYPE(HookComponent, Component, 0x7c41e9a2d05b38f6ull, 0x93d0b5e2a1f47c18ull)

public:
    explicit HookComponent(Allocator& allocator) noexcept : Component(allocator) {
    }

    Result<void> OnRegister() noexcept override {
        if (g_hookClose.onRegister) {
            Close();
        }

        return Result<void>::Success();
    }

    void OnUnregister() noexcept override {
        if (!g_hookClose.onRegister) {
            Close();
        }
    }

private:
    static void Close() noexcept {
        if (g_hookClose.history != nullptr) {
            (void)g_hookClose.history->End(g_hookClose.id);
            g_hookClose.history = nullptr;
            g_hookClose.ran = true;
        }
    }
};

template <class T>
ErrorCode ErrorOf(const Result<T>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
}

// 편집 World 하나와 그 Registry의 편집 기반이다(소멸: 편집 기반 → World → 등록).
struct Fixture {
    explicit Fixture(WorldKind kind = WorldKind::Editor, TransactionLimits limits = {}) noexcept
        : types(allocator), modules(types, allocator) {
        registered = RegisterWorldTypes(modules).IsOk() &&
                     generated::WorldTestFixtures::RegisterModuleTypes(modules).IsOk();
        auto token = RegisterNativeClass<EditActor>(types);
        registered = registered && token.IsOk();
        if (token) {
            actorToken = token.Value();
            hasToken = true;
        }

        auto loose = RegisterNativeClass<LooseThing>(types);
        registered = registered && loose.IsOk();
        if (loose) {
            looseToken = loose.Value();
            hasLooseToken = true;
        }

        auto hook = RegisterNativeClass<HookComponent>(types);
        registered = registered && hook.IsOk();
        if (hook) {
            hookToken = hook.Value();
            hasHookToken = true;
        }

        WorldDesc desc;
        desc.name = "StructuralEdit";
        desc.context = {0x53454454ull, 1u};
        desc.timeStep = {FrameSeconds, 0.25, 8};
        desc.kind = kind;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (!created) {
            return;
        }

        world = Move(created.Value());
        auto made = UniquePtr<RegistryEditing>::TryMake(allocator, allocator, world->Objects(),
                                                        world->Access(), limits);
        if (made) {
            editing = Move(made.Value());
        }
    }

    ~Fixture() {
        editing.Reset();
        world.Reset();
        if (hasHookToken) {
            CHECK(types.Unregister(hookToken).IsOk());
        }

        if (hasLooseToken) {
            CHECK(types.Unregister(looseToken).IsOk());
        }

        if (hasToken) {
            CHECK(types.Unregister(actorToken).IsOk());
        }

        CHECK(modules.Unregister().IsOk());
    }

    bool Start() noexcept {
        return registered && world && editing && world->Initialize().IsOk() &&
               editing->Start().IsOk();
    }

    TransactionHistory& History() noexcept {
        return editing->History();
    }

    bool IsAlive(ObjectHandle handle) noexcept {
        auto state = world->Objects().InspectLifecycle(world->Access(), handle);
        return state && state.Value() == ObjectLifecycle::Alive;
    }

    // 영구 Level의 Actor 배열이다.
    // persistent Level의 Actor 목록이다. 0번 WorldSettings(Docs/Design/WorldSettings 2.3절)는
    // 뺀다.
    bool Actors(Array<ObjectHandle>& out) noexcept {
        out.Clear();
        const ObjectHandle level = world->PersistentLevel();
        const ObjectHandle settings = world->LevelWorldSettings(level);
        auto copied = world->With<Level>(level, [&](Level& value) noexcept {
            const Span<const ObjectHandle> actors = value.Actors();
            if (actors.IsEmpty() || !(actors[0] == settings)) {
                return false;
            }

            return out.TryAppend(Span<const ObjectHandle>(actors.Data() + 1, actors.Size() - 1))
                .IsOk();
        });
        return copied.IsOk() && copied.Value();
    }

    bool ActorsAre(std::initializer_list<ObjectHandle> expected) noexcept {
        Array<ObjectHandle> actors(allocator);
        if (!Actors(actors) || actors.Size() != expected.size()) {
            return false;
        }

        usize index = 0;
        for (const ObjectHandle handle : expected) {
            if (!(actors[index++] == handle)) {
                return false;
            }
        }

        return true;
    }

    // probe의 강한 참조를 target으로 둔다(기록 없이 — Registry 직접).
    bool Point(ObjectHandle probe, ObjectHandle target) noexcept {
        auto set = world->With<ReferenceProbeComponent>(
            probe, [&](ReferenceProbeComponent& value) noexcept {
                return world->Objects().SetReference(world->Access(), probe, value.strong, target);
            });
        return set.IsOk();
    }

    // actor에 SceneComponent를 더해 parent(null이면 없음)에 붙이고 상대 위치를 둔다.
    template <class T = SceneComponent>
    ObjectHandle MakeScene(ObjectHandle actor, ObjectHandle parent,
                           const Vec3d& location) noexcept {
        auto added = world->AddComponent<T>(actor);
        if (!added) {
            return {};
        }

        auto placed =
            world->With<SceneComponent>(added.Value(), [&](SceneComponent& scene) noexcept {
                if (!parent.IsNull()) {
                    if (auto attached = scene.AttachTo(parent); !attached) {
                        return attached;
                    }
                }

                return scene.SetRelativeLocation(location);
            });
        return placed ? added.Value() : ObjectHandle{};
    }

    bool SetRoot(ObjectHandle actor, ObjectHandle root) noexcept {
        auto set = world->With<Actor>(
            actor, [&](Actor& value) noexcept { return value.SetRootComponent(root); });
        return set.IsOk();
    }

    ObjectHandle ParentOf(ObjectHandle scene) noexcept {
        auto parent = world->With<SceneComponent>(
            scene, [](SceneComponent& value) noexcept { return value.Parent(); });
        return parent ? parent.Value() : ObjectHandle{};
    }

    bool SocketIs(ObjectHandle scene, StringView socket) noexcept {
        auto same = world->With<SceneComponent>(scene, [&](SceneComponent& value) noexcept {
            return value.AttachSocketName() == socket;
        });
        return same && same.Value();
    }

    Vec3d RelativeOf(ObjectHandle scene) noexcept {
        auto relative = world->With<SceneComponent>(scene, [](SceneComponent& value) noexcept {
            return value.RelativeTransform().translation;
        });
        return relative ? relative.Value() : Vec3d(-1.0, -1.0, -1.0);
    }

    Vec3d WorldOf(ObjectHandle scene) noexcept {
        auto location = world->With<SceneComponent>(
            scene, [](SceneComponent& value) noexcept { return value.WorldLocation(); });
        return location ? location.Value() : Vec3d(-1.0, -1.0, -1.0);
    }

    // actor의 Components 목록 사본이다.
    Array<ObjectHandle> ComponentsOf(ObjectHandle actor) noexcept {
        Array<ObjectHandle> out(allocator);
        (void)world->With<Actor>(
            actor, [&](Actor& value) noexcept { (void)out.TryAppend(value.Components()); });
        return out;
    }

    // scene의 자식 목록이 expected와 순서까지 같은지다.
    bool ChildrenAre(ObjectHandle scene, std::initializer_list<ObjectHandle> expected) noexcept {
        auto same = world->With<SceneComponent>(scene, [&](SceneComponent& value) noexcept {
            const Span<const ObjectHandle> children = value.Children();
            if (children.Size() != expected.size()) {
                return false;
            }

            usize index = 0;
            for (const ObjectHandle handle : expected) {
                if (!(children[index++] == handle)) {
                    return false;
                }
            }

            return true;
        });
        return same && same.Value();
    }

    // parent 자식 목록 안 child를 index 자리로 옮긴다(기록 없는 준비).
    bool Reorder(ObjectHandle parent, ObjectHandle child, usize index) noexcept {
        auto placed = world->With<SceneComponent>(parent, [&](SceneComponent& value) noexcept {
            return value.ReorderChild(child, index);
        });
        return placed.IsOk();
    }

    // probe의 강한 참조를 기록되는 편집으로 바꾼다(열린 Transaction의 참조 기록이 옛 대상을 쥔다).
    bool EditPoint(ObjectHandle probe, ObjectHandle target) noexcept {
        auto lease = types.Acquire(TypeIdOf<ReferenceProbeComponent>());
        PropertyPathBuffer path;
        if (!lease || !ParsePropertyPath(lease.Value(), StringView("strong"), path)) {
            return false;
        }

        FieldValue field(allocator);
        field.kind = ValueKind::ObjectReference;
        field.reference = target;
        const ObjectHandle objects[] = {probe};
        auto edited = EditField(world->Objects(), world->Access(), objects, path.View(), field,
                                EditChangeKind::Committed, EditOrigin::User);
        return edited && edited.Value().written == 1;
    }

    ObjectHandle Pointed(ObjectHandle probe) noexcept {
        auto read = world->With<ReferenceProbeComponent>(
            probe, [](ReferenceProbeComponent& value) noexcept { return value.strong.Handle(); });
        return read ? read.Value() : ObjectHandle{};
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    TypeRegistrationToken actorToken;
    TypeRegistrationToken looseToken;
    TypeRegistrationToken hookToken;
    bool hasToken = false;
    bool hasLooseToken = false;
    bool hasHookToken = false;
    bool registered = false;
    UniquePtr<World> world;
    UniquePtr<RegistryEditing> editing;
};

// 적용 통지의 되살린·없앤 수를 받는다.
class EventProbe final : public TransactionListener {
public:
    void OnTransactionEvent(const TransactionEvent& event) noexcept override {
        if (event.kind == TransactionEventKind::UndoApplied ||
            event.kind == TransactionEventKind::RedoApplied) {
            revived = event.revived.Size();
            removed = event.removed.Size();
            first = event.revived.IsEmpty()
                        ? (event.removed.IsEmpty() ? ObjectHandle{} : event.removed[0])
                        : event.revived[0];
        }
    }

    usize revived = 0;
    usize removed = 0;
    ObjectHandle first{};
};

} // namespace

// Spawn 기록: undo가 Actor와 같은 Transaction에서 더한 Component까지 없애 슬롯을 붙잡고, redo가
// 같은 handle로 되살린다(여러 번 왕복).
TEST(StructuralEdit_SpawnUndoRedoKeepsHandles) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    TransactionHistory& history = fixture.History();
    auto first = world.SpawnActor<EditActor>();
    REQUIRE(first);
    ObjectHandle actor{};
    ObjectHandle part{};
    {
        TransactionScope scope(history, "Add Actor");
        auto spawned = SpawnActorRecorded<EditActor>(history, world);
        REQUIRE(spawned);
        actor = spawned.Value();
        auto added = world.AddComponent<SceneComponent>(actor);
        REQUIRE(added);
        part = added.Value();
    }

    REQUIRE(history.UndoCount() == 1);
    CHECK(fixture.ActorsAre({first.Value(), actor}));
    for (uint32 round = 0; round < 2; ++round) {
        REQUIRE(history.Undo());
        CHECK(!fixture.IsAlive(actor) && !fixture.IsAlive(part));
        CHECK(world.Objects().Stats().heldSlots == 2);
        CHECK(fixture.ActorsAre({first.Value()}));
        auto redone = history.Redo();
        REQUIRE(redone);
        CHECK(redone.Value().structuralApplied == 1);
        CHECK(fixture.IsAlive(actor) && fixture.IsAlive(part));
        CHECK(world.Objects().Stats().heldSlots == 0);
        CHECK(fixture.ActorsAre({first.Value(), actor}));
    }
}

// 삭제 기록: 여러 Actor를 지우고 undo하면 같은 handle·Entity ID·Level 순서로 돌아오고, redo는 다시
// 지운다.
TEST(StructuralEdit_DeleteRestoresOrderAndIdentity) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    TransactionHistory& history = fixture.History();
    auto a = world.SpawnActor<EditActor>();
    auto b = world.SpawnActor<EditActor>();
    auto c = world.SpawnActor<EditActor>();
    auto d = world.SpawnActor<EditActor>();
    REQUIRE(a && b && c && d);
    auto part = world.AddComponent<SceneComponent>(c.Value());
    REQUIRE(part);
    const Guid entity = world.GetEntityId(c.Value());
    {
        TransactionScope scope(history, "Delete");
        const ObjectHandle doomed[] = {d.Value(), b.Value(), c.Value()};
        REQUIRE(DestroyActorsRecorded(history, world, doomed));
    }

    CHECK(fixture.ActorsAre({a.Value()}));
    CHECK(world.Objects().Stats().heldSlots == 4);
    CHECK(history.SnapshotBytes() > 0);
    for (uint32 round = 0; round < 2; ++round) {
        REQUIRE(history.Undo());
        CHECK(fixture.ActorsAre({a.Value(), b.Value(), c.Value(), d.Value()}));
        CHECK(fixture.IsAlive(part.Value()));
        CHECK(world.GetEntityId(c.Value()) == entity);
        CHECK(world.Objects().Stats().heldSlots == 0);
        CHECK(history.SnapshotBytes() == 0);
        REQUIRE(history.Redo());
        CHECK(fixture.ActorsAre({a.Value()}));
        CHECK(!fixture.IsAlive(b.Value()) && !fixture.IsAlive(part.Value()));
    }

    REQUIRE(history.Undo());
    CHECK(fixture.ActorsAre({a.Value(), b.Value(), c.Value(), d.Value()}));
}

// 바깥의 강한 참조는 null로 끊겨 기록되고 undo가 되살리며 redo가 다시 끊는다. weak 참조는 그대로
// 두어도 되살린 같은 handle로 풀린다. 부분 트리 안 참조(자기 Actor)는 끊지 않는다.
TEST(StructuralEdit_CutsOutsideReferences) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    TransactionHistory& history = fixture.History();
    auto keeper = world.SpawnActor<EditActor>();
    auto doomed = world.SpawnActor<EditActor>();
    REQUIRE(keeper && doomed);
    auto outside = world.AddComponent<ReferenceProbeComponent>(keeper.Value());
    auto inside = world.AddComponent<ReferenceProbeComponent>(doomed.Value());
    REQUIRE(outside && inside);
    REQUIRE(fixture.Point(outside.Value(), doomed.Value()));
    REQUIRE(fixture.Point(inside.Value(), doomed.Value()));
    {
        TransactionScope scope(history, "Delete Referenced");
        const ObjectHandle roots[] = {doomed.Value()};
        REQUIRE(DestroyActorsRecorded(history, world, roots));
    }

    // 끊긴 대상은 기록의 고정에서 풀려 곧바로 회수된다(Actor와 probe).
    CHECK(fixture.Pointed(outside.Value()).IsNull());
    CHECK(world.Objects().Stats().heldSlots == 2);
    REQUIRE(history.Undo());
    CHECK(fixture.Pointed(outside.Value()) == doomed.Value());
    CHECK(fixture.Pointed(inside.Value()) == doomed.Value());
    REQUIRE(history.Redo());
    CHECK(fixture.Pointed(outside.Value()).IsNull() && !fixture.IsAlive(doomed.Value()));
    REQUIRE(history.Undo());
    CHECK(fixture.Pointed(outside.Value()) == doomed.Value());
}

// 함께 지우는 두 루트가 서로 가리키면 루트 사이 참조를 끊어 기록한다 — 먼저 되살리는 쪽의 스냅샷이
// 아직 붙잡힌 다른 루트를 가리키지 않아 되살리기가 되고, 값 단계가 참조를 되쓴다.
TEST(StructuralEdit_CutsReferencesBetweenRoots) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    TransactionHistory& history = fixture.History();
    auto left = world.SpawnActor<EditActor>();
    auto right = world.SpawnActor<EditActor>();
    REQUIRE(left && right);
    auto leftProbe = world.AddComponent<ReferenceProbeComponent>(left.Value());
    auto rightProbe = world.AddComponent<ReferenceProbeComponent>(right.Value());
    REQUIRE(leftProbe && rightProbe);
    REQUIRE(fixture.Point(leftProbe.Value(), right.Value()));
    REQUIRE(fixture.Point(rightProbe.Value(), left.Value()));
    {
        TransactionScope scope(history, "Delete Pair");
        const ObjectHandle roots[] = {left.Value(), right.Value()};
        REQUIRE(DestroyActorsRecorded(history, world, roots));
    }

    CHECK(fixture.ActorsAre({}));
    CHECK(world.Objects().Stats().heldSlots == 4);
    for (uint32 round = 0; round < 2; ++round) {
        auto undone = history.Undo();
        REQUIRE(undone);
        CHECK(undone.Value().structuralFailed == 0 && undone.Value().objects.failed == 0);
        CHECK(fixture.ActorsAre({left.Value(), right.Value()}));
        CHECK(fixture.Pointed(leftProbe.Value()) == right.Value());
        CHECK(fixture.Pointed(rightProbe.Value()) == left.Value());
        REQUIRE(history.Redo());
        CHECK(fixture.ActorsAre({}));
    }
}

// 패키지 dirty(Docs/Design/RocksStrata/19-EditDocuments.ko.md 19.3절): 두 Level의 Actor를 함께
// 지우면 두 Level 패키지와 참조를 끊은 owner(바깥 probe)의 패키지가 기록되어 dirty이고, undo가
// 깨끗하게·redo가 다시 dirty로 둔다. 기록 없는 삭제는 지운 Actor의 패키지만 dirty로 둔다.
TEST(StructuralEdit_DirtyMarksCutOwnersAndLevels) {
    editor::package_tracker_test::TestPackageTracker tracker;
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    TransactionHistory& history = fixture.History();
    auto sub = world.CreateLevel("Sub");
    REQUIRE(sub);
    SpawnParams inSub;
    inSub.level = sub.Value();
    auto keeper = world.SpawnActor<EditActor>();
    auto doomed = world.SpawnActor<EditActor>();
    auto distant = world.SpawnActor<EditActor>(inSub);
    REQUIRE(keeper && doomed && distant);
    auto outside = world.AddComponent<ReferenceProbeComponent>(keeper.Value());
    REQUIRE(outside);
    REQUIRE(fixture.Point(outside.Value(), doomed.Value()));
    const AssetId persistentPackage = editor::package_tracker_test::TestPackageId(1);
    const AssetId subPackage = editor::package_tracker_test::TestPackageId(2);
    const AssetId ownerPackage = editor::package_tracker_test::TestPackageId(3);
    REQUIRE(tracker.Open(persistentPackage) && tracker.Open(subPackage) &&
            tracker.Open(ownerPackage));
    REQUIRE(tracker.Assign(world.PersistentLevel(), persistentPackage) &&
            tracker.Assign(sub.Value(), subPackage) &&
            tracker.Assign(outside.Value(), ownerPackage));
    history.SetPackageTracker(&tracker);
    const auto all = [&](bool dirty) noexcept {
        return tracker.Dirty(persistentPackage) == dirty && tracker.Dirty(subPackage) == dirty &&
               tracker.Dirty(ownerPackage) == dirty;
    };

    {
        TransactionScope scope(history, "Delete Across Levels");
        const ObjectHandle roots[] = {doomed.Value(), distant.Value()};
        REQUIRE(DestroyActorsRecorded(history, world, roots));
    }

    CHECK(all(true));
    REQUIRE(history.Undo());
    CHECK(all(false));
    CHECK(fixture.Pointed(outside.Value()) == doomed.Value());
    REQUIRE(history.Redo());
    CHECK(all(true));
    REQUIRE(history.Undo());
    CHECK(all(false));

    // 기록 없는 삭제는 지우기 전에 Actor의 패키지를 찾아 dirty로 둔다(실제 추적기는 Actor의
    // outermost — Level 패키지로 찾는다. 시험 추적기는 handle로 정해 둔다).
    REQUIRE(tracker.Assign(keeper.Value(), subPackage));
    const ObjectHandle unrecorded[] = {keeper.Value()};
    REQUIRE(DestroyActorsRecorded(history, world, unrecorded));
    CHECK(history.UndoCount() == 0 && history.RedoCount() == 1);
    CHECK(tracker.Dirty(subPackage) && !tracker.Dirty(persistentPackage) &&
          !tracker.Dirty(ownerPackage));
    history.SetPackageTracker(nullptr);
}

// 기록 밖 삭제의 이웃 표시(19.3절): 기록 밖 Actor 삭제는 지울 Actor에 붙은 다른 Actor의 Component
// 패키지를, 기록 밖 Component 삭제는 승격한 자식의 패키지를 dirty로 둔다.
TEST(StructuralEdit_UnrecordedDeleteMarksNeighbours) {
    editor::package_tracker_test::TestPackageTracker tracker;
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    TransactionHistory& history = fixture.History();
    auto keeper = world.SpawnActor<EditActor>();
    auto doomed = world.SpawnActor<EditActor>();
    auto owner = world.SpawnActor<EditActor>();
    REQUIRE(keeper && doomed && owner);
    const ObjectHandle doomedRoot = fixture.MakeScene(doomed.Value(), {}, Vec3d(0.0, 0.0, 0.0));
    REQUIRE(!doomedRoot.IsNull() && fixture.SetRoot(doomed.Value(), doomedRoot));
    const ObjectHandle attached =
        fixture.MakeScene(keeper.Value(), doomedRoot, Vec3d(1.0, 0.0, 0.0));
    const ObjectHandle ownerRoot = fixture.MakeScene(owner.Value(), {}, Vec3d(0.0, 0.0, 0.0));
    const ObjectHandle middle = fixture.MakeScene(owner.Value(), ownerRoot, Vec3d(0.0, 1.0, 0.0));
    const ObjectHandle promoted = fixture.MakeScene(owner.Value(), middle, Vec3d(0.0, 0.0, 1.0));
    REQUIRE(!attached.IsNull() && !ownerRoot.IsNull() && !middle.IsNull() && !promoted.IsNull());
    REQUIRE(fixture.SetRoot(owner.Value(), ownerRoot));
    const AssetId attachedPackage = editor::package_tracker_test::TestPackageId(1);
    const AssetId promotedPackage = editor::package_tracker_test::TestPackageId(2);
    REQUIRE(tracker.Open(attachedPackage) && tracker.Open(promotedPackage));
    REQUIRE(tracker.Assign(attached, attachedPackage) && tracker.Assign(promoted, promotedPackage));
    history.SetPackageTracker(&tracker);

    const ObjectHandle actors[] = {doomed.Value()};
    REQUIRE(DestroyActorsRecorded(history, world, actors));
    CHECK(tracker.Dirty(attachedPackage) && !tracker.Dirty(promotedPackage));

    const ObjectHandle components[] = {middle};
    REQUIRE(DestroyComponentsRecorded(history, world, components));
    CHECK(tracker.Dirty(promotedPackage) && fixture.ParentOf(promoted) == ownerRoot);
    history.SetPackageTracker(nullptr);
}

// 부착: 바깥 부모에 붙은 Actor는 지우고 되살리면 다시 붙는다. 바깥 SceneComponent가 붙어 있는
// Actor를 지우면 그것을 떼어 기록하고 undo가 되붙인다(17.11절 c3).
TEST(StructuralEdit_AttachmentRules) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    TransactionHistory& history = fixture.History();
    auto anchor = world.SpawnActor<EditActor>();
    auto rider = world.SpawnActor<EditActor>();
    REQUIRE(anchor && rider);
    auto mount = world.AddComponent<SceneComponent>(anchor.Value());
    auto seat = world.AddComponent<SceneComponent>(rider.Value());
    REQUIRE(mount && seat);
    REQUIRE(world.With<SceneComponent>(seat.Value(), [&](SceneComponent& value) noexcept {
        return value.AttachTo(mount.Value());
    }));
    auto parentOf = [&]() noexcept {
        auto parent = world.With<SceneComponent>(
            seat.Value(), [](SceneComponent& value) noexcept { return value.Parent(); });
        return parent ? parent.Value() : ObjectHandle{};
    };

    {
        TransactionScope scope(history, "Delete Anchor");
        const ObjectHandle roots[] = {anchor.Value()};
        REQUIRE(DestroyActorsRecorded(history, world, roots));
    }

    CHECK(!fixture.IsAlive(anchor.Value()) && parentOf().IsNull());
    REQUIRE(history.Undo());
    CHECK(fixture.IsAlive(anchor.Value()) && parentOf() == mount.Value());
    CHECK(history.UndoCount() == 0);
    {
        TransactionScope scope(history, "Delete Rider");
        const ObjectHandle roots[] = {rider.Value()};
        REQUIRE(DestroyActorsRecorded(history, world, roots));
    }

    REQUIRE(history.Undo());
    CHECK(fixture.IsAlive(seat.Value()) && parentOf() == mount.Value());
}

// 통지 목록: undo·redo 통지가 그 적용에서 되살린·없앤 handle(Actor와 Component)을 싣는다.
TEST(StructuralEdit_EventsListObjects) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    TransactionHistory& history = fixture.History();
    auto actor = world.SpawnActor<EditActor>();
    REQUIRE(actor);
    REQUIRE(world.AddComponent<SceneComponent>(actor.Value()));
    EventProbe probe;
    REQUIRE(history.AddListener(probe));
    {
        TransactionScope scope(history, "Delete");
        const ObjectHandle roots[] = {actor.Value()};
        REQUIRE(DestroyActorsRecorded(history, world, roots));
    }

    REQUIRE(history.Undo());
    CHECK(probe.revived == 2 && probe.removed == 0 && probe.first == actor.Value());
    REQUIRE(history.Redo());
    CHECK(probe.revived == 0 && probe.removed == 2 && probe.first == actor.Value());
    history.RemoveListener(probe);
}

// 스냅샷 예산: 넘으면 다음 Transaction을 열 때 오래된 것부터 버리고 그 hold를 놓는다 — 지운 Actor의
// handle은 그때부터 StaleHandle이다.
TEST(StructuralEdit_SnapshotBudgetEvicts) {
    TransactionLimits limits;
    limits.maxSnapshotBytes = 1;
    Fixture fixture(WorldKind::Editor, limits);
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    TransactionHistory& history = fixture.History();
    auto actor = world.SpawnActor<EditActor>();
    REQUIRE(actor);
    {
        TransactionScope scope(history, "Delete");
        const ObjectHandle roots[] = {actor.Value()};
        REQUIRE(DestroyActorsRecorded(history, world, roots));
    }

    REQUIRE(history.UndoCount() == 1 && history.SnapshotBytes() > 1);
    {
        TransactionScope scope(history, "Add");
        REQUIRE(SpawnActorRecorded<EditActor>(history, world));
    }

    CHECK(history.UndoCount() == 1 && history.SnapshotBytes() == 0);
    CHECK(world.Objects().Stats().heldSlots == 0);
    CHECK(ErrorOf(world.Objects().InspectLifecycle(world.Access(), actor.Value())) ==
          ErrorCode::StaleHandle);
}

// 열린 Transaction이 없으면 기록 없이 연산한다. 빈 목록·중복·파괴 대기는 InvalidArgument다.
TEST(StructuralEdit_WithoutTransactionAndArguments) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    TransactionHistory& history = fixture.History();
    auto spawned = SpawnActorRecorded<EditActor>(history, world);
    REQUIRE(spawned);
    CHECK(history.UndoCount() == 0);
    auto other = world.SpawnActor<EditActor>();
    REQUIRE(other);
    {
        TransactionScope scope(history, "Bad Arguments");
        CHECK(ErrorOf(DestroyActorsRecorded(history, world, {})) == ErrorCode::InvalidArgument);
        const ObjectHandle twice[] = {other.Value(), other.Value()};
        CHECK(ErrorOf(DestroyActorsRecorded(history, world, twice)) == ErrorCode::InvalidArgument);
    }

    const ObjectHandle roots[] = {spawned.Value()};
    REQUIRE(DestroyActorsRecorded(history, world, roots));
    auto state = world.GetActorState(spawned.Value());
    CHECK(history.UndoCount() == 0 && state && state.Value() == ActorState::PendingDestroy);
    {
        TransactionScope scope(history, "Pending");
        CHECK(ErrorOf(DestroyActorsRecorded(history, world, roots)) == ErrorCode::InvalidArgument);
    }
}

// 게임 World는 Unsupported, 다른 Registry의 기록부는 InvalidArgument다.
TEST(StructuralEdit_RefusesGameWorldAndOtherRegistry) {
    Fixture game(WorldKind::Game);
    REQUIRE(game.Start());
    {
        TransactionScope scope(game.History(), "Game");
        CHECK(ErrorOf(SpawnActorRecorded<EditActor>(game.History(), *game.world)) ==
              ErrorCode::Unsupported);
    }

    Fixture editor;
    REQUIRE(editor.Start());
    auto actor = editor.world->SpawnActor<EditActor>();
    REQUIRE(actor);
    {
        TransactionScope scope(game.History(), "Other Registry");
        const ObjectHandle roots[] = {actor.Value()};
        CHECK(ErrorOf(DestroyActorsRecorded(game.History(), *editor.world, roots)) ==
              ErrorCode::InvalidArgument);
    }

    CHECK(editor.IsAlive(actor.Value()));
}

// 다른 Transaction의 참조 기록이 지운 노드를 쥐어도 회수를 막지 않는다(기록부 전체 덮개 — c2 리뷰
// 상 1): 앞 Transaction이 probe 참조를 null로 바꿔 옛 대상(지울 Actor의 Component)을 기록하고, 뒤
// Transaction이 그 Actor를 지우면 슬롯이 붙잡히고 undo·redo가 왕복한다.
TEST(StructuralEdit_OtherTransactionPinDoesNotBlock) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    TransactionHistory& history = fixture.History();
    auto keeper = world.SpawnActor<EditActor>();
    auto doomed = world.SpawnActor<EditActor>();
    REQUIRE(keeper && doomed);
    auto outside = world.AddComponent<ReferenceProbeComponent>(keeper.Value());
    auto part = world.AddComponent<ReferenceProbeComponent>(doomed.Value());
    REQUIRE(outside && part);
    REQUIRE(fixture.Point(outside.Value(), part.Value()));
    {
        TransactionScope scope(history, "Unpoint");
        REQUIRE(fixture.EditPoint(outside.Value(), ObjectHandle{}));
    }

    {
        TransactionScope scope(history, "Delete");
        const ObjectHandle roots[] = {doomed.Value()};
        REQUIRE(DestroyActorsRecorded(history, world, roots));
    }

    CHECK(world.Objects().Stats().heldSlots == 2);
    for (uint32 round = 0; round < 2; ++round) {
        auto undone = history.Undo();
        REQUIRE(undone);
        CHECK(undone.Value().structuralFailed == 0);
        CHECK(fixture.IsAlive(doomed.Value()) && fixture.IsAlive(part.Value()));
        REQUIRE(history.Undo());
        CHECK(fixture.Pointed(outside.Value()) == part.Value());
        REQUIRE(history.Redo());
        CHECK(fixture.Pointed(outside.Value()).IsNull());
        REQUIRE(history.Redo());
        CHECK(!fixture.IsAlive(doomed.Value()) && world.Objects().Stats().heldSlots == 2);
    }
}

// 스냅샷의 강한 import는 "없음" 동안 고정된다(c2 리뷰 상 2): 지운 Actor만 가리키던 장부 밖
// 객체가 회수되지 않아 undo가 같은 참조로 되살린다.
TEST(StructuralEdit_OutsideImportStaysAlive) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    TransactionHistory& history = fixture.History();
    auto doomed = world.SpawnActor<EditActor>();
    REQUIRE(doomed);
    auto probe = world.AddComponent<ReferenceProbeComponent>(doomed.Value());
    REQUIRE(probe);
    ObjectHandle loose{};
    {
        auto made = world.Objects().NewObject<Object>(world.Access(), NativeTypeIdOf<LooseThing>());
        REQUIRE(made);
        loose = made.Value().Handle();
        REQUIRE(fixture.Point(probe.Value(), loose));
    }

    REQUIRE(world.Objects().Collect(world.Access()));
    REQUIRE(fixture.IsAlive(loose));
    {
        TransactionScope scope(history, "Delete");
        const ObjectHandle roots[] = {doomed.Value()};
        REQUIRE(DestroyActorsRecorded(history, world, roots));
    }

    REQUIRE(world.Objects().Collect(world.Access()));
    CHECK(fixture.IsAlive(loose));
    auto undone = history.Undo();
    REQUIRE(undone);
    CHECK(undone.Value().structuralFailed == 0);
    CHECK(fixture.Pointed(probe.Value()) == loose);
    REQUIRE(history.Redo());
    REQUIRE(history.Undo());
    CHECK(fixture.Pointed(probe.Value()) == loose);
}

// 여러 루트 중 일부만 되살리면(그 Level이 없어짐) undo는 단계별 실패이고 되살린 것만 통지된다.
// 구조 단계는 늘 적용되므로 redo가 되살린 것을 다시 지우고 다음 undo가 다시 되살린다(c2 리뷰 중
// 3·4).
TEST(StructuralEdit_PartialRestoreThenRedo) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    TransactionHistory& history = fixture.History();
    auto side = world.CreateLevel("Side");
    REQUIRE(side);
    SpawnParams onSide;
    onSide.level = side.Value();
    auto kept = world.SpawnActor<EditActor>();
    auto lost = world.SpawnActor<EditActor>(onSide);
    REQUIRE(kept && lost);
    EventProbe probe;
    REQUIRE(history.AddListener(probe));
    {
        TransactionScope scope(history, "Delete Both");
        const ObjectHandle roots[] = {kept.Value(), lost.Value()};
        REQUIRE(DestroyActorsRecorded(history, world, roots));
    }

    REQUIRE(world.DestroyLevel(side.Value()));
    REQUIRE(world.Settle());
    for (uint32 round = 0; round < 2; ++round) {
        auto undone = history.Undo();
        REQUIRE(undone);
        CHECK(undone.Value().structuralFailed == 1);
        CHECK(fixture.IsAlive(kept.Value()) && !fixture.IsAlive(lost.Value()));
        CHECK(probe.revived == 1 && probe.first == kept.Value());
        CHECK(history.UndoCount() == 0 && history.RedoCount() == 1);
        auto redone = history.Redo();
        REQUIRE(redone);
        CHECK(redone.Value().structuralFailed == 0);
        CHECK(!fixture.IsAlive(kept.Value()));
        CHECK(probe.removed == 1 && probe.first == kept.Value());
    }

    history.RemoveListener(probe);
}

// Borrow 안(World::With 콜백)의 삭제는 회수할 수 없어 쓰기 전에 Busy다(c2 리뷰 중 6).
TEST(StructuralEdit_RefusesInsideBorrow) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    TransactionHistory& history = fixture.History();
    auto actor = world.SpawnActor<EditActor>();
    REQUIRE(actor);
    {
        TransactionScope scope(history, "Delete Inside");
        const ObjectHandle roots[] = {actor.Value()};
        auto inside = world.With<Actor>(actor.Value(), [&](Actor&) noexcept {
            return ErrorOf(DestroyActorsRecorded(history, world, roots));
        });
        REQUIRE(inside);
        CHECK(inside.Value() == ErrorCode::Busy);
    }

    CHECK(fixture.IsAlive(actor.Value()) && history.UndoCount() == 0);
}

// 되살리기가 실패한 항목 뒤의 같은 Level 항목은 건너뛴다(위치 색인이 어긋난다 — 17.11절 c2
// 재검토): 앞 Actor의 Entity ID를 새 Actor가 차지하면 undo는 아무것도 바꾸지 못해 Failure이고 뒤
// Actor도 없는 채다. 차지한 Actor를 치우면 다음 undo가 둘을 원래 순서로 되살린다.
TEST(StructuralEdit_FailedRestoreSkipsSameLevel) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    TransactionHistory& history = fixture.History();
    auto first = world.SpawnActor<EditActor>();
    auto second = world.SpawnActor<EditActor>();
    REQUIRE(first && second);
    Guid firstGuid;
    REQUIRE(world.With<Actor>(first.Value(),
                              [&](Actor& actor) noexcept { firstGuid = actor.GetEntityGuid(); }));
    {
        TransactionScope scope(history, "Delete Both");
        const ObjectHandle roots[] = {first.Value(), second.Value()};
        REQUIRE(DestroyActorsRecorded(history, world, roots));
    }

    SpawnParams same;
    same.entityGuid = firstGuid;
    auto blocker = world.SpawnActor<EditActor>(same);
    REQUIRE(blocker);
    CHECK(ErrorOf(history.Undo()) == ErrorCode::AlreadyExists);
    CHECK(!fixture.IsAlive(first.Value()) && !fixture.IsAlive(second.Value()));
    CHECK(history.UndoCount() == 1);

    REQUIRE(world.DestroyActor(blocker.Value()));
    REQUIRE(world.Settle());
    REQUIRE(world.Objects().Collect(world.Access()));
    auto undone = history.Undo();
    REQUIRE(undone);
    CHECK(undone.Value().structuralFailed == 0);
    CHECK(fixture.IsAlive(first.Value()) && fixture.IsAlive(second.Value()));
}

// 기록 밖에서 없어진 루트는 건너뛴다(17.11절 c2 재검토): 기록된 Spawn의 Actor를 직접 지우면 undo·
// redo는 그 항목을 건너뛰고 성공한다(바꾼 것 없음).
TEST(StructuralEdit_LostRootIsSkipped) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    TransactionHistory& history = fixture.History();
    ObjectHandle actor{};
    {
        TransactionScope scope(history, "Spawn");
        auto spawned = SpawnActorRecorded<EditActor>(history, world);
        REQUIRE(spawned);
        actor = spawned.Value();
    }

    REQUIRE(world.DestroyActor(actor));
    REQUIRE(world.Settle());
    REQUIRE(world.Objects().Collect(world.Access()));
    EventProbe probe;
    REQUIRE(history.AddListener(probe));
    auto undone = history.Undo();
    REQUIRE(undone);
    CHECK(undone.Value().structuralApplied == 1 && undone.Value().structuralFailed == 0);
    CHECK(probe.removed == 0 && probe.revived == 0);
    auto redone = history.Redo();
    REQUIRE(redone);
    CHECK(redone.Value().structuralFailed == 0 && !fixture.IsAlive(actor));
    history.RemoveListener(probe);
}

// 진행 중 증분 GC cycle(Marking)은 회수 전에 닫는다(17.11절 c2 재검토): 삭제가 슬롯을 붙잡고
// cycle은 Idle이다.
TEST(StructuralEdit_ClosesIncrementalCycle) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    TransactionHistory& history = fixture.History();
    auto actor = world.SpawnActor<EditActor>();
    REQUIRE(actor);
    REQUIRE(world.Objects().BeginCollection(world.Access()));
    REQUIRE(world.Objects().CollectionPhase() == GcPhase::Marking);
    {
        TransactionScope scope(history, "Delete");
        const ObjectHandle roots[] = {actor.Value()};
        REQUIRE(DestroyActorsRecorded(history, world, roots));
    }

    CHECK(world.Objects().CollectionPhase() == GcPhase::Idle);
    CHECK(world.Objects().Stats().heldSlots == 1);
    REQUIRE(history.Undo());
    CHECK(fixture.IsAlive(actor.Value()));
}

// 삭제 도중 hook이 Transaction을 End로 닫으면 기록이 실패한다(17.11절 c2 재검토 중 1): 지운 Actor를
// 되살리고 끊기를 닫힌 Transaction의 기록으로 되돌린 뒤 끊기만 남은 Transaction을 버린다.
TEST(StructuralEdit_HookClosesTransactionDuringDelete) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    TransactionHistory& history = fixture.History();
    auto keeper = world.SpawnActor<EditActor>();
    auto doomed = world.SpawnActor<EditActor>();
    REQUIRE(keeper && doomed);
    auto outside = world.AddComponent<ReferenceProbeComponent>(keeper.Value());
    auto part = world.AddComponent<ReferenceProbeComponent>(doomed.Value());
    REQUIRE(outside && part);
    REQUIRE(world.AddComponent<HookComponent>(doomed.Value()));
    REQUIRE(fixture.Point(outside.Value(), part.Value()));
    auto begun = history.Begin("Delete");
    REQUIRE(begun);
    g_hookClose = HookClose{&history, begun.Value(), false};
    const ObjectHandle roots[] = {doomed.Value()};
    CHECK(ErrorOf(DestroyActorsRecorded(history, world, roots)) == ErrorCode::NotFound);
    REQUIRE(g_hookClose.ran);
    g_hookClose = HookClose{};
    CHECK(fixture.IsAlive(doomed.Value()) && fixture.IsAlive(part.Value()));
    CHECK(fixture.Pointed(outside.Value()) == part.Value());
    CHECK(history.UndoCount() == 0 && history.RedoCount() == 0);
}

// Sweeping·Reclaiming 단계의 증분 cycle은 회수 없이 끝낸 뒤 수집한다(17.11절 c2 재검토 하 4).
TEST(StructuralEdit_ClosesSweepingCycle) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    TransactionHistory& history = fixture.History();
    auto actor = world.SpawnActor<EditActor>();
    REQUIRE(actor);
    ObjectRegistry& objects = world.Objects();
    REQUIRE(objects.BeginCollection(world.Access()));
    while (objects.CollectionPhase() == GcPhase::Marking) {
        REQUIRE(objects.StepCollection(world.Access(), {1, 0}));
    }

    const GcPhase phase = objects.CollectionPhase();
    REQUIRE(phase == GcPhase::Sweeping || phase == GcPhase::Reclaiming);
    {
        TransactionScope scope(history, "Delete");
        const ObjectHandle roots[] = {actor.Value()};
        REQUIRE(DestroyActorsRecorded(history, world, roots));
    }

    CHECK(objects.CollectionPhase() == GcPhase::Idle);
    CHECK(objects.Stats().heldSlots == 1);
    REQUIRE(history.Undo());
    CHECK(fixture.IsAlive(actor.Value()));
}

// 덮던 삭제를 버리면 앞 삭제의 스냅샷 import를 다시 고정한다(17.11절 c2 재검토 중 6): A의 probe가
// B의 Component를 가리키고 A를 지운 뒤 B를 지우면 B의 기록이 그 import를 덮어 A 쪽 고정을 놓는다.
// B 삭제를 되돌리고 새 Transaction이 redo 쪽을 버리면 A 기록이 그 대상을 다시 쥔다(root 하나).
TEST(StructuralEdit_DroppedDeleteRepinsImports) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    TransactionHistory& history = fixture.History();
    auto first = world.SpawnActor<EditActor>();
    auto second = world.SpawnActor<EditActor>();
    REQUIRE(first && second);
    auto probe = world.AddComponent<ReferenceProbeComponent>(first.Value());
    auto target = world.AddComponent<ReferenceProbeComponent>(second.Value());
    REQUIRE(probe && target);
    REQUIRE(fixture.Point(probe.Value(), target.Value()));
    {
        TransactionScope scope(history, "Delete First");
        const ObjectHandle roots[] = {first.Value()};
        REQUIRE(DestroyActorsRecorded(history, world, roots));
    }

    const uint32 pinnedRoots = world.Objects().Stats().roots;
    {
        TransactionScope scope(history, "Delete Second");
        const ObjectHandle roots[] = {second.Value()};
        REQUIRE(DestroyActorsRecorded(history, world, roots));
    }

    CHECK(world.Objects().Stats().roots == pinnedRoots - 1);
    REQUIRE(history.Undo());
    CHECK(world.Objects().Stats().roots == pinnedRoots - 1);
    {
        TransactionScope scope(history, "Other");
        REQUIRE(SpawnActorRecorded<EditActor>(history, world));
    }

    CHECK(world.Objects().Stats().roots == pinnedRoots);
    REQUIRE(history.Undo());
    REQUIRE(history.Undo());
    CHECK(fixture.Pointed(probe.Value()) == target.Value());
}

// 삭제 기록의 루트가 기록 밖에서 파괴 요청만 된 채(정리 전)여도 lost로 건너뛴다(17.11절 c2 재검토
// 하 4): undo 뒤 직접 지우고 정리 전에 redo하면 바꾼 것 없이 성공한다.
TEST(StructuralEdit_LostDeleteRootIsSkipped) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    TransactionHistory& history = fixture.History();
    auto actor = world.SpawnActor<EditActor>();
    REQUIRE(actor);
    {
        TransactionScope scope(history, "Delete");
        const ObjectHandle roots[] = {actor.Value()};
        REQUIRE(DestroyActorsRecorded(history, world, roots));
    }

    REQUIRE(history.Undo());
    REQUIRE(world.DestroyActor(actor.Value()));
    auto redone = history.Redo();
    REQUIRE(redone);
    CHECK(redone.Value().structuralFailed == 0);
    REQUIRE(world.Settle());
    CHECK(!fixture.IsAlive(actor.Value()));
}

// 위치 비교 허용 오차다(KeepWorld 다시 계산의 반올림 — cm).
constexpr double LocationTolerance = 1e-6;

bool Near(const Vec3d& left, const Vec3d& right) noexcept {
    const Vec3d delta = left - right;
    return delta.x * delta.x + delta.y * delta.y + delta.z * delta.z <
           LocationTolerance * LocationTolerance;
}

bool SameList(const Array<ObjectHandle>& left, const Array<ObjectHandle>& right) noexcept {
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

// 기록되는 부착·떼기(17.11절 c3): 부모·socket·상대 Transform이 undo·redo로 정확히 오가고
// KeepWorld가 월드 위치를 지킨다. 이미 그 상태면 기록하지 않는다.
TEST(StructuralEdit_AttachRecordedRoundTrip) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    TransactionHistory& history = fixture.History();
    auto actor = world.SpawnActor<EditActor>();
    REQUIRE(actor);
    const ObjectHandle first = fixture.MakeScene(actor.Value(), {}, Vec3d(100.0, 0.0, 0.0));
    const ObjectHandle second = fixture.MakeScene(actor.Value(), {}, Vec3d(0.0, 200.0, 0.0));
    const ObjectHandle child = fixture.MakeScene(actor.Value(), first, Vec3d(10.0, 20.0, 30.0));
    REQUIRE(!first.IsNull() && !second.IsNull() && !child.IsNull());
    const Vec3d placed = fixture.WorldOf(child);
    {
        TransactionScope scope(history, "Attach");
        REQUIRE(AttachRecorded(history, world, child, second, AttachmentRules::KeepWorldTransform(),
                               "Hand"));
    }

    CHECK(fixture.ParentOf(child) == second && fixture.SocketIs(child, "Hand"));
    CHECK(Near(fixture.WorldOf(child), placed));
    CHECK(history.UndoCount() == 1);
    const Vec3d moved = fixture.RelativeOf(child);
    for (uint32 round = 0; round < 2; ++round) {
        REQUIRE(history.Undo());
        CHECK(fixture.ParentOf(child) == first && fixture.SocketIs(child, ""));
        CHECK(fixture.RelativeOf(child) == Vec3d(10.0, 20.0, 30.0));
        REQUIRE(history.Redo());
        CHECK(fixture.ParentOf(child) == second && fixture.SocketIs(child, "Hand"));
        CHECK(fixture.RelativeOf(child) == moved);
    }

    // 같은 상태는 기록하지 않는다(빈 Transaction은 버린다).
    {
        TransactionScope scope(history, "Same");
        REQUIRE(AttachRecorded(history, world, child, second, AttachmentRules::KeepWorldTransform(),
                               "Hand"));
    }

    CHECK(history.UndoCount() == 1);
    {
        TransactionScope scope(history, "Detach");
        REQUIRE(DetachRecorded(history, world, child));
    }

    CHECK(fixture.ParentOf(child).IsNull() && Near(fixture.WorldOf(child), placed));
    REQUIRE(history.Undo());
    CHECK(fixture.ParentOf(child) == second && fixture.RelativeOf(child) == moved);
    CHECK(ErrorOf(AttachRecorded(history, world, child, actor.Value())) != ErrorCode::None);
}

// Actor 삭제는 붙은 다른 Actor를 KeepWorld로 떼고 undo가 되붙인다(UE UWorld::DestroyActor —
// 17.11절 c3). 삭제한 Actor가 바깥 부모에 붙어 있었어도 undo가 원래 부모·상대 위치로 되붙인다.
TEST(StructuralEdit_ActorDeleteDetachesAttachments) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    TransactionHistory& history = fixture.History();
    auto parentActor = world.SpawnActor<EditActor>();
    auto childActor = world.SpawnActor<EditActor>();
    REQUIRE(parentActor && childActor);
    const ObjectHandle parentRoot =
        fixture.MakeScene(parentActor.Value(), {}, Vec3d(50.0, 0.0, 0.0));
    const ObjectHandle childRoot =
        fixture.MakeScene(childActor.Value(), parentRoot, Vec3d(0.0, 5.0, 0.0));
    REQUIRE(!parentRoot.IsNull() && !childRoot.IsNull());
    REQUIRE(fixture.SetRoot(parentActor.Value(), parentRoot));
    REQUIRE(fixture.SetRoot(childActor.Value(), childRoot));
    const Vec3d placed = fixture.WorldOf(childRoot);
    {
        TransactionScope scope(history, "Delete Parent");
        const ObjectHandle roots[] = {parentActor.Value()};
        REQUIRE(DestroyActorsRecorded(history, world, roots));
    }

    CHECK(fixture.ParentOf(childRoot).IsNull() && Near(fixture.WorldOf(childRoot), placed));
    for (uint32 round = 0; round < 2; ++round) {
        REQUIRE(history.Undo());
        CHECK(fixture.IsAlive(parentRoot) && fixture.ParentOf(childRoot) == parentRoot);
        CHECK(fixture.RelativeOf(childRoot) == Vec3d(0.0, 5.0, 0.0));
        REQUIRE(history.Redo());
        CHECK(fixture.ParentOf(childRoot).IsNull() && Near(fixture.WorldOf(childRoot), placed));
    }

    REQUIRE(history.Undo());
    {
        TransactionScope scope(history, "Delete Child");
        const ObjectHandle roots[] = {childActor.Value()};
        REQUIRE(DestroyActorsRecorded(history, world, roots));
    }

    CHECK(!fixture.IsAlive(childRoot));
    REQUIRE(history.Undo());
    CHECK(fixture.ParentOf(childRoot) == parentRoot);
    CHECK(fixture.RelativeOf(childRoot) == Vec3d(0.0, 5.0, 0.0));
}

// 서로 붙은 두 Actor를 함께 지우면 루트 사이 부착을 떼어 기록하고 undo가 둘을 되살린 뒤 되붙인다.
TEST(StructuralEdit_DeleteAttachedRootsTogether) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    TransactionHistory& history = fixture.History();
    auto parentActor = world.SpawnActor<EditActor>();
    auto childActor = world.SpawnActor<EditActor>();
    REQUIRE(parentActor && childActor);
    const ObjectHandle parentRoot =
        fixture.MakeScene(parentActor.Value(), {}, Vec3d(0.0, 0.0, 9.0));
    const ObjectHandle childRoot =
        fixture.MakeScene(childActor.Value(), parentRoot, Vec3d(1.0, 2.0, 3.0));
    REQUIRE(!parentRoot.IsNull() && !childRoot.IsNull());
    {
        TransactionScope scope(history, "Delete Both");
        const ObjectHandle roots[] = {childActor.Value(), parentActor.Value()};
        REQUIRE(DestroyActorsRecorded(history, world, roots));
    }

    CHECK(!fixture.IsAlive(parentRoot) && !fixture.IsAlive(childRoot));
    for (uint32 round = 0; round < 2; ++round) {
        REQUIRE(history.Undo());
        CHECK(fixture.ParentOf(childRoot) == parentRoot);
        CHECK(fixture.RelativeOf(childRoot) == Vec3d(1.0, 2.0, 3.0));
        REQUIRE(history.Redo());
        CHECK(!fixture.IsAlive(parentRoot) && !fixture.IsAlive(childRoot));
    }
}

// 기록되는 Component 추가(17.11절 c3): undo는 없애고 redo는 같은 handle·Components 위치로 되살린다.
TEST(StructuralEdit_AddComponentRecorded) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    TransactionHistory& history = fixture.History();
    auto actor = world.SpawnActor<EditActor>();
    REQUIRE(actor);
    REQUIRE(world.AddComponent<SceneComponent>(actor.Value()));
    ObjectHandle added{};
    {
        TransactionScope scope(history, "Add");
        auto made = AddComponentRecorded<SceneComponent>(history, world, actor.Value());
        REQUIRE(made);
        added = made.Value();
    }

    REQUIRE(world.AddComponent<SceneComponent>(actor.Value()));
    const Array<ObjectHandle> before = fixture.ComponentsOf(actor.Value());
    REQUIRE(before.Size() == 3 && before[1] == added);
    // 뒤에 더한 Component를 먼저 치워야 undo 위치가 맞는다 — 여기서는 끝 Component를 두고 가운데를
    // 되살리는지 본다.
    for (uint32 round = 0; round < 2; ++round) {
        REQUIRE(history.Undo());
        CHECK(!fixture.IsAlive(added) && fixture.ComponentsOf(actor.Value()).Size() == 2);
        REQUIRE(history.Redo());
        CHECK(SameList(fixture.ComponentsOf(actor.Value()), before));
    }
}

// 추가 사이 hook이 Transaction을 닫으면 기록이 실패하고 Component를 지운다(17.11절 c2 재검토 중 1).
TEST(StructuralEdit_HookClosesTransactionDuringAdd) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    TransactionHistory& history = fixture.History();
    auto actor = world.SpawnActor<EditActor>();
    REQUIRE(actor);
    auto begun = history.Begin("Add");
    REQUIRE(begun);
    g_hookClose = HookClose{&history, begun.Value(), false, true};
    CHECK(ErrorOf(AddComponentRecorded<HookComponent>(history, world, actor.Value())) ==
          ErrorCode::NotFound);
    REQUIRE(g_hookClose.ran);
    g_hookClose = HookClose{};
    REQUIRE(world.Settle());
    CHECK(fixture.ComponentsOf(actor.Value()).IsEmpty() && history.UndoCount() == 0);
}

// 루트 없는 Actor에 더한 SceneComponent는 루트가 된다(17.11절 c3 개정 20, UE AddNewSubobject).
// undo는 루트를 비우고 Component를 없애며, redo는 되살리고 루트를 다시 둔다. 이미 루트가 있거나
// SceneComponent가 아니면 루트를 바꾸지 않고, Transaction 밖이면 기록 없이 루트만 둔다.
TEST(StructuralEdit_AddComponentBecomesRoot) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    TransactionHistory& history = fixture.History();
    const auto rootOf = [&world](ObjectHandle owner) noexcept {
        auto root =
            world.With<Actor>(owner, [](Actor& value) noexcept { return value.RootComponent(); });
        return root ? root.Value() : ObjectHandle{};
    };

    auto actor = world.SpawnActor<EditActor>();
    REQUIRE(actor);
    ObjectHandle plain{};
    ObjectHandle root{};
    ObjectHandle second{};
    {
        TransactionScope scope(history, "Add");
        auto component = AddComponentRecorded<HookComponent>(history, world, actor.Value());
        REQUIRE(component);
        plain = component.Value();
        CHECK(rootOf(actor.Value()).IsNull());
        auto made = AddComponentRecorded<SceneComponent>(history, world, actor.Value());
        REQUIRE(made);
        root = made.Value();
        auto next = AddComponentRecorded<SceneComponent>(history, world, actor.Value());
        REQUIRE(next);
        second = next.Value();
    }

    CHECK(rootOf(actor.Value()) == root);
    for (uint32 round = 0; round < 2; ++round) {
        REQUIRE(history.Undo());
        CHECK(rootOf(actor.Value()).IsNull());
        CHECK(!fixture.IsAlive(plain) && !fixture.IsAlive(root) && !fixture.IsAlive(second));
        REQUIRE(history.Redo());
        CHECK(rootOf(actor.Value()) == root && fixture.IsAlive(second));
    }

    auto bare = world.SpawnActor<EditActor>();
    REQUIRE(bare);
    const usize undoCount = history.UndoCount();
    auto outside = AddComponentRecorded<SceneComponent>(history, world, bare.Value());
    REQUIRE(outside);
    CHECK(rootOf(bare.Value()) == outside.Value() && history.UndoCount() == undoCount);
}

// Component 삭제의 UE 승격(17.11절 c3): EditorOnly 아닌 첫 자식이 지운 Component의 부모로 가고
// 나머지 자식은 그 아래로 간다(KeepWorld). undo는 같은 위치로 되살리고 원래 계층으로 되붙인다.
TEST(StructuralEdit_DestroyComponentPromotesChildren) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    TransactionHistory& history = fixture.History();
    auto actor = world.SpawnActor<EditActor>();
    REQUIRE(actor);
    const ObjectHandle root = fixture.MakeScene(actor.Value(), {}, Vec3d(0.0, 0.0, 0.0));
    const ObjectHandle doomed = fixture.MakeScene(actor.Value(), root, Vec3d(100.0, 0.0, 0.0));
    const ObjectHandle marker =
        fixture.MakeScene<EditorMarkerScene>(actor.Value(), doomed, Vec3d(1.0, 0.0, 0.0));
    const ObjectHandle promoted = fixture.MakeScene(actor.Value(), doomed, Vec3d(0.0, 2.0, 0.0));
    const ObjectHandle other = fixture.MakeScene(actor.Value(), doomed, Vec3d(0.0, 0.0, 3.0));
    REQUIRE(!root.IsNull() && !doomed.IsNull() && !marker.IsNull() && !promoted.IsNull() &&
            !other.IsNull());
    REQUIRE(fixture.SetRoot(actor.Value(), root));
    const Array<ObjectHandle> before = fixture.ComponentsOf(actor.Value());
    const Vec3d markerAt = fixture.WorldOf(marker);
    const Vec3d promotedAt = fixture.WorldOf(promoted);
    const Vec3d otherAt = fixture.WorldOf(other);
    {
        TransactionScope scope(history, "Delete Component");
        const ObjectHandle components[] = {doomed};
        REQUIRE(DestroyComponentsRecorded(history, world, components));
    }

    for (uint32 round = 0; round < 2; ++round) {
        CHECK(!fixture.IsAlive(doomed));
        CHECK(fixture.ParentOf(promoted) == root);
        CHECK(fixture.ParentOf(marker) == promoted && fixture.ParentOf(other) == promoted);
        CHECK(Near(fixture.WorldOf(marker), markerAt) &&
              Near(fixture.WorldOf(promoted), promotedAt) && Near(fixture.WorldOf(other), otherAt));
        REQUIRE(history.Undo());
        CHECK(SameList(fixture.ComponentsOf(actor.Value()), before));
        CHECK(fixture.ParentOf(doomed) == root &&
              fixture.RelativeOf(doomed) == Vec3d(100.0, 0.0, 0.0));
        CHECK(fixture.ParentOf(marker) == doomed && fixture.ParentOf(promoted) == doomed &&
              fixture.ParentOf(other) == doomed);
        CHECK(fixture.RelativeOf(promoted) == Vec3d(0.0, 2.0, 0.0));
        REQUIRE(history.Redo());
    }
}

// 자식 Actor는 기록에 들지 않는다: 부모를 지우면 함께 없어지고, undo가 되살린 컴포넌트가 새로
// 만든다. 컴포넌트에 붙어 있던 다른 Actor는 원래 자리로 돌아온다.
TEST(StructuralEdit_DeleteLeavesChildActorsOut) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    TransactionHistory& history = fixture.History();
    auto actor = world.SpawnActor<EditActor>();
    auto guest = world.SpawnActor<EditActor>();
    REQUIRE(actor && guest);
    const ObjectHandle root = fixture.MakeScene(actor.Value(), {}, Vec3d(0.0, 0.0, 0.0));
    const ObjectHandle mount =
        fixture.MakeScene<ChildActorComponent>(actor.Value(), root, Vec3d(10.0, 0.0, 0.0));
    const ObjectHandle guestRoot = fixture.MakeScene(guest.Value(), {}, Vec3d(0.0, 5.0, 0.0));
    REQUIRE(fixture.SetRoot(actor.Value(), root) && fixture.SetRoot(guest.Value(), guestRoot));
    REQUIRE(world.With<ChildActorComponent>(mount, [](ChildActorComponent& value) noexcept {
        return value.SetChildActorClass(ClassRef<Actor>(ObjectTypeIdOf<SubobjectActor>()));
    }));
    const ObjectHandle child = world.ChildActorOf(mount);
    REQUIRE(!child.IsNull());
    auto childRoot =
        world.With<Actor>(child, [](Actor& value) noexcept { return value.RootComponent(); });
    REQUIRE(childRoot && !childRoot.Value().IsNull());

    // 자식에 붙이면 자식을 만든 컴포넌트에 붙는다.
    {
        TransactionScope scope(history, "Attach");
        REQUIRE(AttachRecorded(history, world, guestRoot, childRoot.Value()));
    }

    CHECK(fixture.ParentOf(guestRoot) == mount);
    const Vec3d guestAt = fixture.WorldOf(guestRoot);

    // 자식은 따로 지우거나 떼거나 고칠 수 없다.
    {
        TransactionScope scope(history, "Refused");
        const ObjectHandle actors[] = {child};
        auto deleted = DestroyActorsRecorded(history, world, actors);
        CHECK(!deleted && deleted.Error() == ErrorCode::Unsupported);
        auto detached = DetachRecorded(history, world, childRoot.Value());
        CHECK(!detached && detached.Error() == ErrorCode::Unsupported);
        auto added = AddComponentRecorded(history, world, child, ObjectTypeIdOf<SceneComponent>());
        CHECK(!added && added.Error() == ErrorCode::Unsupported);
    }

    CHECK(world.ChildActorOf(mount) == child);

    const auto checkDelete = [&](auto&& destroy) noexcept {
        for (uint32 round = 0; round < 2; ++round) {
            const ObjectHandle before = world.ChildActorOf(mount);
            if (round == 0) {
                TransactionScope scope(history, "Delete");
                CHECK(destroy());
            } else {
                CHECK(history.Redo());
            }

            CHECK(!fixture.IsAlive(mount) && !fixture.IsAlive(before));
            CHECK(fixture.IsAlive(guestRoot) && Near(fixture.WorldOf(guestRoot), guestAt));
            CHECK(history.Undo());
            const ObjectHandle after = world.ChildActorOf(mount);
            CHECK(!after.IsNull() && !(after == before));
            CHECK(fixture.ParentOf(guestRoot) == mount);
            CHECK(Near(fixture.WorldOf(guestRoot), guestAt));
        }
    };
    checkDelete([&]() noexcept {
        const ObjectHandle actors[] = {actor.Value()};
        return DestroyActorsRecorded(history, world, actors).IsOk();
    });

    // 컴포넌트를 지우면 붙어 있던 Actor는 없어질 자식이 아니라 컴포넌트의 부모에 붙는다.
    checkDelete([&]() noexcept {
        const ObjectHandle components[] = {mount};
        const bool destroyed = DestroyComponentsRecorded(history, world, components).IsOk();
        CHECK(fixture.ParentOf(guestRoot) == root);
        return destroyed;
    });

    // 코드가 자식의 컴포넌트에 직접 붙인 Actor는 지우기 전에 컴포넌트로 옮겨 기록한다.
    for (uint32 round = 0; round < 2; ++round) {
        auto inner = world.With<Actor>(world.ChildActorOf(mount),
                                       [](Actor& value) noexcept { return value.RootComponent(); });
        REQUIRE(inner && !inner.Value().IsNull());
        REQUIRE(world.With<SceneComponent>(guestRoot, [&inner](SceneComponent& scene) noexcept {
            return scene.AttachTo(inner.Value(), AttachmentRules::KeepWorldTransform());
        }));
        {
            TransactionScope scope(history, "Delete");
            if (round == 0) {
                const ObjectHandle actors[] = {actor.Value()};
                CHECK(DestroyActorsRecorded(history, world, actors));
                CHECK(fixture.ParentOf(guestRoot).IsNull());
            } else {
                const ObjectHandle components[] = {mount};
                CHECK(DestroyComponentsRecorded(history, world, components));
                CHECK(fixture.ParentOf(guestRoot) == root);
            }
        }

        CHECK(Near(fixture.WorldOf(guestRoot), guestAt));
        CHECK(history.Undo());
        CHECK(fixture.ParentOf(guestRoot) == mount);
        CHECK(Near(fixture.WorldOf(guestRoot), guestAt));
    }
}

// 부모와 자식 Component를 함께 지우면 차례로 승격하고 undo가 둘 다 원래 계층으로 되살린다.
TEST(StructuralEdit_DestroyParentAndChildComponents) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    TransactionHistory& history = fixture.History();
    auto actor = world.SpawnActor<EditActor>();
    REQUIRE(actor);
    const ObjectHandle root = fixture.MakeScene(actor.Value(), {}, Vec3d(0.0, 0.0, 0.0));
    const ObjectHandle parent = fixture.MakeScene(actor.Value(), root, Vec3d(10.0, 0.0, 0.0));
    const ObjectHandle child = fixture.MakeScene(actor.Value(), parent, Vec3d(0.0, 10.0, 0.0));
    const ObjectHandle leaf = fixture.MakeScene(actor.Value(), child, Vec3d(0.0, 0.0, 10.0));
    REQUIRE(!root.IsNull() && !parent.IsNull() && !child.IsNull() && !leaf.IsNull());
    REQUIRE(fixture.SetRoot(actor.Value(), root));
    const Array<ObjectHandle> before = fixture.ComponentsOf(actor.Value());
    const Vec3d leafAt = fixture.WorldOf(leaf);
    {
        TransactionScope scope(history, "Delete Two");
        const ObjectHandle components[] = {parent, child};
        REQUIRE(DestroyComponentsRecorded(history, world, components));
    }

    CHECK(!fixture.IsAlive(parent) && !fixture.IsAlive(child));
    CHECK(fixture.ParentOf(leaf) == root && Near(fixture.WorldOf(leaf), leafAt));
    REQUIRE(history.Undo());
    CHECK(SameList(fixture.ComponentsOf(actor.Value()), before));
    CHECK(fixture.ParentOf(parent) == root && fixture.ParentOf(child) == parent &&
          fixture.ParentOf(leaf) == child);
    CHECK(fixture.RelativeOf(leaf) == Vec3d(0.0, 0.0, 10.0));
    REQUIRE(history.Redo());
    CHECK(fixture.ParentOf(leaf) == root);
}

// 루트 Component와 선언 subobject는 지우지 않는다(Unsupported — UE도 Instance Component만).
TEST(StructuralEdit_ComponentDeleteRefusals) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    TransactionHistory& history = fixture.History();
    auto actor = world.SpawnActor<EditActor>();
    auto declared = world.SpawnActor<SubobjectActor>();
    REQUIRE(actor && declared);
    const ObjectHandle root = fixture.MakeScene(actor.Value(), {}, Vec3d(0.0, 0.0, 0.0));
    REQUIRE(!root.IsNull() && fixture.SetRoot(actor.Value(), root));
    auto part = world.With<SubobjectActor>(
        declared.Value(), [](SubobjectActor& value) noexcept { return value.Part(); });
    REQUIRE(part && !part.Value().IsNull());
    TransactionScope scope(history, "Refused");
    const ObjectHandle rootOnly[] = {root};
    CHECK(ErrorOf(DestroyComponentsRecorded(history, world, rootOnly)) == ErrorCode::Unsupported);
    const ObjectHandle partOnly[] = {part.Value()};
    CHECK(ErrorOf(DestroyComponentsRecorded(history, world, partOnly)) == ErrorCode::Unsupported);
    const ObjectHandle extra = fixture.MakeScene(actor.Value(), root, Vec3d(0.0, 0.0, 0.0));
    REQUIRE(!extra.IsNull());
    const ObjectHandle twice[] = {extra, extra};
    CHECK(ErrorOf(DestroyComponentsRecorded(history, world, twice)) == ErrorCode::InvalidArgument);
    CHECK(fixture.IsAlive(root) && fixture.IsAlive(part.Value()));
}

// 부착 되쓰기(SceneComponent::RestoreAttachment)는 열린 Transaction에 값 기록을 남기지 않는다
// (17.11절 c3 리뷰 중 1 — 실패 경로의 되돌리기). 부모·socket·상대 값·자리를 그대로 쓴다.
// ReorderChild는 끝을 넘는 색인을 끝으로, 자식이 아니면 InvalidArgument다.
TEST(StructuralEdit_RestoreAttachmentIsNotRecorded) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    TransactionHistory& history = fixture.History();
    auto actor = world.SpawnActor<EditActor>();
    REQUIRE(actor);
    const ObjectHandle root = fixture.MakeScene(actor.Value(), {}, Vec3d(0.0, 0.0, 0.0));
    const ObjectHandle first = fixture.MakeScene(actor.Value(), root, Vec3d(1.0, 0.0, 0.0));
    const ObjectHandle second = fixture.MakeScene(actor.Value(), root, Vec3d(2.0, 0.0, 0.0));
    REQUIRE(!root.IsNull() && !first.IsNull() && !second.IsNull());
    Transform moved;
    moved.translation = Vec3d(5.0, 6.0, 7.0);
    {
        TransactionScope scope(history, "Restore");
        auto restored = world.With<SceneComponent>(second, [&](SceneComponent& scene) noexcept {
            return scene.RestoreAttachment(root, "Hand", moved, 0);
        });
        REQUIRE(restored);
        auto detached = world.With<SceneComponent>(first, [&](SceneComponent& scene) noexcept {
            return scene.RestoreAttachment({}, "", moved, 0);
        });
        REQUIRE(detached);
    }

    CHECK(history.UndoCount() == 0);
    CHECK(fixture.ChildrenAre(root, {second}) && fixture.SocketIs(second, "Hand"));
    CHECK(fixture.RelativeOf(second) == Vec3d(5.0, 6.0, 7.0) && fixture.ParentOf(first).IsNull());
    {
        TransactionScope scope(history, "Attach Back");
        auto restored = world.With<SceneComponent>(first, [&](SceneComponent& scene) noexcept {
            return scene.RestoreAttachment(root, "", moved, 0);
        });
        REQUIRE(restored);
    }

    CHECK(history.UndoCount() == 0 && fixture.ChildrenAre(root, {first, second}));
    CHECK(fixture.Reorder(root, first, 99) && fixture.ChildrenAre(root, {second, first}));
    CHECK(!fixture.Reorder(root, actor.Value(), 0));
    // 직접 setter도 값 기록이 아니다(구독자 통지만 — 기록부의 값 기록은 EditField 경로다).
    {
        TransactionScope scope(history, "Move");
        Transform elsewhere;
        elsewhere.translation = Vec3d(8.0, 0.0, 0.0);
        auto set = world.With<SceneComponent>(first, [&](SceneComponent& scene) noexcept {
            return scene.SetRelativeTransform(elsewhere);
        });
        REQUIRE(set);
    }

    CHECK(history.UndoCount() == 0);
}

// Component 삭제의 승격은 승격한 자식을 지운 Component의 자리에 넣고(UE AttachChildren.Insert),
// undo·redo가 형제 순서까지 되돌린다(17.11절 c3 리뷰 중 2).
TEST(StructuralEdit_PromotionKeepsSiblingOrder) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    TransactionHistory& history = fixture.History();
    auto actor = world.SpawnActor<EditActor>();
    REQUIRE(actor);
    const ObjectHandle root = fixture.MakeScene(actor.Value(), {}, Vec3d(0.0, 0.0, 0.0));
    const ObjectHandle left = fixture.MakeScene(actor.Value(), root, Vec3d(1.0, 0.0, 0.0));
    const ObjectHandle doomed = fixture.MakeScene(actor.Value(), root, Vec3d(2.0, 0.0, 0.0));
    const ObjectHandle right = fixture.MakeScene(actor.Value(), root, Vec3d(3.0, 0.0, 0.0));
    const ObjectHandle c1 = fixture.MakeScene(actor.Value(), doomed, Vec3d(0.0, 1.0, 0.0));
    const ObjectHandle c2 = fixture.MakeScene(actor.Value(), doomed, Vec3d(0.0, 2.0, 0.0));
    const ObjectHandle c3 = fixture.MakeScene(actor.Value(), doomed, Vec3d(0.0, 3.0, 0.0));
    REQUIRE(!root.IsNull() && !left.IsNull() && !doomed.IsNull() && !right.IsNull() &&
            !c1.IsNull() && !c2.IsNull() && !c3.IsNull());
    REQUIRE(fixture.SetRoot(actor.Value(), root));
    REQUIRE(fixture.ChildrenAre(root, {left, doomed, right}));
    {
        TransactionScope scope(history, "Delete Middle");
        const ObjectHandle components[] = {doomed};
        REQUIRE(DestroyComponentsRecorded(history, world, components));
    }

    for (uint32 round = 0; round < 2; ++round) {
        CHECK(fixture.ChildrenAre(root, {left, c1, right}));
        CHECK(fixture.ChildrenAre(c1, {c2, c3}));
        REQUIRE(history.Undo());
        CHECK(fixture.ChildrenAre(root, {left, doomed, right}));
        CHECK(fixture.ChildrenAre(doomed, {c1, c2, c3}));
        CHECK(fixture.RelativeOf(c2) == Vec3d(0.0, 2.0, 0.0));
        REQUIRE(history.Redo());
    }
}

// Actor 삭제 undo는 바깥 부모 목록의 원래 자리로 되붙이고, 되살린 부분 트리 안 자식 순서(노드
// 순서와 다른 순서)도 되돌린다(17.11절 c3 리뷰 중 2).
TEST(StructuralEdit_ActorDeleteKeepsSiblingOrder) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    TransactionHistory& history = fixture.History();
    auto holder = world.SpawnActor<EditActor>();
    auto doomed = world.SpawnActor<EditActor>();
    REQUIRE(holder && doomed);
    const ObjectHandle anchor = fixture.MakeScene(holder.Value(), {}, Vec3d(0.0, 0.0, 0.0));
    const ObjectHandle before = fixture.MakeScene(holder.Value(), anchor, Vec3d(1.0, 0.0, 0.0));
    const ObjectHandle seat = fixture.MakeScene(doomed.Value(), anchor, Vec3d(2.0, 0.0, 0.0));
    const ObjectHandle after = fixture.MakeScene(holder.Value(), anchor, Vec3d(3.0, 0.0, 0.0));
    const ObjectHandle inner1 = fixture.MakeScene(doomed.Value(), seat, Vec3d(0.0, 1.0, 0.0));
    const ObjectHandle inner2 = fixture.MakeScene(doomed.Value(), seat, Vec3d(0.0, 2.0, 0.0));
    REQUIRE(!anchor.IsNull() && !before.IsNull() && !seat.IsNull() && !after.IsNull() &&
            !inner1.IsNull() && !inner2.IsNull());
    REQUIRE(fixture.SetRoot(holder.Value(), anchor) && fixture.SetRoot(doomed.Value(), seat));
    // 만든 순서와 다른 자식 순서다(되살리기의 노드 순서 링크로는 돌아오지 않는다).
    REQUIRE(fixture.Reorder(seat, inner2, 0) && fixture.ChildrenAre(seat, {inner2, inner1}));
    {
        TransactionScope scope(history, "Delete Seat");
        const ObjectHandle roots[] = {doomed.Value()};
        REQUIRE(DestroyActorsRecorded(history, world, roots));
    }

    for (uint32 round = 0; round < 2; ++round) {
        CHECK(fixture.ChildrenAre(anchor, {before, after}));
        REQUIRE(history.Undo());
        CHECK(fixture.ChildrenAre(anchor, {before, seat, after}));
        CHECK(fixture.ChildrenAre(seat, {inner2, inner1}));
        REQUIRE(history.Redo());
    }
}

// 기록 밖에서 없어진 child·부모의 부착 항목은 Warning 뒤 건너뛴다(17.11절 c3 리뷰 중 3): 잃은
// Actor 루트의 redo·undo와, child를 지운 뒤 AttachRecorded의 undo가 단계 실패 없이 끝난다.
TEST(StructuralEdit_LostAttachmentIsSkipped) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    TransactionHistory& history = fixture.History();
    auto holder = world.SpawnActor<EditActor>();
    auto middle = world.SpawnActor<EditActor>();
    auto rider = world.SpawnActor<EditActor>();
    REQUIRE(holder && middle && rider);
    const ObjectHandle anchor = fixture.MakeScene(holder.Value(), {}, Vec3d(0.0, 0.0, 0.0));
    const ObjectHandle seat = fixture.MakeScene(middle.Value(), anchor, Vec3d(1.0, 0.0, 0.0));
    const ObjectHandle top = fixture.MakeScene(rider.Value(), seat, Vec3d(0.0, 1.0, 0.0));
    REQUIRE(!anchor.IsNull() && !seat.IsNull() && !top.IsNull());
    REQUIRE(fixture.SetRoot(holder.Value(), anchor) && fixture.SetRoot(middle.Value(), seat) &&
            fixture.SetRoot(rider.Value(), top));
    {
        TransactionScope scope(history, "Delete Middle");
        const ObjectHandle roots[] = {middle.Value()};
        REQUIRE(DestroyActorsRecorded(history, world, roots));
    }

    REQUIRE(history.Undo());
    CHECK(fixture.ParentOf(top) == seat);
    REQUIRE(world.DestroyActor(middle.Value()));
    REQUIRE(world.Settle());
    auto redone = history.Redo();
    REQUIRE(redone);
    CHECK(redone.Value().structuralFailed == 0);
    auto undone = history.Undo();
    REQUIRE(undone);
    CHECK(undone.Value().structuralFailed == 0);
    CHECK(fixture.ParentOf(top).IsNull());

    {
        TransactionScope scope(history, "Attach Rider");
        REQUIRE(AttachRecorded(history, world, top, anchor));
    }

    REQUIRE(world.DestroyActor(rider.Value()));
    REQUIRE(world.Settle());
    auto attachUndone = history.Undo();
    REQUIRE(attachUndone);
    CHECK(attachUndone.Value().structuralFailed == 0);
}

// 부모 없는 비루트 Component 삭제는 승격하지 않고 모든 자식을 KeepWorld로 뗀다(UE ensure 실패 경로
// — 17.11절 c3 리뷰 하 5). undo는 원래 순서로 되붙인다.
TEST(StructuralEdit_ParentlessComponentDeleteDetaches) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    TransactionHistory& history = fixture.History();
    auto actor = world.SpawnActor<EditActor>();
    REQUIRE(actor);
    const ObjectHandle root = fixture.MakeScene(actor.Value(), {}, Vec3d(0.0, 0.0, 0.0));
    const ObjectHandle loose = fixture.MakeScene(actor.Value(), {}, Vec3d(50.0, 0.0, 0.0));
    const ObjectHandle k1 = fixture.MakeScene(actor.Value(), loose, Vec3d(0.0, 1.0, 0.0));
    const ObjectHandle k2 = fixture.MakeScene(actor.Value(), loose, Vec3d(0.0, 2.0, 0.0));
    REQUIRE(!root.IsNull() && !loose.IsNull() && !k1.IsNull() && !k2.IsNull());
    REQUIRE(fixture.SetRoot(actor.Value(), root));
    const Vec3d k1At = fixture.WorldOf(k1);
    const Vec3d k2At = fixture.WorldOf(k2);
    {
        TransactionScope scope(history, "Delete Loose");
        const ObjectHandle components[] = {loose};
        REQUIRE(DestroyComponentsRecorded(history, world, components));
    }

    CHECK(fixture.ParentOf(k1).IsNull() && fixture.ParentOf(k2).IsNull());
    CHECK(Near(fixture.WorldOf(k1), k1At) && Near(fixture.WorldOf(k2), k2At));
    REQUIRE(history.Undo());
    CHECK(fixture.ChildrenAre(loose, {k1, k2}));
    CHECK(fixture.RelativeOf(k2) == Vec3d(0.0, 2.0, 0.0));
}

// native 편집 데이터 되살리기 실패 로그를 센다(40장 40.6절 3 — 항목 Error와 블록 Error).
class NativeRestoreLogSink final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.level != LogLevel::Error) {
            return Result<void>::Success();
        }

        entryErrors +=
            event.messageTemplate ==
                    StringView("Native edit data of {Kind} #{Slot} could not be restored ({Error})")
                ? 1u
                : 0u;
        blockErrors += event.category == StringView("Object.NativeEditData") ? 1u : 0u;
        return Result<void>::Success();
    }

    Result<void> Flush() noexcept override {
        return Result<void>::Success();
    }

    uint32 entryErrors = 0;
    uint32 blockErrors = 0;
};

bool SetNativePayload(World& world, ObjectHandle component, Span<const uint8> bytes) noexcept {
    auto set =
        world.With<NativePayloadComponent>(component, [&](NativePayloadComponent& value) noexcept {
            value.payload.Clear();
            return value.payload.TryAppend(bytes);
        });
    return set.IsOk();
}

bool NativePayloadIs(World& world, ObjectHandle component, Span<const uint8> bytes) noexcept {
    auto same =
        world.With<NativePayloadComponent>(component, [&](NativePayloadComponent& value) noexcept {
            const Span<const uint8> payload = value.payload.View();
            if (payload.Size() != bytes.Size()) {
                return false;
            }

            for (usize index = 0; index < bytes.Size(); ++index) {
                if (payload[index] != bytes[index]) {
                    return false;
                }
            }

            return true;
        });
    return same && same.Value();
}

// Actor 삭제 → undo → redo → undo에서 리플렉션 밖 데이터(native 편집 데이터 — 40장 40.6절 NP1)가
// 그대로 돌아오고, 스냅샷 크기에 블록이 들어간다.
TEST(StructuralEdit_NativeEditDataSurvivesActorDelete) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    TransactionHistory& history = fixture.History();
    auto actor = world.SpawnActor<EditActor>();
    REQUIRE(actor);
    auto native = world.AddComponent<NativePayloadComponent>(actor.Value());
    auto plain = world.AddComponent<SceneComponent>(actor.Value());
    REQUIRE(native && plain);
    const uint8 bytes[] = {5, 6, 7};
    REQUIRE(SetNativePayload(world, native.Value(), bytes));
    {
        TransactionScope scope(history, "Delete");
        const ObjectHandle doomed[] = {actor.Value()};
        REQUIRE(DestroyActorsRecorded(history, world, doomed));
    }

    // 블록 머리 8 + 레코드(색인·이름 길이·데이터 길이 12 + 이름 + 판 byte 1 + payload 3)보다 크다.
    CHECK(history.SnapshotBytes() > 8 + 12 + 1 + sizeof(bytes));
    for (uint32 round = 0; round < 2; ++round) {
        REQUIRE(history.Undo());
        CHECK(fixture.IsAlive(native.Value()) && fixture.IsAlive(plain.Value()));
        CHECK(NativePayloadIs(world, native.Value(), bytes));
        REQUIRE(history.Redo());
        CHECK(!fixture.IsAlive(native.Value()));
    }

    REQUIRE(history.Undo());
    CHECK(NativePayloadIs(world, native.Value(), bytes));
}

// Component 삭제 → undo에서도 native 편집 데이터가 그대로 돌아온다.
TEST(StructuralEdit_NativeEditDataSurvivesComponentDelete) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    TransactionHistory& history = fixture.History();
    auto actor = world.SpawnActor<EditActor>();
    REQUIRE(actor);
    auto native = world.AddComponent<NativePayloadComponent>(actor.Value());
    REQUIRE(native);
    const uint8 bytes[] = {1, 0, 9, 8};
    REQUIRE(SetNativePayload(world, native.Value(), bytes));
    {
        TransactionScope scope(history, "Delete Component");
        const ObjectHandle components[] = {native.Value()};
        REQUIRE(DestroyComponentsRecorded(history, world, components));
    }

    CHECK(!fixture.IsAlive(native.Value()));
    REQUIRE(history.Undo());
    CHECK(fixture.IsAlive(native.Value()));
    CHECK(NativePayloadIs(world, native.Value(), bytes));
    REQUIRE(history.Redo());
    REQUIRE(history.Undo());
    CHECK(NativePayloadIs(world, native.Value(), bytes));
}

// native 편집 데이터 실패 로그를 잡는 Manual LogSystem이다(시험 하나 동안 설치).
struct NativeRestoreLogs {
    NativeRestoreLogs() noexcept : logs(allocator, MakeConfig()) {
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

    SystemAllocator allocator;
    NativeRestoreLogSink sink;
    LogSystem logs;
};

bool SetNativeFailWrite(World& world, ObjectHandle component, ErrorCode error) noexcept {
    auto set = world.With<NativePayloadComponent>(
        component, [&](NativePayloadComponent& value) noexcept { value.failWrite = error; });
    return set.IsOk();
}

// read hook이 불린 수와 마지막 호출 때 이미 등록되어 있었는지, 지금 등록되어 있는지다.
struct NativeReadState {
    uint32 reads = 0;
    bool readWhileRegistered = false;
    bool registered = false;
};

NativeReadState ReadStateOf(World& world, ObjectHandle component) noexcept {
    NativeReadState state;
    auto read =
        world.With<NativePayloadComponent>(component, [&](NativePayloadComponent& value) noexcept {
            state.reads = value.reads;
            state.readWhileRegistered = value.readWhileRegistered;
            state.registered = value.IsRegistered();
        });
    return read.IsOk() ? state : NativeReadState{};
}

// read hook이 실패하면 구조 실패가 아니라 native 실패 하나(CorruptData)다. Error(항목·블록)를
// 남기고 객체는 되살아나며 native 상태만 형이 정한 빈 상태다(40장 40.6절 3 개정 7).
TEST(StructuralEdit_NativeEditDataReadFailureReportsNativeData) {
    NativeRestoreLogs capture;
    REQUIRE(capture.Start());
    LogInstallScope installed(capture.logs);

    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    TransactionHistory& history = fixture.History();
    auto actor = world.SpawnActor<EditActor>();
    REQUIRE(actor);
    auto native = world.AddComponent<NativePayloadComponent>(actor.Value());
    REQUIRE(native);
    const uint8 poisoned[] = {world_fixture::NativePayloadPoison, 2};
    REQUIRE(SetNativePayload(world, native.Value(), poisoned));
    {
        TransactionScope scope(history, "Delete");
        const ObjectHandle doomed[] = {actor.Value()};
        REQUIRE(DestroyActorsRecorded(history, world, doomed));
    }

    auto undone = history.Undo();
    REQUIRE(undone);
    CHECK(undone.Value().structuralFailed == 0);
    CHECK(undone.Value().structuralError == ErrorCode::None);
    CHECK(undone.Value().nativeDataFailed == 1);
    CHECK(undone.Value().nativeDataError == ErrorCode::CorruptData);
    CHECK(fixture.IsAlive(actor.Value()) && fixture.IsAlive(native.Value()));
    CHECK(NativePayloadIs(world, native.Value(), {}));
    capture.logs.Pump();
    CHECK(capture.sink.entryErrors == 1);
    CHECK(capture.sink.blockErrors == 1);

    // 되살린 항목은 다음 적용에서 다시 세지 않는다(redo는 지우기만 한다).
    auto redone = history.Redo();
    REQUIRE(redone);
    CHECK(redone.Value().nativeDataFailed == 0);
}

// Cancel이 되살린 객체의 native 읽기가 실패해도 구조 실패가 아니라 닫힌 Transaction을 남기지
// 않는다(15.5절 — 구조 실패만 기록을 남긴다).
TEST(StructuralEdit_NativeEditDataReadFailureOnCancelLeavesNoTransaction) {
    NativeRestoreLogs capture;
    REQUIRE(capture.Start());
    LogInstallScope installed(capture.logs);

    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    TransactionHistory& history = fixture.History();
    auto actor = world.SpawnActor<EditActor>();
    REQUIRE(actor);
    auto native = world.AddComponent<NativePayloadComponent>(actor.Value());
    REQUIRE(native);
    const uint8 poisoned[] = {world_fixture::NativePayloadPoison};
    REQUIRE(SetNativePayload(world, native.Value(), poisoned));
    const usize before = history.UndoCount();
    {
        TransactionScope scope(history, "Delete");
        const ObjectHandle doomed[] = {actor.Value()};
        REQUIRE(DestroyActorsRecorded(history, world, doomed));
        auto canceled = scope.Cancel();
        REQUIRE(canceled);
        CHECK(canceled.Value().structuralFailed == 0);
        CHECK(canceled.Value().nativeDataFailed == 1);
        CHECK(canceled.Value().nativeDataError == ErrorCode::CorruptData);
    }

    CHECK(history.UndoCount() == before);
    CHECK(!history.IsOpen());
    CHECK(fixture.IsAlive(actor.Value()) && fixture.IsAlive(native.Value()));
    capture.logs.Pump();
    CHECK(capture.sink.entryErrors == 1);
}

// write hook이 실패하면 삭제가 실패하고 아무것도 지우지 않는다(스냅샷은 지우기 전 — 40.6절 3).
TEST(StructuralEdit_NativeEditDataWriteFailureFailsDelete) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    TransactionHistory& history = fixture.History();
    auto actor = world.SpawnActor<EditActor>();
    REQUIRE(actor);
    auto native = world.AddComponent<NativePayloadComponent>(actor.Value());
    auto plain = world.AddComponent<SceneComponent>(actor.Value());
    REQUIRE(native && plain);
    REQUIRE(SetNativeFailWrite(world, native.Value(), ErrorCode::OutOfMemory));
    const usize before = history.UndoCount();
    {
        TransactionScope scope(history, "Delete");
        const ObjectHandle doomed[] = {actor.Value()};
        auto destroyed = DestroyActorsRecorded(history, world, doomed);
        CHECK(!destroyed);
    }

    CHECK(fixture.IsAlive(actor.Value()) && fixture.IsAlive(native.Value()) &&
          fixture.IsAlive(plain.Value()));
    CHECK(history.UndoCount() == before);
    {
        TransactionScope scope(history, "Delete Component");
        const ObjectHandle components[] = {native.Value()};
        auto destroyed = DestroyComponentsRecorded(history, world, components);
        CHECK(!destroyed);
    }

    CHECK(fixture.IsAlive(native.Value()));
    CHECK(history.UndoCount() == before);
}

// read hook은 로드 뒤·World 등록 전에 불린다(40.6절 3 — UE PreEditUndo → Serialize →
// PostEditUndo). 되살린 뒤에는 등록되어 있다.
TEST(StructuralEdit_NativeEditDataReadsBeforeRegistration) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    TransactionHistory& history = fixture.History();
    auto actor = world.SpawnActor<EditActor>();
    REQUIRE(actor);
    auto native = world.AddComponent<NativePayloadComponent>(actor.Value());
    REQUIRE(native);
    const uint8 bytes[] = {4};
    REQUIRE(SetNativePayload(world, native.Value(), bytes));
    REQUIRE(ReadStateOf(world, native.Value()).registered);
    {
        TransactionScope scope(history, "Delete Component");
        const ObjectHandle components[] = {native.Value()};
        REQUIRE(DestroyComponentsRecorded(history, world, components));
    }

    // 되살린 객체는 새로 만든 것이라 read 수는 1부터다.
    REQUIRE(history.Undo());
    NativeReadState state = ReadStateOf(world, native.Value());
    CHECK(state.reads == 1 && !state.readWhileRegistered && state.registered);
    {
        TransactionScope scope(history, "Delete");
        const ObjectHandle doomed[] = {actor.Value()};
        REQUIRE(DestroyActorsRecorded(history, world, doomed));
    }

    REQUIRE(history.Undo());
    state = ReadStateOf(world, native.Value());
    CHECK(state.reads == 1 && !state.readWhileRegistered && state.registered);
    CHECK(NativePayloadIs(world, native.Value(), bytes));
}

// Spawn 기록: undo가 지운 Actor를 redo가 되살릴 때도 native 편집 데이터가 돌아온다.
TEST(StructuralEdit_NativeEditDataSurvivesSpawnUndoRedo) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    TransactionHistory& history = fixture.History();
    ObjectHandle actor{};
    ObjectHandle native{};
    const uint8 bytes[] = {3, 1, 4, 1, 5};
    {
        TransactionScope scope(history, "Add Actor");
        auto spawned = SpawnActorRecorded<EditActor>(history, world);
        REQUIRE(spawned);
        actor = spawned.Value();
        auto added = world.AddComponent<NativePayloadComponent>(actor);
        REQUIRE(added);
        native = added.Value();
    }

    REQUIRE(SetNativePayload(world, native, bytes));
    for (uint32 round = 0; round < 2; ++round) {
        REQUIRE(history.Undo());
        CHECK(!fixture.IsAlive(actor) && !fixture.IsAlive(native));
        auto redone = history.Redo();
        REQUIRE(redone);
        CHECK(redone.Value().nativeDataFailed == 0);
        CHECK(fixture.IsAlive(actor) && fixture.IsAlive(native));
        CHECK(NativePayloadIs(world, native, bytes));
    }
}

// 스냅샷 크기는 native 블록을 그대로 센다: payload만 다른 두 삭제의 차이가 payload 차이다.
usize SnapshotBytesWithPayload(usize payloadBytes) noexcept {
    Fixture fixture;
    if (!fixture.Start()) {
        return 0;
    }

    World& world = *fixture.world;
    TransactionHistory& history = fixture.History();
    auto actor = world.SpawnActor<EditActor>();
    if (!actor) {
        return 0;
    }

    auto native = world.AddComponent<NativePayloadComponent>(actor.Value());
    if (!native) {
        return 0;
    }

    SystemAllocator allocator;
    Array<uint8> payload(allocator);
    for (usize index = 0; index < payloadBytes; ++index) {
        if (!payload.TryPushBack(static_cast<uint8>(index))) {
            return 0;
        }
    }

    if (!SetNativePayload(world, native.Value(), payload.View())) {
        return 0;
    }

    {
        TransactionScope scope(history, "Delete");
        const ObjectHandle doomed[] = {actor.Value()};
        if (!DestroyActorsRecorded(history, world, doomed)) {
            return 0;
        }
    }

    return history.SnapshotBytes();
}

// Actor 하나의 객체가 그래프의 기본 한도(4096)를 넘는다. region이 없는 큰 지형이 이렇다.
TEST(StructuralEdit_ActorOverDefaultGraphLimit) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    TransactionHistory& history = fixture.History();
    constexpr usize Parts = 5000;
    auto spawned = world.SpawnActor<EditActor>();
    REQUIRE(spawned);
    const ObjectHandle actor = spawned.Value();
    ObjectHandle last{};
    for (usize index = 0; index < Parts; ++index) {
        auto part = world.AddComponent<SceneComponent>(actor);
        REQUIRE(part);
        last = part.Value();
    }

    {
        TransactionScope scope(history, "Delete");
        const ObjectHandle doomed[] = {actor};
        REQUIRE(DestroyActorsRecorded(history, world, doomed));
    }

    CHECK(!fixture.IsAlive(actor));
    REQUIRE(history.Undo());
    CHECK(fixture.IsAlive(actor) && fixture.IsAlive(last));
    REQUIRE(history.Redo());
    CHECK(!fixture.IsAlive(actor) && !fixture.IsAlive(last));
    REQUIRE(history.Undo());
    CHECK(fixture.IsAlive(last));
}

TEST(StructuralEdit_NativeEditDataCountsInSnapshotBytes) {
    constexpr usize LargePayloadBytes = 4096;
    const usize empty = SnapshotBytesWithPayload(0);
    const usize large = SnapshotBytesWithPayload(LargePayloadBytes);
    REQUIRE(empty != 0 && large != 0);
    CHECK(large - empty == LargePayloadBytes);
}

} // namespace structural_edit_tests_file

#endif
