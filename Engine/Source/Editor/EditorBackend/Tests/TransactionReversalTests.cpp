#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorBackend/RegistryEditing.h>
#include <EditorBackend/Transactions/ObjectRemap.h>
#include <EditorBackend/Transactions/ObjectReplaceScope.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <EditorBackend/WorldEditing/StructuralEdits.h>
#include <Object/EditObjects.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Level.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>
#include <WorldTestFixtures/EditorOnlyFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

#include "PackageTrackerTestSupport.h"

// 고른 거래를 거꾸로 쓰는 시험이다(Docs/Design/RocksStrata/15-Transactions.ko.md 15.16절): 사이에
// 낀 다른 편집이 남는지, undo와 redo로 끝까지 오가는지, 부분 필드·이미 되돌린 것·만든 객체를 남기는
// 때, 거부의 까닭, 원래 거래가 밀려난 뒤, 패키지 dirty, 할당 실패를 본다.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace transaction_reversal_tests_file {

using namespace rocks::editor;
using package_tracker_test::TestPackageId;
using package_tracker_test::TestPackageTracker;
using world_fixture::ReferenceProbeComponent;

namespace {

constexpr double FrameSeconds = 1.0 / 60.0;

class ReversalActor final : public Actor {
    ROCKS_NATIVE_TYPE(ReversalActor, Actor, 0x5d18c3a7e94b20f6ull, 0x8e61f0b7c25d934aull)

public:
    explicit ReversalActor(Allocator& allocator) noexcept : Actor(allocator) {
    }
};

template <class T>
ErrorCode ErrorOf(const Result<T>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
}

// n번째 뒤의 할당을 모두 거절한다.
class LimitedAllocator final : public Allocator {
public:
    Result<void*> Allocate(usize size, usize alignment, uint32 tag = 0) noexcept override {
        if (limited && left == 0) {
            return Result<void*>::Failure(ErrorCode::OutOfMemory);
        }

        left -= limited ? 1 : 0;
        return system.Allocate(size, alignment, tag);
    }

    Result<void> Deallocate(void* memory) noexcept override {
        return system.Deallocate(memory);
    }

    SystemAllocator system;
    bool limited = false;
    usize left = 0;
};

struct Fixture {
    explicit Fixture(TransactionLimits limits = {}) noexcept
        : types(allocator), modules(types, allocator) {
        registered = RegisterWorldTypes(modules).IsOk() &&
                     generated::WorldTestFixtures::RegisterModuleTypes(modules).IsOk();
        auto token = RegisterNativeClass<ReversalActor>(types);
        registered = registered && token.IsOk();
        if (token) {
            actorToken = token.Value();
            hasToken = true;
        }

        WorldDesc desc;
        desc.name = "Reversal";
        desc.context = {0x52455645ull, 1u};
        desc.timeStep = {FrameSeconds, 0.25, 8};
        desc.kind = WorldKind::Editor;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (!created) {
            return;
        }

        world = rocks::Move(created.Value());
        auto made = UniquePtr<RegistryEditing>::TryMake(allocator, historyAllocator,
                                                        world->Objects(), world->Access(), limits);
        if (made) {
            editing = rocks::Move(made.Value());
        }
    }

