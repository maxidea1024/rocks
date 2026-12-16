#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorBackend/RegistryEditing.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <EditorBackend/WorldEditing/StructuralEdits.h>
#include <Object/EditObjects.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Level.generated.h>
#include <World/World.h>
#include <WorldTestFixtures/EditorOnlyFixture.generated.h>
#include <WorldTestFixtures/NativeEditDataFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// 일반 하위 객체 구조 기록 시험이다(Docs/Design/RocksStrata/40-PeerRequests.ko.md 40.13절 SO1 —
// 지형 TNR20): NewSubobjectRecorded·DestroySubobjectsRecorded의 undo·redo 왕복(같은 handle·이름·
// Outer·필드·부가 byte), Discard라 CollectInners(레벨 저장)에 없음, 있음 고정(목록에서 뺀 동안·같은
// 적용 안 회수·다른 기록이 되살린 뒤), 거부, 열린 Transaction 없음.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace subobject_edit_tests_file {

using editor::DestroyActorsRecorded;
using editor::DestroySubobjectsRecorded;
using editor::NewSubobjectRecorded;
using editor::RegistryEditing;
using editor::TransactionEvent;
using editor::TransactionEventKind;
using editor::TransactionHistory;
using editor::TransactionListener;
using editor::TransactionScope;
using world_fixture::NativePayloadObject;
using world_fixture::ReferenceProbeComponent;

namespace {

constexpr double SubobjectFrameSeconds = 1.0 / 60.0;

class SubobjectHostActor final : public Actor {
    ROCKS_NATIVE_TYPE(SubobjectHostActor, Actor, 0x4d7a19e3b25c08f6ull, 0xe18b03c6f2a59d47ull)

public:
    explicit SubobjectHostActor(Allocator& allocator) noexcept : Actor(allocator) {
    }
};

template <class T>
ErrorCode SubobjectErrorOf(const Result<T>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
}

// 편집 World 하나와 그 Registry의 편집 기반이다(소멸: 편집 기반 → World → 등록). 각 시험은
// Actor 하나와 그 ReferenceProbeComponent(하위 객체의 Outer이자 strong 필드로 잇는 주인)를 쓴다.
struct SubobjectFixture {
    SubobjectFixture() noexcept : types(allocator), modules(types, allocator) {
        registered = RegisterWorldTypes(modules).IsOk() &&
                     generated::WorldTestFixtures::RegisterModuleTypes(modules).IsOk();
        auto token = RegisterNativeClass<SubobjectHostActor>(types);
        registered = registered && token.IsOk();
        if (token) {
            actorToken = token.Value();
            hasToken = true;
        }

        WorldDesc desc;
        desc.name = "SubobjectEdit";
        desc.context = {0x53424f45ull, 1u};
        desc.timeStep = {SubobjectFrameSeconds, 0.25, 8};
        desc.kind = WorldKind::Editor;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (!created) {
            return;
        }

        world = Move(created.Value());
        auto made = UniquePtr<RegistryEditing>::TryMake(allocator, allocator, world->Objects(),
                                                        world->Access());
        if (made) {
            editing = Move(made.Value());
        }
    }

    ~SubobjectFixture() {
        editing.Reset();
        world.Reset();
        if (hasToken) {
            CHECK(types.Unregister(actorToken).IsOk());
        }

        CHECK(modules.Unregister().IsOk());
    }

    // World를 시작하고 Actor·probe를 만든다.
    bool Start() noexcept {
        if (!registered || !world || !editing || !world->Initialize() || !editing->Start()) {
            return false;
        }

        auto spawned = world->SpawnActor<SubobjectHostActor>();
        if (!spawned) {
            return false;
        }

        actor = spawned.Value();
        auto added = world->AddComponent<ReferenceProbeComponent>(actor);
        if (!added) {
            return false;
        }

        probe = added.Value();
        return true;
    }

    TransactionHistory& History() noexcept {
        return editing->History();
    }