    ~Fixture() {
        editing.Reset();
        world.Reset();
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

    // 기록 없이 만든 Actor의 루트 SceneComponent다.
    ObjectHandle Place(ObjectHandle& actor) noexcept {
        auto spawned = world->SpawnActor<ReversalActor>();
        if (!spawned) {
            return {};
        }

        actor = spawned.Value();
        auto added = world->AddComponent<SceneComponent>(actor);
        if (!added) {
            return {};
        }

        auto set = world->With<Actor>(
            actor, [&](Actor& value) noexcept { return value.SetRootComponent(added.Value()); });
        return set ? added.Value() : ObjectHandle{};
    }

    // 거래 하나로 Actor를 만들고 루트를 더한다.
    uint64 Spawn(ObjectHandle& actor, ObjectHandle& root) noexcept {
        TransactionScope scope(History(), "Spawn");
        auto spawned = SpawnActorRecorded<ReversalActor>(History(), *world);
        if (!spawned) {
            return 0;
        }

        actor = spawned.Value();
        auto added = AddComponentRecorded<SceneComponent>(History(), *world, actor);
        root = added ? added.Value() : ObjectHandle{};
        return History().OpenId();
    }

    uint64 Delete(ObjectHandle actor) noexcept {
        TransactionScope scope(History(), "Delete");
        const ObjectHandle doomed[] = {actor};
        return DestroyActorsRecorded(History(), *world, doomed) ? History().OpenId() : 0;
    }

    uint64 Attach(ObjectHandle child, ObjectHandle parent) noexcept {
        TransactionScope scope(History(), "Attach");
        return AttachRecorded(History(), *world, child, parent,
                              AttachmentRules::KeepRelativeTransform())
                   ? History().OpenId()
                   : 0;
    }

    bool Edit(ObjectHandle object, StringView name, const FieldValue& value) noexcept {
        auto lease = world->Objects().AcquireType(world->Access(), object);
        PropertyPathBuffer path;
        if (!lease || !ParsePropertyPath(lease.Value(), name, path)) {
            return false;
        }

        const ObjectHandle objects[] = {object};
        auto edited = EditField(world->Objects(), world->Access(), objects, path.View(), value,
                                EditChangeKind::Committed, EditOrigin::User);
        return edited && edited.Value().written == 1;
    }

    // 거래 하나로 scene의 상대 위치 x를 쓴다.
    uint64 Move(ObjectHandle scene, double x) noexcept {
        TransactionScope scope(History(), "Move");
        return MoveOpen(scene, x) ? History().OpenId() : 0;
    }

    bool MoveOpen(ObjectHandle scene, double x) noexcept {
        FieldValue value(allocator);
        value.kind = ValueKind::Float64;
        value.float64 = x;
        return Edit(scene, "relativeTransform.translation.x", value);
    }

    uint64 Hide(ObjectHandle scene, bool visible) noexcept {
        TransactionScope scope(History(), "Hide");
        return HideOpen(scene, visible) ? History().OpenId() : 0;
    }

    bool HideOpen(ObjectHandle scene, bool visible) noexcept {
        FieldValue value(allocator);
        value.kind = ValueKind::Bool;
        value.boolean = visible;
        return Edit(scene, "visible", value);
    }

    uint64 Point(ObjectHandle probe, ObjectHandle target) noexcept {
        TransactionScope scope(History(), "Point");
        FieldValue value(allocator);
        value.kind = ValueKind::ObjectReference;
        value.reference = target;
        return Edit(probe, "strong", value) ? History().OpenId() : 0;
    }

    ObjectHandle Pointed(ObjectHandle probe) noexcept {
        auto read = world->With<ReferenceProbeComponent>(
            probe, [](ReferenceProbeComponent& value) noexcept { return value.strong.Handle(); });
        return read ? read.Value() : ObjectHandle{};
    }

    double X(ObjectHandle scene) noexcept {
        auto read = world->With<SceneComponent>(scene, [](SceneComponent& value) noexcept {
            return value.RelativeTransform().translation.x;
        });
        return read ? read.Value() : -1.0;
    }

    bool Visible(ObjectHandle scene) noexcept {
        auto read = world->With<SceneComponent>(
            scene, [](SceneComponent& value) noexcept { return value.GetVisibleFlag(); });
        return read && read.Value();
    }

    ObjectHandle ParentOf(ObjectHandle scene) noexcept {
        auto parent = world->With<SceneComponent>(
            scene, [](SceneComponent& value) noexcept { return value.Parent(); });
        return parent ? parent.Value() : ObjectHandle{};
    }

    Guid FieldOf(ObjectHandle object, StringView name) noexcept {
        auto lease = world->Objects().AcquireType(world->Access(), object);
        for (const FieldSchema& field : lease.Value().Schema().fields) {
            if (StringView(field.toolName.Data(), field.toolName.Size()) == name) {
                return field.id;
            }
        }

        return {};
    }

    Result<ReversalOutcome> Reverse(std::initializer_list<uint64> ids,
                                    const ReversalFilter& filter = {}) noexcept {
        return History().Reverse(Span<const uint64>(ids.begin(), ids.size()), filter, "Reverse");
    }

    SystemAllocator allocator;
    LimitedAllocator historyAllocator;
    TypeRegistry types;
    ModuleRegistration modules;
    TypeRegistrationToken actorToken;
    bool hasToken = false;
    bool registered = false;
    UniquePtr<World> world;
    UniquePtr<RegistryEditing> editing;
};

// 거래를 끝까지 되돌렸다가 끝까지 다시 한다. 두 번 오간다.
bool RunThrough(TransactionHistory& history) noexcept {
    const usize count = history.UndoCount();
    for (uint32 round = 0; round < 2; ++round) {
        for (usize index = 0; index < count; ++index) {
            auto undone = history.Undo();
            if (!undone || undone.Value().objects.failed + undone.Value().structuralFailed +
                                   undone.Value().skipped !=
                               0) {
                return false;
            }
        }

        for (usize index = 0; index < count; ++index) {
            auto redone = history.Redo();
            if (!redone || redone.Value().objects.failed + redone.Value().structuralFailed +
                                   redone.Value().skipped !=
                               0) {
                return false;
            }
        }
    }

    return history.UndoCount() == count;
}

} // namespace

// 차례가 고친 값만 돌아가고 뒤에 사용자가 고친 값과 다른 필드는 남는다.
TEST(TransactionReversal_KeepsLaterEdits) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    ObjectHandle actor;
    ObjectHandle other;
    const ObjectHandle scene = fixture.Place(actor);
    const ObjectHandle second = fixture.Place(other);
    REQUIRE(fixture.Move(scene, 1.0) != 0);
    const uint64 a = fixture.Move(scene, 2.0);
    const uint64 b = fixture.Move(second, 7.0);
    const uint64 user = fixture.Hide(scene, false);
    REQUIRE(a != 0 && b != 0 && user != 0);

    auto reversed = fixture.Reverse({b, a});
    REQUIRE(reversed);
    CHECK(reversed.Value().reversed == 2 && reversed.Value().kept == 0);
    CHECK(reversed.Value().transaction != 0);
    CHECK(fixture.X(scene) == 1.0 && fixture.X(second) == 0.0);
    CHECK(!fixture.Visible(scene));
    CHECK(fixture.History().NextUndoTitle() == StringView("Reverse"));

    // 되돌리기도 undo 한 단계다.
    REQUIRE(fixture.History().Undo());
    CHECK(fixture.X(scene) == 2.0 && fixture.X(second) == 7.0);
    CHECK(!fixture.Visible(scene));
    REQUIRE(fixture.History().Redo());
    CHECK(fixture.X(scene) == 1.0 && fixture.X(second) == 0.0);
    CHECK(RunThrough(fixture.History()));
    CHECK(fixture.X(scene) == 1.0 && fixture.X(second) == 0.0 && !fixture.Visible(scene));
}

// 뒤에 사용자가 고친 필드는 남기고 같은 거래의 나머지만 되돌린다. 원래 거래의 undo도 그대로다.
TEST(TransactionReversal_SplitsOneTransaction) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    ObjectHandle actor;
    ObjectHandle other;
    const ObjectHandle scene = fixture.Place(actor);
    const ObjectHandle second = fixture.Place(other);
    uint64 turn = 0;
    {
        TransactionScope scope(fixture.History(), "Turn");
        REQUIRE(fixture.MoveOpen(scene, 5.0));
        REQUIRE(fixture.HideOpen(scene, false));
        REQUIRE(fixture.MoveOpen(second, 6.0));
        turn = fixture.History().OpenId();
    }

    REQUIRE(fixture.Move(scene, 9.0) != 0);
    const uint64 ids[] = {turn};
    ReversalPlan plan(fixture.allocator);
    REQUIRE(fixture.History().PlanReversal(ids, {}, plan));
    CHECK(plan.items.Size() == 3 && plan.reversible == 2);
    const Guid transform = fixture.FieldOf(scene, "relativeTransform");
    REQUIRE(plan.Find(scene, transform) != nullptr && plan.Find(second, transform) != nullptr);
    CHECK(plan.Find(scene, transform)->keep == ReversalKeep::EditedLater);
    CHECK(plan.Find(second, transform)->keep == ReversalKeep::None);
    // 계획은 아무것도 쓰지 않는다.
    CHECK(fixture.X(scene) == 9.0 && fixture.History().UndoCount() == 2);

    auto reversed = fixture.Reverse({turn});
    REQUIRE(reversed);
    CHECK(reversed.Value().reversed == 2 && reversed.Value().kept == 1);
    CHECK(fixture.X(scene) == 9.0 && fixture.Visible(scene) && fixture.X(second) == 0.0);
    CHECK(RunThrough(fixture.History()));
    CHECK(fixture.X(scene) == 9.0 && fixture.Visible(scene) && fixture.X(second) == 0.0);

    // 끝까지 되돌리면 처음 상태다.
    while (fixture.History().UndoCount() != 0) {
        REQUIRE(fixture.History().Undo());
    }

    CHECK(fixture.X(scene) == 0.0 && fixture.Visible(scene) && fixture.X(second) == 0.0);
}