    ObjectRegistry& Objects() noexcept {
        return world->Objects();
    }

    bool IsAlive(ObjectHandle handle) noexcept {
        auto state = Objects().InspectLifecycle(world->Access(), handle);
        return state && state.Value() == ObjectLifecycle::Alive;
    }

    bool Collect() noexcept {
        return Objects().Collect(world->Access()).IsOk();
    }

    // 기록 없이 하위 객체를 만든다(Registry 직접 — 준비). 돌려준 RootRef를 놓기 전에 잇는다.
    RootRef<Object> MakeLoose(ObjectHandle outer, StringView name) noexcept {
        ObjectAccessScope scope(world->Access());
        auto made = Objects().NewObject<Object>(world->Access(), TypeIdOf<NativePayloadObject>(),
                                                outer, name);
        return made ? Move(made.Value()) : RootRef<Object>();
    }

    // probe의 strong 참조를 기록 없이 target으로 둔다.
    bool Point(ObjectHandle owner, ObjectHandle target) noexcept {
        auto set = world->With<ReferenceProbeComponent>(
            owner, [&](ReferenceProbeComponent& value) noexcept {
                return Objects().SetReference(world->Access(), owner, value.strong, target);
            });
        return set.IsOk();
    }

    // probe의 strong 참조를 기록되는 편집으로 target으로 바꾼다.
    bool EditPoint(ObjectHandle owner, ObjectHandle target) noexcept {
        auto lease = types.Acquire(TypeIdOf<ReferenceProbeComponent>());
        PropertyPathBuffer path;
        if (!lease || !ParsePropertyPath(lease.Value(), StringView("strong"), path)) {
            return false;
        }

        FieldValue field(allocator);
        field.kind = ValueKind::ObjectReference;
        field.reference = target;
        const ObjectHandle objects[] = {owner};
        auto edited = EditField(Objects(), world->Access(), objects, path.View(), field,
                                EditChangeKind::Committed, EditOrigin::User);
        return edited && edited.Value().written == 1;
    }

    ObjectHandle Pointed(ObjectHandle owner) noexcept {
        auto read = world->With<ReferenceProbeComponent>(
            owner, [](ReferenceProbeComponent& value) noexcept { return value.strong.Handle(); });
        return read ? read.Value() : ObjectHandle{};
    }

    // outer의 Inner 목록(레벨 저장이 모으는 집합 — LevelSaveChecks CollectInners)에 object가
    // 있는지다.
    bool InnersHave(ObjectHandle outer, ObjectHandle object) noexcept {
        Array<ObjectHandle> inners(allocator);
        if (!Objects().CollectInners(world->Access(), outer, InnerOrder::DepthFirst, inners)) {
            return false;
        }

        for (const ObjectHandle inner : inners) {
            if (inner == object) {
                return true;
            }
        }

        return false;
    }

    ObjectHandle Child(ObjectHandle outer, StringView name) noexcept {
        auto found = Objects().FindChild(world->Access(), outer, name);
        return found ? found.Value() : ObjectHandle{};
    }

    ObjectHandle OuterOf(ObjectHandle object) noexcept {
        auto outer = Objects().GetOuter(world->Access(), object);
        return outer ? outer.Value() : ObjectHandle{};
    }

    bool SetPayload(ObjectHandle object, int32 level, Span<const uint8> bytes) noexcept {
        auto set =
            world->With<NativePayloadObject>(object, [&](NativePayloadObject& value) noexcept {
                value.level = level;
                value.payload.Clear();
                return value.payload.TryAppend(bytes);
            });
        return set.IsOk();
    }