// 고른 것만 되돌린다. 남긴 것은 다음에 되돌릴 수 있다.
TEST(TransactionReversal_FilterReversesPart) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    ObjectHandle actor;
    const ObjectHandle scene = fixture.Place(actor);
    uint64 turn = 0;
    {
        TransactionScope scope(fixture.History(), "Turn");
        REQUIRE(fixture.MoveOpen(scene, 5.0));
        REQUIRE(fixture.HideOpen(scene, false));
        turn = fixture.History().OpenId();
    }

    Guid visible = fixture.FieldOf(scene, "visible");
    const ReversalFilter only{+[](void* user, ObjectHandle, Guid field) noexcept {
                                  return field == *static_cast<const Guid*>(user);
                              },
                              &visible};
    auto first = fixture.Reverse({turn}, only);
    REQUIRE(first);
    CHECK(first.Value().reversed == 1 && first.Value().kept == 1);
    CHECK(fixture.X(scene) == 5.0 && fixture.Visible(scene));

    const uint64 ids[] = {turn};
    ReversalPlan plan(fixture.allocator);
    REQUIRE(fixture.History().PlanReversal(ids, {}, plan));
    CHECK(plan.reversible == 1);
    REQUIRE(plan.Find(scene, visible) != nullptr);
    CHECK(plan.Find(scene, visible)->keep == ReversalKeep::AlreadyReversed);

    auto rest = fixture.Reverse({turn});
    REQUIRE(rest);
    CHECK(rest.Value().reversed == 1);
    CHECK(fixture.X(scene) == 0.0 && fixture.Visible(scene));
    CHECK(RunThrough(fixture.History()));
    CHECK(fixture.X(scene) == 0.0 && fixture.Visible(scene));
}

// 늦은 차례를 되돌린 뒤 앞 차례도 되돌릴 수 있고, 되돌리기를 다시 되돌릴 수 있다.
TEST(TransactionReversal_WalksPastEarlierReversals) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    ObjectHandle actor;
    const ObjectHandle scene = fixture.Place(actor);
    const uint64 first = fixture.Move(scene, 1.0);
    const uint64 second = fixture.Move(scene, 2.0);
    auto back = fixture.Reverse({second});
    REQUIRE(back && back.Value().transaction != 0);
    CHECK(fixture.X(scene) == 1.0);

    // 이미 되돌린 것은 거래를 만들지 않는다.
    auto again = fixture.Reverse({second});
    REQUIRE(again);
    CHECK(again.Value().transaction == 0 && again.Value().reversed == 0 && again.Value().kept == 1);

    // 되돌리기를 취소할 거래를 찾는다.
    Array<uint64> reversals(fixture.allocator);
    const uint64 secondOnly[] = {second};
    const uint64 firstOnly[] = {first};
    REQUIRE(fixture.History().AppendReversals(firstOnly, reversals));
    CHECK(reversals.IsEmpty());
    REQUIRE(fixture.History().AppendReversals(secondOnly, reversals));
    REQUIRE(reversals.Size() == 1);
    CHECK(reversals[0] == back.Value().transaction);
    // 둘을 함께 골라도 이미 지워진 것이다.
    auto both = fixture.Reverse({second, back.Value().transaction});
    REQUIRE(both);
    CHECK(both.Value().transaction == 0 && fixture.X(scene) == 1.0);
    auto undone = fixture.Reverse({back.Value().transaction});
    REQUIRE(undone && undone.Value().transaction != 0);
    CHECK(fixture.X(scene) == 2.0);
    // 둘째 차례가 다시 적용되어 있으므로 앞 차례는 남는다.
    auto blocked = fixture.Reverse({first});
    REQUIRE(blocked);
    CHECK(blocked.Value().transaction == 0 && fixture.X(scene) == 2.0);
    // 다시 적용된 둘째 차례를 또 되돌린다.
    REQUIRE(fixture.Reverse({second}));
    CHECK(fixture.X(scene) == 1.0);
    REQUIRE(fixture.Reverse({first}));
    CHECK(fixture.X(scene) == 0.0);
    CHECK(RunThrough(fixture.History()));
    CHECK(fixture.X(scene) == 0.0);
}

// 만들기·고치기·지우기·붙이기를 섞은 차례를 되돌리고 사용자의 편집을 남긴다.
TEST(TransactionReversal_MixesStructure) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    TransactionHistory& history = fixture.History();
    ObjectHandle kept;
    ObjectHandle doomed;
    ObjectHandle child;
    const ObjectHandle keptRoot = fixture.Place(kept);
    const ObjectHandle doomedRoot = fixture.Place(doomed);
    const ObjectHandle childRoot = fixture.Place(child);
    ObjectHandle made;
    ObjectHandle madeRoot;
    const uint64 spawn = fixture.Spawn(made, madeRoot);
    REQUIRE(spawn != 0 && !madeRoot.IsNull());
    const uint64 move = fixture.Move(madeRoot, 3.0);
    const uint64 user = fixture.Move(keptRoot, 4.0);
    const uint64 edit = fixture.Move(doomedRoot, 5.0);
    const uint64 remove = fixture.Delete(doomed);
    const uint64 attach = fixture.Attach(childRoot, keptRoot);
    ObjectHandle mine;
    ObjectHandle mineRoot;
    const uint64 userSpawn = fixture.Spawn(mine, mineRoot);
    REQUIRE(move != 0 && user != 0 && edit != 0 && remove != 0 && attach != 0 && userSpawn != 0);

    auto reversed = fixture.Reverse({spawn, move, edit, remove, attach});
    REQUIRE(reversed);
    CHECK(reversed.Value().kept == 0 && !reversed.Value().canceled);
    const auto expectReversed = [&]() noexcept {
        CHECK(!fixture.IsAlive(made) && !fixture.IsAlive(madeRoot));
        CHECK(fixture.IsAlive(doomed) && fixture.X(doomedRoot) == 0.0);
        CHECK(fixture.ParentOf(childRoot).IsNull());
        CHECK(fixture.X(keptRoot) == 4.0 && fixture.IsAlive(mine));
    };
    expectReversed();

    REQUIRE(history.Undo());
    CHECK(fixture.IsAlive(made) && fixture.X(madeRoot) == 3.0);
    CHECK(!fixture.IsAlive(doomed) && fixture.ParentOf(childRoot) == keptRoot);
    CHECK(fixture.X(keptRoot) == 4.0 && fixture.IsAlive(mine));
    REQUIRE(history.Redo());
    expectReversed();
    CHECK(RunThrough(history));
    expectReversed();
}

// 사용자가 고친 만든 Actor는 그 안의 차례 편집과 함께 남는다. 손대지 않은 것은 없어진다.
TEST(TransactionReversal_KeepsAdoptedActors) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    ObjectHandle first;
    ObjectHandle firstRoot;
    ObjectHandle second;
    ObjectHandle secondRoot;
    const uint64 a = fixture.Spawn(first, firstRoot);
    const uint64 b = fixture.Spawn(second, secondRoot);
    const uint64 c = fixture.Move(firstRoot, 2.0);
    const uint64 d = fixture.Attach(secondRoot, firstRoot);
    REQUIRE(a != 0 && b != 0 && c != 0 && d != 0);
    REQUIRE(fixture.Hide(firstRoot, false) != 0);

    const uint64 ids[] = {a, b, c, d};
    ReversalPlan plan(fixture.allocator);
    REQUIRE(fixture.History().PlanReversal(ids, {}, plan));
    REQUIRE(plan.Find(first, {}) != nullptr && plan.Find(second, {}) != nullptr);
    CHECK(plan.Find(first, {})->created);
    CHECK(plan.Find(second, {})->keep == ReversalKeep::None);
    CHECK(plan.Find(firstRoot, {})->keep == ReversalKeep::EditedLater);
    const Guid transform = fixture.FieldOf(firstRoot, "relativeTransform");
    CHECK(plan.Find(firstRoot, transform)->keep == ReversalKeep::CreatedObjectKept);

    auto reversed = fixture.Reverse({a, b, c, d});
    REQUIRE(reversed);
    CHECK(fixture.IsAlive(first) && fixture.X(firstRoot) == 2.0 && !fixture.Visible(firstRoot));
    CHECK(!fixture.IsAlive(second));
    CHECK(RunThrough(fixture.History()));
    CHECK(fixture.IsAlive(first) && !fixture.IsAlive(second));
}

// 만든 Actor에 사용자가 무언가를 붙이거나, 더하거나, 그것을 가리키면 남는다.
TEST(TransactionReversal_KeepsActorsInUse) {
    for (uint32 way = 0; way < 3; ++way) {
        Fixture fixture;
        REQUIRE(fixture.Start());
        ObjectHandle mine;
        const ObjectHandle mineRoot = fixture.Place(mine);
        auto probe = fixture.world->AddComponent<ReferenceProbeComponent>(mine);
        REQUIRE(probe);
        ObjectHandle made;
        ObjectHandle madeRoot;
        const uint64 spawn = fixture.Spawn(made, madeRoot);
        REQUIRE(spawn != 0);
        if (way == 0) {
            REQUIRE(fixture.Attach(mineRoot, madeRoot) != 0);
        } else if (way == 1) {
            TransactionScope scope(fixture.History(), "Add");
            REQUIRE(AddComponentRecorded<SceneComponent>(fixture.History(), *fixture.world, made));
        } else {
            REQUIRE(fixture.Point(probe.Value(), made) != 0);
        }

        auto reversed = fixture.Reverse({spawn});
        REQUIRE(reversed);
        CHECK(reversed.Value().transaction == 0 && reversed.Value().reversed == 0);
        CHECK(fixture.IsAlive(made));
        CHECK(way != 2 || fixture.Pointed(probe.Value()) == made);
        CHECK(fixture.History().UndoCount() == 2);
    }
}

// 자리를 직접 내지 않는 구조 단계다. 만든 객체는 알린다.
class PlainStep final : public StructuralStep {
public:
    PlainStep(ObjectHandle anchor, ObjectHandle created) noexcept
        : anchor_(anchor), created_{created} {
    }

    Result<void> CheckApply() const noexcept override {
        return Result<void>::Success();
    }

    Result<void> Apply(bool) noexcept override {
        ++applied;
        return Result<void>::Success();
    }