    bool PayloadIs(ObjectHandle object, int32 level, Span<const uint8> bytes) noexcept {
        auto same =
            world->With<NativePayloadObject>(object, [&](NativePayloadObject& value) noexcept {
                const Span<const uint8> payload = value.payload.View();
                if (value.level != level || payload.Size() != bytes.Size()) {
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

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    TypeRegistrationToken actorToken;
    bool hasToken = false;
    bool registered = false;
    UniquePtr<World> world;
    UniquePtr<RegistryEditing> editing;
    ObjectHandle actor{};
    ObjectHandle probe{};
};

// 기록 없는 변경 통지 수를 센다.
class SubobjectUnrecordedProbe final : public TransactionListener {
public:
    void OnTransactionEvent(const TransactionEvent& event) noexcept override {
        unrecorded += event.kind == TransactionEventKind::Unrecorded ? 1u : 0u;
    }

    uint32 unrecorded = 0;
};

} // namespace

// 생성 기록: undo가 없애 이름·Inner 목록에서 빼고 슬롯을 붙잡고, redo가 같은 handle·이름·Outer로
// 되살리며 같은 Transaction의 목록 넣기와 함께 왕복한다(여러 번).
TEST(SubobjectEdit_CreateUndoRedoKeepsHandle) {
    SubobjectFixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    TransactionHistory& history = fixture.History();
    ObjectHandle layer;
    {
        TransactionScope scope(history, "Create Layer");
        auto created =
            NewSubobjectRecorded<NativePayloadObject>(history, world, fixture.probe, "Layer");
        REQUIRE(created);
        layer = created.Value();
        // 잇기 전 회수에도 산다(있음 고정 — 40.13절 3).
        REQUIRE(fixture.Collect());
        CHECK(fixture.IsAlive(layer));
        REQUIRE(fixture.EditPoint(fixture.probe, layer));
    }

    CHECK(history.UndoCount() == 1);
    CHECK(fixture.Child(fixture.probe, "Layer") == layer);
    for (uint32 round = 0; round < 2; ++round) {
        auto undone = history.Undo();
        REQUIRE(undone);
        CHECK(undone.Value().structuralFailed == 0);
        CHECK(!fixture.IsAlive(layer));
        CHECK(fixture.Pointed(fixture.probe).IsNull());
        CHECK(fixture.Child(fixture.probe, "Layer").IsNull());
        CHECK(!fixture.InnersHave(fixture.probe, layer));
        CHECK(fixture.Objects().Stats().heldSlots == 1);
        auto redone = history.Redo();
        REQUIRE(redone);
        CHECK(redone.Value().structuralFailed == 0);
        CHECK(fixture.IsAlive(layer));
        CHECK(fixture.Pointed(fixture.probe) == layer);
        CHECK(fixture.Child(fixture.probe, "Layer") == layer);
        CHECK(fixture.OuterOf(layer) == fixture.probe);
        CHECK(fixture.InnersHave(fixture.probe, layer));
    }
}

// 삭제 기록: 목록에서 뺀 뒤 지우면 Inner 목록(레벨 저장)·이름에서 빠지고, undo가 같은 handle·Outer·
// 필드 값·부가 byte(NP1)·목록으로 되살리며, redo가 다시 지운다.
TEST(SubobjectEdit_DeleteUndoRestoresOuterFieldsAndNativeData) {
    SubobjectFixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    TransactionHistory& history = fixture.History();
    RootRef<Object> loose = fixture.MakeLoose(fixture.probe, "Layer");
    REQUIRE(loose.IsValid());
    const ObjectHandle layer = loose.Handle();
    const uint8 bytes[] = {4, 0, 2, 7};
    REQUIRE(fixture.SetPayload(layer, 7, bytes));
    REQUIRE(fixture.Point(fixture.probe, layer));
    loose.Reset();
    {
        TransactionScope scope(history, "Delete Layer");
        REQUIRE(fixture.EditPoint(fixture.probe, ObjectHandle{}));
        const ObjectHandle layers[] = {layer};
        REQUIRE(DestroySubobjectsRecorded(history, world, layers));
    }

    CHECK(!fixture.IsAlive(layer));
    CHECK(!fixture.InnersHave(fixture.probe, layer));
    CHECK(fixture.Child(fixture.probe, "Layer").IsNull());
    CHECK(fixture.Objects().Stats().heldSlots == 1);
    for (uint32 round = 0; round < 2; ++round) {
        auto undone = history.Undo();
        REQUIRE(undone);
        CHECK(undone.Value().structuralFailed == 0);
        CHECK(undone.Value().nativeDataFailed == 0);
        CHECK(fixture.IsAlive(layer));
        CHECK(fixture.OuterOf(layer) == fixture.probe);
        CHECK(fixture.Child(fixture.probe, "Layer") == layer);
        CHECK(fixture.Pointed(fixture.probe) == layer);
        CHECK(fixture.PayloadIs(layer, 7, bytes));
        REQUIRE(history.Redo());
        CHECK(!fixture.IsAlive(layer));
        CHECK(fixture.Pointed(fixture.probe).IsNull());
        CHECK(!fixture.InnersHave(fixture.probe, layer));
    }
}

// 남은 강한 참조는 끊기가 null로 기록한다(목록 빼기 없이 지움): undo가 참조까지 되돌린다.
TEST(SubobjectEdit_DeleteCutsRemainingReferences) {
    SubobjectFixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    TransactionHistory& history = fixture.History();
    RootRef<Object> loose = fixture.MakeLoose(fixture.probe, "Layer");
    REQUIRE(loose.IsValid());
    const ObjectHandle layer = loose.Handle();
    REQUIRE(fixture.Point(fixture.probe, layer));
    loose.Reset();
    {
        TransactionScope scope(history, "Delete Layer");
        const ObjectHandle layers[] = {layer};
        REQUIRE(DestroySubobjectsRecorded(history, world, layers));
    }

    CHECK(!fixture.IsAlive(layer));
    CHECK(fixture.Pointed(fixture.probe).IsNull());
    REQUIRE(history.Undo());
    CHECK(fixture.IsAlive(layer));
    CHECK(fixture.Pointed(fixture.probe) == layer);
}

// 있음 고정: 생성·넣기 뒤 다른 Transaction이 목록에서 빼기만 해도(삭제 아님) 회수되지 않고, undo가
// 같은 handle을 되넣는다(그 값 기록의 고정은 덮개라 빠진다 — 기록이 쥔다).
TEST(SubobjectEdit_PresentPinKeepsUnlinkedObject) {
    SubobjectFixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    TransactionHistory& history = fixture.History();
    ObjectHandle layer;
    {
        TransactionScope scope(history, "Create Layer");
        auto created =
            NewSubobjectRecorded<NativePayloadObject>(history, world, fixture.probe, "Layer");
        REQUIRE(created);
        layer = created.Value();
        REQUIRE(fixture.EditPoint(fixture.probe, layer));
    }

    {
        TransactionScope scope(history, "Unlink Layer");
        REQUIRE(fixture.EditPoint(fixture.probe, ObjectHandle{}));
    }

    REQUIRE(fixture.Collect());
    CHECK(fixture.IsAlive(layer));
    REQUIRE(history.Undo());
    CHECK(fixture.Pointed(fixture.probe) == layer);
    REQUIRE(history.Undo());
    CHECK(!fixture.IsAlive(layer));
    REQUIRE(history.Redo());
    REQUIRE(history.Redo());
    REQUIRE(fixture.Collect());
    CHECK(fixture.IsAlive(layer));
    CHECK(fixture.Pointed(fixture.probe).IsNull());
}

// 같은 적용 안 회수: 한 Transaction에서 A를 빼고 지우고 B를 만들어 넣으면, undo가 A를 되살린
// 뒤(또는 앞서) B를 없애는 회수가 돌아도 A가 살아 목록에 돌아오고 redo가 B를 되살린다. 두 순서를 다
// 본다.
TEST(SubobjectEdit_SameApplyCollectKeepsRevived) {
    for (uint32 order = 0; order < 2; ++order) {
        SubobjectFixture fixture;
        REQUIRE(fixture.Start());
        World& world = *fixture.world;
        TransactionHistory& history = fixture.History();
        auto second = world.AddComponent<ReferenceProbeComponent>(fixture.actor);
        REQUIRE(second);
        RootRef<Object> loose = fixture.MakeLoose(fixture.probe, "A");
        REQUIRE(loose.IsValid());
        const ObjectHandle first = loose.Handle();
        REQUIRE(fixture.Point(fixture.probe, first));
        loose.Reset();
        ObjectHandle created;
        auto make = [&]() noexcept {
            auto made =
                NewSubobjectRecorded<NativePayloadObject>(history, world, second.Value(), "B");
            created = made ? made.Value() : ObjectHandle{};
            return made.IsOk() && fixture.EditPoint(second.Value(), created);
        };
        const ObjectHandle doomed[] = {first};
        {
            TransactionScope scope(history, "Replace Layer");
            REQUIRE(fixture.EditPoint(fixture.probe, ObjectHandle{}));
            if (order == 0) {
                // undo 순서: A 되살림 → B 빼기 → B 없앰(회수) → A 되넣기.
                REQUIRE(make());
                REQUIRE(DestroySubobjectsRecorded(history, world, doomed));
            } else {
                // undo 순서: B 빼기 → B 없앰(회수) → A 되살림 → A 되넣기.
                REQUIRE(DestroySubobjectsRecorded(history, world, doomed));
                REQUIRE(make());
            }
        }

        CHECK(!fixture.IsAlive(first));
        for (uint32 round = 0; round < 2; ++round) {
            auto undone = history.Undo();
            REQUIRE(undone);
            CHECK(undone.Value().structuralFailed == 0);
            REQUIRE(fixture.Collect());
            CHECK(fixture.IsAlive(first));
            CHECK(fixture.Pointed(fixture.probe) == first);
            CHECK(!fixture.IsAlive(created));
            CHECK(fixture.Pointed(second.Value()).IsNull());
            auto redone = history.Redo();
            REQUIRE(redone);
            CHECK(redone.Value().structuralFailed == 0);
            REQUIRE(fixture.Collect());
            CHECK(!fixture.IsAlive(first));
            CHECK(fixture.IsAlive(created));
            CHECK(fixture.Pointed(second.Value()) == created);
        }
    }
}

// 다른 기록이 하위 객체째 되살린 뒤(Actor 삭제 undo) 생성 기록이 다시 쥔다: 기록 밖에서 목록을
// 비워도 회수되지 않는다.
TEST(SubobjectEdit_ActorDeleteUndoRepinsSubobject) {
    SubobjectFixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    TransactionHistory& history = fixture.History();
    ObjectHandle layer;
    {
        TransactionScope scope(history, "Create Layer");
        auto created =
            NewSubobjectRecorded<NativePayloadObject>(history, world, fixture.probe, "Layer");
        REQUIRE(created);
        layer = created.Value();
        REQUIRE(fixture.EditPoint(fixture.probe, layer));
    }

    {
        TransactionScope scope(history, "Delete Actor");
        const ObjectHandle actors[] = {fixture.actor};
        REQUIRE(DestroyActorsRecorded(history, world, actors));
    }

    CHECK(!fixture.IsAlive(layer));
    auto undone = history.Undo();
    REQUIRE(undone);
    CHECK(undone.Value().structuralFailed == 0);
    CHECK(fixture.IsAlive(layer));
    REQUIRE(fixture.Point(fixture.probe, ObjectHandle{}));
    REQUIRE(fixture.Collect());
    CHECK(fixture.IsAlive(layer));
    REQUIRE(fixture.Point(fixture.probe, layer));
    REQUIRE(history.Undo());
    CHECK(!fixture.IsAlive(layer));
}

// 거부: 장부 형 생성, Actor에 닿지 않는 Outer, 빈 이름·이미 쓰는 이름, 빈 목록·중복·중첩 루트,
// Actor·Component 삭제 — 기록부·Registry가 그대로다.
TEST(SubobjectEdit_Refusals) {
    SubobjectFixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    TransactionHistory& history = fixture.History();
    RootRef<Object> parentRef = fixture.MakeLoose(fixture.probe, "Parent");
    REQUIRE(parentRef.IsValid());
    const ObjectHandle parent = parentRef.Handle();
    RootRef<Object> childRef = fixture.MakeLoose(parent, "Child");
    REQUIRE(childRef.IsValid());
    const ObjectHandle child = childRef.Handle();
    {
        TransactionScope scope(history, "Refusals");
        CHECK(SubobjectErrorOf(NewSubobjectRecorded<SubobjectHostActor>(
                  history, world, fixture.probe, "Actor")) == ErrorCode::Unsupported);
        CHECK(SubobjectErrorOf(NewSubobjectRecorded<ReferenceProbeComponent>(
                  history, world, fixture.probe, "Component")) == ErrorCode::Unsupported);
        CHECK(SubobjectErrorOf(NewSubobjectRecorded<Level>(history, world, fixture.probe,
                                                           "Level")) == ErrorCode::Unsupported);
        CHECK(SubobjectErrorOf(NewSubobjectRecorded<NativePayloadObject>(
                  history, world, world.PersistentLevel(), "Loose")) == ErrorCode::InvalidArgument);
        CHECK(SubobjectErrorOf(NewSubobjectRecorded<NativePayloadObject>(
                  history, world, fixture.probe, "")) == ErrorCode::InvalidArgument);
        CHECK(SubobjectErrorOf(NewSubobjectRecorded<NativePayloadObject>(
                  history, world, fixture.probe, "Parent")) == ErrorCode::AlreadyExists);
        CHECK(SubobjectErrorOf(DestroySubobjectsRecorded(history, world, {})) ==
              ErrorCode::InvalidArgument);
        const ObjectHandle twice[] = {child, child};
        CHECK(SubobjectErrorOf(DestroySubobjectsRecorded(history, world, twice)) ==
              ErrorCode::InvalidArgument);
        const ObjectHandle nested[] = {child, parent};
        CHECK(SubobjectErrorOf(DestroySubobjectsRecorded(history, world, nested)) ==
              ErrorCode::InvalidArgument);
        const ObjectHandle actors[] = {fixture.actor};
        CHECK(SubobjectErrorOf(DestroySubobjectsRecorded(history, world, actors)) ==
              ErrorCode::Unsupported);
        const ObjectHandle components[] = {fixture.probe};
        CHECK(SubobjectErrorOf(DestroySubobjectsRecorded(history, world, components)) ==
              ErrorCode::Unsupported);
    }

    CHECK(history.UndoCount() == 0);
    CHECK(fixture.IsAlive(parent) && fixture.IsAlive(child));
    CHECK(fixture.Child(fixture.probe, "Loose").IsNull());
    CHECK(fixture.Child(world.PersistentLevel(), "Loose").IsNull());
}

// 열린 Transaction이 없으면 기록 없이 만들고 지우며 기록 없는 변경을 알린다.
TEST(SubobjectEdit_WithoutTransaction) {
    SubobjectFixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    TransactionHistory& history = fixture.History();
    SubobjectUnrecordedProbe probe;
    REQUIRE(history.AddListener(probe));
    auto created =
        NewSubobjectRecorded<NativePayloadObject>(history, world, fixture.probe, "Layer");
    REQUIRE(created);
    REQUIRE(fixture.Point(fixture.probe, created.Value()));
    CHECK(history.UndoCount() == 0);
    CHECK(probe.unrecorded == 1);
    const ObjectHandle layers[] = {created.Value()};
    REQUIRE(DestroySubobjectsRecorded(history, world, layers));
    CHECK(history.UndoCount() == 0);
    CHECK(probe.unrecorded == 2);
    CHECK(!fixture.IsAlive(created.Value()));
    CHECK(fixture.Child(fixture.probe, "Layer").IsNull());
    history.RemoveListener(probe);
}

} // namespace subobject_edit_tests_file

#endif