    bool Covers(ObjectHandle) const noexcept override {
        return false;
    }

    Result<bool> RemapObjects(const ObjectRemapTable&) noexcept override {
        return Result<bool>::Success(false);
    }

    usize BoxCount() const noexcept override {
        return 1;
    }

    Span<const ObjectHandle> CreatedObjects() const noexcept override {
        return created_;
    }

    void VisitPackageAnchors(PackageAnchorVisitor& visitor) const noexcept override {
        visitor.Visit(anchor_);
    }

    uint32 applied = 0;

private:
    ObjectHandle anchor_{};
    ObjectHandle created_[1];
};

// 자리를 내지 않는 단계가 만든 객체도 사용자가 고쳤으면 남긴다.
TEST(TransactionReversal_DefaultClaimsCoverCreatedObjects) {
    for (const bool edited : {false, true}) {
        Fixture fixture;
        REQUIRE(fixture.Start());
        ObjectHandle owner;
        ObjectHandle made;
        fixture.Place(owner);
        const ObjectHandle madeRoot = fixture.Place(made);
        auto plain = UniquePtr<PlainStep>::TryMake(fixture.allocator, owner, madeRoot);
        REQUIRE(plain);
        PlainStep* const step = plain.Value().Get();
        UniquePtr<StructuralStep> recorded = Move(plain.Value());
        uint64 create = 0;
        {
            TransactionScope scope(fixture.History(), "Create");
            create = fixture.History().OpenId();
            REQUIRE(fixture.History().RecordStructural(recorded));
        }

        REQUIRE(!edited || fixture.Hide(madeRoot, false) != 0);
        const uint64 ids[] = {create};
        ReversalPlan plan(fixture.allocator);
        REQUIRE(fixture.History().PlanReversal(ids, {}, plan));
        REQUIRE(plan.Find(madeRoot, {}) != nullptr);
        CHECK(plan.Find(madeRoot, {})->created);
        CHECK(plan.Find(madeRoot, {})->keep ==
              (edited ? ReversalKeep::EditedLater : ReversalKeep::None));
        REQUIRE(fixture.Reverse({create}));
        CHECK(step->applied == (edited ? 0u : 1u));
    }
}

// 뒤에 사용자가 지운 객체의 편집은 남는다(되살리지 않는다).
TEST(TransactionReversal_RemovedLater) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    ObjectHandle actor;
    const ObjectHandle scene = fixture.Place(actor);
    const uint64 move = fixture.Move(scene, 2.0);
    REQUIRE(move != 0 && fixture.Delete(actor) != 0);
    const uint64 ids[] = {move};
    ReversalPlan plan(fixture.allocator);
    REQUIRE(fixture.History().PlanReversal(ids, {}, plan));
    REQUIRE(plan.items.Size() == 1);
    CHECK(plan.items[0].keep == ReversalKeep::RemovedLater && plan.reversible == 0);
    CHECK(!fixture.IsAlive(actor));
}

// 되살린 Actor를 남겨도, 지울 때 떼었던 자식을 옮긴 것은 되돌린다. 자식은 그 거래가 만든 객체가
// 아니다.
TEST(TransactionReversal_KeptRestoreLeavesDetachedChildren) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    ObjectHandle parent;
    ObjectHandle other;
    const ObjectHandle parentRoot = fixture.Place(parent);
    const ObjectHandle child = fixture.Place(other);
    REQUIRE(fixture.Attach(child, parentRoot) != 0);
    const uint64 removal = fixture.Delete(parent);
    REQUIRE(removal != 0);
    auto restored = fixture.Reverse({removal});
    REQUIRE(restored);
    REQUIRE((fixture.IsAlive(parent) && fixture.ParentOf(child) == parentRoot));
    const double before = fixture.X(child);
    const uint64 move = fixture.Move(child, before + 5.0);
    REQUIRE((move != 0 && fixture.Hide(parentRoot, false) != 0));

    auto reversed = fixture.Reverse({restored.Value().transaction, move});
    REQUIRE(reversed);
    CHECK(reversed.Value().transaction != 0 && !reversed.Value().canceled);
    CHECK(fixture.X(child) == before);
    CHECK(fixture.IsAlive(parent) && !fixture.Visible(parentRoot));
    CHECK(fixture.ParentOf(child) == parentRoot);
}

// 붙인 뒤 사용자가 옮겼으면 부착을 남긴다. 부착이 자리도 함께 되돌리기 때문이다.
TEST(TransactionReversal_AttachmentOwnsPlacement) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    ObjectHandle a;
    ObjectHandle b;
    const ObjectHandle parent = fixture.Place(a);
    const ObjectHandle child = fixture.Place(b);
    const uint64 attach = fixture.Attach(child, parent);
    REQUIRE(attach != 0 && fixture.Move(child, 8.0) != 0);
    auto reversed = fixture.Reverse({attach});
    REQUIRE(reversed);
    CHECK(reversed.Value().transaction == 0);
    CHECK(fixture.ParentOf(child) == parent && fixture.X(child) == 8.0);
}

// 고를 수 없는 거래의 까닭을 준다. 쉬고 있지 않으면 거부한다.
TEST(TransactionReversal_Refusals) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    TransactionHistory& history = fixture.History();
    ObjectHandle actor;
    const ObjectHandle scene = fixture.Place(actor);
    const uint64 behind = fixture.Move(scene, 1.0);
    REQUIRE(history.PushUndoBarrier());
    const uint64 good = fixture.Move(scene, 2.0);
    const uint64 undone = fixture.Move(scene, 3.0);
    REQUIRE(history.Undo());
    const uint64 ids[] = {behind, good, undone, 987654};
    ReversalPlan plan(fixture.allocator);
    REQUIRE(history.PlanReversal(ids, {}, plan));
    REQUIRE(plan.refused.Size() == 3);
    CHECK(plan.refused[0].transaction == behind &&
          plan.refused[0].reason == ReversalRefusal::Barrier);
    CHECK(plan.refused[1].transaction == undone &&
          plan.refused[1].reason == ReversalRefusal::Undone);
    CHECK(plan.refused[2].reason == ReversalRefusal::NotRecorded);
    CHECK(plan.reversible == 1);

    TransactionScope scope(history, "Open");
    CHECK(ErrorOf(history.PlanReversal(ids, {}, plan)) == ErrorCode::Busy);
    CHECK(ErrorOf(fixture.Reverse({good})) == ErrorCode::Busy);
}

// 원래 거래가 예산으로 밀려나도 되돌리기는 undo할 수 있다.
TEST(TransactionReversal_OutlivesTheSource) {
    TransactionLimits limits;
    limits.maxTransactions = 3;
    Fixture fixture(limits);
    REQUIRE(fixture.Start());
    TransactionHistory& history = fixture.History();
    ObjectHandle made;
    ObjectHandle madeRoot;
    ObjectHandle other;
    const ObjectHandle otherRoot = fixture.Place(other);
    const uint64 spawn = fixture.Spawn(made, madeRoot);
    const uint64 move = fixture.Move(madeRoot, 6.0);
    REQUIRE(spawn != 0 && move != 0);
    REQUIRE(fixture.Reverse({spawn, move}));
    CHECK(!fixture.IsAlive(made));
    REQUIRE(fixture.Move(otherRoot, 1.0) != 0);
    REQUIRE(fixture.Move(otherRoot, 2.0) != 0);
    CHECK(history.UndoCount() == 3);
    CHECK(history.SnapshotBytes() > 0);
    CHECK(RunThrough(history));
    REQUIRE(history.Undo());
    REQUIRE(history.Undo());
    REQUIRE(history.Undo());
    CHECK(fixture.IsAlive(made) && fixture.X(madeRoot) == 6.0);
}

// 두 거래가 함께 쥔 단계도 객체가 바뀌면 한 번만 새 객체를 따라간다.
TEST(TransactionReversal_SharedStepsFollowReplacement) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    TransactionHistory& history = fixture.History();
    ObjectHandle actor;
    ObjectHandle other;
    const ObjectHandle scene = fixture.Place(actor);
    const uint64 move = fixture.Move(scene, 5.0);
    REQUIRE(move != 0 && fixture.Reverse({move}));
    const ObjectHandle fresh = fixture.Place(other);
    REQUIRE(!fresh.IsNull());
    {
        ObjectReplaceScope scope(history);
        REQUIRE(scope.IsOpen());
        const ObjectReplacement pairs[] = {{scene, fresh}};
        auto remapped = history.RemapObjects(ObjectRemapInput{pairs, {}, {}});
        REQUIRE(remapped);
        CHECK(remapped.Value().replaced == 1 && !remapped.Value().reset);
    }

    CHECK(history.UndoCount() == 2);
    REQUIRE(history.Undo());
    CHECK(fixture.X(fresh) == 5.0 && fixture.X(scene) == 0.0);
    CHECK(RunThrough(history));
    REQUIRE(history.Undo());
    CHECK(fixture.X(fresh) == 0.0);
    REQUIRE(history.Redo());
    REQUIRE(history.Redo());
    CHECK(fixture.X(fresh) == 0.0);

    // 없어진 객체의 단계는 두 거래에서 함께 빠진다.
    {
        ObjectReplaceScope scope(history);
        REQUIRE(scope.IsOpen());
        const ObjectHandle ended[] = {fresh};
        auto remapped = history.RemapObjects(ObjectRemapInput{{}, ended, {}});
        REQUIRE(remapped);
        CHECK(remapped.Value().droppedTransactions == 2 && !remapped.Value().reset);
    }

    CHECK(history.UndoCount() == 0 && history.SnapshotBytes() == 0);
}

// 함께 쥔 만들기도 새 객체를 따라간다.
TEST(TransactionReversal_SharedStructureFollowsReplacement) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    TransactionHistory& history = fixture.History();
    ObjectHandle made;
    ObjectHandle madeRoot;
    const uint64 spawn = fixture.Spawn(made, madeRoot);
    REQUIRE(spawn != 0);
    auto back = fixture.Reverse({spawn});
    REQUIRE(back && !fixture.IsAlive(made));
    auto again = fixture.Reverse({back.Value().transaction});
    REQUIRE(again && fixture.IsAlive(made));
    auto fresh = fixture.world->SpawnActor<ReversalActor>();
    REQUIRE(fresh);
    auto freshRoot = fixture.world->AddComponent<SceneComponent>(fresh.Value());
    REQUIRE(freshRoot);
    {
        ObjectReplaceScope scope(history);
        REQUIRE(scope.IsOpen());
        const ObjectReplacement pairs[] = {{made, fresh.Value()}, {madeRoot, freshRoot.Value()}};
        auto remapped = history.RemapObjects(ObjectRemapInput{pairs, {}, {}});
        REQUIRE(remapped);
        CHECK(!remapped.Value().reset);
    }

    REQUIRE(history.UndoCount() == 3);
    REQUIRE(history.Undo());
    CHECK(!fixture.IsAlive(fresh.Value()));
    REQUIRE(history.Undo());
    CHECK(fixture.IsAlive(fresh.Value()));
    REQUIRE(history.Undo());
    CHECK(!fixture.IsAlive(fresh.Value()));
    CHECK(history.UndoCount() == 0);
}

// 되돌리면 패키지가 dirty가 되고, undo하면 그 앞의 상태로 돌아간다.
TEST(TransactionReversal_MarksPackages) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    TransactionHistory& history = fixture.History();
    TestPackageTracker tracker;
    const AssetId package = TestPackageId(1);
    ObjectHandle actor;
    const ObjectHandle scene = fixture.Place(actor);
    REQUIRE(tracker.Open(package) && tracker.Assign(scene, package));
    history.SetPackageTracker(&tracker);
    const uint64 move = fixture.Move(scene, 2.0);
    REQUIRE(move != 0);
    tracker.Save(package);
    REQUIRE(fixture.Reverse({move}));
    PackageDirtyState state;
    REQUIRE(history.FindPackageState(scene, state));
    CHECK(state.dirty);
    REQUIRE(history.Undo());
    REQUIRE(history.FindPackageState(scene, state));
    CHECK(!state.dirty);
    REQUIRE(history.Redo());
    REQUIRE(history.FindPackageState(scene, state));
    CHECK(state.dirty);
    history.SetPackageTracker(nullptr);
}

// 어느 할당이 실패해도 객체와 기록이 그대로이고, 풀리면 다시 할 수 있다.
TEST(TransactionReversal_AllocationFailures) {
    bool finished = false;
    for (usize allowed = 0; allowed < 400 && !finished; ++allowed) {
        Fixture fixture;
        REQUIRE(fixture.Start());
        TransactionHistory& history = fixture.History();
        ObjectHandle actor;
        const ObjectHandle scene = fixture.Place(actor);
        uint64 turn = 0;
        {
            TransactionScope scope(history, "Turn");
            REQUIRE(fixture.MoveOpen(scene, 5.0));
            REQUIRE(fixture.HideOpen(scene, false));
            turn = history.OpenId();
        }

        REQUIRE(fixture.Move(scene, 9.0) != 0);
        const uint64 redo = fixture.Move(scene, 10.0);
        REQUIRE(redo != 0 && history.Undo());
        fixture.historyAllocator.limited = true;
        fixture.historyAllocator.left = allowed;
        auto reversed = fixture.Reverse({turn});
        fixture.historyAllocator.limited = false;
        finished = reversed.IsOk();
        if (!finished) {
            CHECK(reversed.Error() == ErrorCode::OutOfMemory);
            CHECK(fixture.X(scene) == 9.0 && !fixture.Visible(scene));
            CHECK(history.UndoCount() == 2 && history.RedoCount() == 1);
            CHECK(RunThrough(history));
            REQUIRE(history.Redo());
            CHECK(fixture.X(scene) == 10.0);
            REQUIRE(history.Undo());
            REQUIRE(fixture.Reverse({turn}));
        }

        CHECK(fixture.X(scene) == 9.0 && fixture.Visible(scene));
        CHECK(RunThrough(history));
    }

    CHECK(finished);
}

} // namespace transaction_reversal_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
