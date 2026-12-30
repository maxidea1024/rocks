#include "NetValueTestSupport.h"

#include <ReflectionTestFixtures/ReplicatedFixture.generated.h>
#include <CoreTypeBindings/CoreTypeBindings.module.generated.h>
#include <Core/Memory/BinnedAllocator.h>
#include <Core/Memory/SystemAllocator.h>
#include <NetReplication/NetReplicationStats.h>
#include <NetReplication/NetStateCapture.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/NFailAllocator.h>

// 상태 저장소와 양자화 패스 시험이다(Docs/Design/GameNetworking 6.5·6.16절).
namespace rocks::net::test {
namespace net_state_tests_file {

using reflection_fixture::ReplicatedHit;
using reflection_fixture::ReplicatedInventory;
using reflection_fixture::ReplicatedSwitch;
using reflection_fixture::ReplicatedWriter;
using reflection_fixture::ReplicatedWriterChild;

struct Scene {
    Scene() noexcept
        : types(allocator), bindings(types, allocator),
          registry(allocator, types, {0x4e535441, 1}) {
        REQUIRE(TryRegisterNetReplicationStats());
        REQUIRE(generated::CoreTypeBindings::RegisterModuleTypes(bindings));
        REQUIRE(GeneratedType<ReplicatedHit>::Register(types));
        REQUIRE(GeneratedType<ReplicatedWriter>::Register(types));
        auto child = GeneratedType<ReplicatedWriterChild>::Register(types);
        REQUIRE(child);
        childToken = child.Value();
        REQUIRE(GeneratedType<reflection_fixture::ReplicatedBits>::Register(types));
        REQUIRE(GeneratedType<ReplicatedSwitch>::Register(types));
        auto inventory = GeneratedType<ReplicatedInventory>::Register(types);
        REQUIRE(inventory);
        inventoryToken = inventory.Value();
    }

    template <class T>
    RootRef<T> Make() noexcept {
        auto created = registry.NewObject<T>(access, TypeIdOf<T>(), {}, {});
        CHECK(created);
        return created ? Move(created.Value()) : RootRef<T>();
    }

    // 시험은 한 스레드이고 root가 객체를 붙들므로 빌린 뒤에도 주소를 쓴다.
    template <class T>
    T& Get(const RootRef<T>& root) noexcept {
        auto borrow = registry.Resolve<T>(access, root.Handle());
        CHECK(borrow);
        return *borrow.Value().Get().Value();
    }

    SharedPtr<const NetTypeSchema> SchemaOf(TypeId type) noexcept {
        auto lease = types.Acquire(type);
        CHECK(lease);
        auto schema = schemas.Find(lease.Value());
        CHECK(schema);
        return schema.Value();
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration bindings;
    ObjectRegistry registry;
    ObjectAccessContext access = registry.OwnerAccess();
    NetSchemaCache schemas;
    TypeRegistrationToken childToken{};
    TypeRegistrationToken inventoryToken{};
};

usize FieldNamed(const NetSchema& schema, StringView name) noexcept {
    for (usize index = 0; index < schema.Fields().Size(); ++index) {
        if (schema.Fields()[index].name == name) {
            return index;
        }
    }

    CHECK(false);
    return 0;
}

ObjectHandle FakeObject(uint32 slot) noexcept {
    return ObjectHandle{.registry = 1, .slot = slot, .generation = 1};
}

TEST(NetStateStore_CellsAreReusedClean) {
    Scene scene;
    const auto schema = scene.SchemaOf(TypeIdOf<ReplicatedWriter>());
    const usize title = FieldNamed(schema->Schema(), "title");
    NetStateStore store;
    CHECK(store.Add({}, ObjectHandle{}).Error() == ErrorCode::InvalidArgument);
    // chunk 하나를 넘긴다.
    NetStateRef refs[130];
    for (uint32 index = 0; index < 130; ++index) {
        auto added = store.Add(schema, FakeObject(index));
        REQUIRE(added);
        refs[index] = added.Value();
        CHECK(store.Object(refs[index]) == FakeObject(index));
        CHECK(!store.IsDirty(refs[index]) && store.Creation(refs[index]) == 0);
    }

    CHECK(store.Count() == 130);
    CHECK(refs[63].cell == 63 && refs[64].cell == 64);

    // 문자열 상태는 블록을 가진다. 자리를 비우면 블록이 돌아가고 다음 객체는 처음 상태다.
    String text(scene.allocator);
    REQUIRE(text.TryAssign("Captain"));
    const NetValueContext context;
    REQUIRE(schema->Schema().Quantize(title, &text, store.State(refs[70]), context));
    store.SetFieldRevision(refs[70], title, 5);
    store.MarkAllDirty(refs[70]);
    CHECK(store.Revision(refs[70]) == 5 && store.DirtyCount() == 1);
    store.Remove(refs[70]);
    CHECK(!store.Contains(refs[70]) && store.DirtyCount() == 0 && store.Count() == 129);
    auto again = store.Add(schema, FakeObject(500));
    REQUIRE(again);
    CHECK(again.Value() == refs[70]);
    CHECK(store.Revision(refs[70]) == 0 && store.FieldRevisions(refs[70])[title] == 0);
    CHECK(store.DirtyFields(refs[70]).IsEmpty() && !store.IsDirty(refs[70]));
    CHECK(schema->Schema().IsSame(title, store.State(refs[70]), store.State(refs[0])));

    // 옆 객체의 상태는 그대로다.
    REQUIRE(schema->Schema().Quantize(title, &text, store.State(refs[71]), context));
    CHECK(!schema->Schema().IsSame(title, store.State(refs[71]), store.State(refs[72])));
}

// 첫 값을 기다리는 것의 수는 자리를 비우고 다시 쓰는 동안에도 맞다.
TEST(NetStateStore_CountsStatesWithoutTheirFirstValues) {
    Scene scene;
    const auto schema = scene.SchemaOf(TypeIdOf<ReplicatedWriter>());
    NetStateStore store;
    NetStateRef refs[3];
    for (uint32 index = 0; index < 3; ++index) {
        auto added = store.Add(schema, FakeObject(index));
        REQUIRE(added);
        refs[index] = added.Value();
    }

    CHECK(store.PendingCreations() == 0);
    store.SetCreation(refs[0], NetRevisionPending);
    store.SetCreation(refs[0], NetRevisionPending);
    CHECK(store.PendingCreations() == 1);
    store.SetCreation(refs[1], NetRevisionPending);
    store.SetCreation(refs[2], 4);
    CHECK(store.PendingCreations() == 2);
    store.SetCreation(refs[0], 5);
    store.SetCreation(refs[0], 6);
    CHECK(store.PendingCreations() == 1);

    // 기다리던 채로 빠진 자리를 다시 써도 한 번만 뺀다.
    store.Remove(refs[1]);
    CHECK(store.PendingCreations() == 0);
    store.Remove(refs[2]);
    CHECK(store.PendingCreations() == 0);
    auto again = store.Add(schema, FakeObject(7));
    REQUIRE(again);
    CHECK((again.Value() == refs[1] && store.PendingCreations() == 0));
    store.SetCreation(refs[1], 7);
    CHECK(store.PendingCreations() == 0);
    store.SetCreation(refs[1], NetRevisionPending);
    CHECK(store.PendingCreations() == 1);
    store.Remove(refs[1]);
    store.Remove(refs[0]);
    CHECK((store.PendingCreations() == 0 && store.ReleaseEmptyPools() == 1));
}

// 바뀐 필드의 표시는 필드 수만큼만 가진다. word의 경계와 옆 객체를 넘지 않는다.
TEST(NetStateStore_WideTypesMarkEveryField) {
    constexpr usize FieldCount = 130;
    constexpr usize ObjectCount = 65;
    Scene scene;
    Array<NetValueShape> shapes(scene.allocator);
    REQUIRE(shapes.TryResize(FieldCount));
    for (usize index = 0; index < shapes.Size(); ++index) {
        shapes[index].id = Guid{7, index};
        shapes[index].kind = ValueKind::Bool;
    }

    auto lease = scene.types.Acquire(TypeIdOf<ReplicatedWriter>());
    REQUIRE(lease);
    auto fields = NetSchema::TryMake({.fields = shapes.View()});
    REQUIRE(fields);
    auto made = SharedPtr<NetTypeSchema>::TryMake(
        scene.allocator, Move(lease.Value()), Move(fields.Value()),
        Array<NetRpcSchema>(scene.allocator), Array<TypeLease>(scene.allocator));
    REQUIRE(made);
    const SharedPtr<const NetTypeSchema> schema(Move(made.Value()));
    NetStateStore store;
    NetStateRef refs[ObjectCount];
    for (uint32 index = 0; index < ObjectCount; ++index) {
        auto added = store.Add(schema, FakeObject(index));
        REQUIRE(added);
        refs[index] = added.Value();
    }

    const auto countOf = [&store](NetStateRef ref) noexcept {
        const NetFieldMask dirty = store.DirtyFields(ref);
        usize count = 0;
        for (usize field = 0; field < NetMaxSchemaFields; ++field) {
            count += dirty.Test(field) ? 1 : 0;
        }

        return count;
    };
    store.MarkDirty(refs[1], {.first = 60, .count = 8});
    CHECK(countOf(refs[0]) == 0 && countOf(refs[1]) == 8 && countOf(refs[2]) == 0);
    for (usize field = 60; field < 68; ++field) {
        CHECK(store.DirtyFields(refs[1]).Test(field));
    }

    // chunk의 마지막 객체다. 뒤의 순번과 겹치지 않는다.
    store.MarkAllDirty(refs[63]);
    CHECK(countOf(refs[63]) == FieldCount && countOf(refs[62]) == 0 && countOf(refs[64]) == 0);
    CHECK(store.FieldRevisions(refs[0])[0] == 0 && store.FieldRevisions(refs[63])[0] == 0);
    store.SetFieldRevision(refs[0], 0, 9);
    store.SetFieldRevision(refs[63], FieldCount - 1, 9);
    CHECK(countOf(refs[63]) == FieldCount && countOf(refs[0]) == 0);

    NetFieldMask remaining;
    remaining.Set(FieldCount - 1);
    store.KeepDirty(refs[63], remaining);
    CHECK(countOf(refs[63]) == 1 && store.DirtyFields(refs[63]).Test(FieldCount - 1));
    CHECK(store.IsDirty(refs[63]) && store.DirtyCount() == 2);
    store.Remove(refs[63]);
    auto again = store.Add(schema, FakeObject(500));
    REQUIRE((again && again.Value() == refs[63]));
    CHECK(countOf(refs[63]) == 0 && !store.IsDirty(refs[63]));
    store.KeepDirty(refs[1], NetFieldMask{});
    CHECK(countOf(refs[1]) == 0 && store.DirtyCount() == 0);
}

TEST(NetStateStore_PoolsFollowSchemas) {
    Scene scene;
    NetStateStore store;
    const auto writer = scene.SchemaOf(TypeIdOf<ReplicatedWriter>());
    const auto child = scene.SchemaOf(TypeIdOf<ReplicatedWriterChild>());
    auto first = store.Add(writer, FakeObject(1));
    auto second = store.Add(child, FakeObject(2));
    REQUIRE(first && second);
    CHECK(first.Value().pool != second.Value().pool);
    CHECK(store.Type(second.Value()).Get() == child.Get());
    CHECK(store.FieldRevisions(second.Value()).Size() ==
          store.FieldRevisions(first.Value()).Size() + 1);
    CHECK(store.ReleaseEmptyPools() == 0);
    store.Remove(first.Value());
    CHECK(store.ReleaseEmptyPools() == 1);
    CHECK(!store.Contains(first.Value()) && store.Contains(second.Value()));
    // 비운 자리를 다음 schema가 쓴다.
    auto third = store.Add(writer, FakeObject(3));
    REQUIRE(third);
    CHECK(third.Value().pool == first.Value().pool);
}

TEST(NetStateStore_AllocationFailuresChangeNothing) {
    Scene scene;
    const auto schema = scene.SchemaOf(TypeIdOf<ReplicatedWriter>());
    SystemAllocator system;
    {
        rocks::test::NFailAllocator failing(system);
        ScopedNetAllocatorOverride scope(failing);
        NetStateStore store;
        bool succeeded = false;
        for (uint32 attempt = 1; attempt < 50 && !succeeded; ++attempt) {
            failing.FailOnAttempt(attempt);
            auto added = store.Add(schema, FakeObject(attempt));
            failing.DisableFailure();
            succeeded = static_cast<bool>(added);
            CHECK(added || added.Error() == ErrorCode::OutOfMemory);
            CHECK(store.Count() == (succeeded ? 1u : 0u));
            CHECK(store.ReleaseEmptyPools() == 0); // 방금 만든 pool도 남지 않는다
        }

        CHECK(succeeded);
    }

    CHECK(system.Stats().liveAllocations == 0);
}

TEST(NetStateCapture_FirstPassSendsEveryFieldOfANewObject) {
    Scene scene;
    NetStateStore store;
    NetStatBlock stats;
    REQUIRE(stats.TryInitialize(NetStatScope::Host));
    const NetValueContext context{.stats = &stats};
    {
        NetStateCapture capture(scene.registry, scene.access, scene.schemas, store);
        auto root = scene.Make<ReplicatedWriter>();
        CHECK(capture.Add(root.Handle(), NetStateOrigin::Spawned, context).Error() ==
              ErrorCode::InvalidArgument); // 아직 붙지 않았다
        REQUIRE(capture.TryAttach());
        auto added = capture.Add(root.Handle(), NetStateOrigin::Spawned, context);
        REQUIRE(added);
        const NetStateRef ref = added.Value();
        CHECK(capture.Add(root.Handle(), NetStateOrigin::Spawned, context).Error() ==
              ErrorCode::AlreadyExists);
        CHECK(capture.Find(root.Handle()) == ref && store.Creation(ref) == NetRevisionPending);
        CHECK(capture.Capture(0, context).Error() == ErrorCode::InvalidArgument);
        CHECK(capture.Capture(NetRevisionPending, context).Error() == ErrorCode::InvalidArgument);

        // 값이 모두 schema의 처음 상태와 같지만 모든 필드가 바뀐 것이다.
        auto first = capture.Capture(3, context);
        REQUIRE(first);
        const auto fields = static_cast<uint32>(store.FieldRevisions(ref).Size());
        CHECK(first.Value().objects == 1 && first.Value().fields == fields);
        CHECK(first.Value().unchanged == 0);
        REQUIRE(capture.Changed().Size() == 1);
        CHECK(capture.Changed()[0] == ref);
        CHECK(store.Creation(ref) == 3 && store.Revision(ref) == 3);
        for (const uint32 revision : store.FieldRevisions(ref)) {
            CHECK(revision == 3);
        }

        // 바뀐 것이 없으면 아무 객체도 보지 않는다.
        auto idle = capture.Capture(4, context);
        REQUIRE(idle);
        CHECK(idle.Value().objects == 0 && capture.Changed().IsEmpty());
        CHECK(capture.Capture(4, context).Error() == ErrorCode::InvalidArgument); // 같은 순번
        CHECK(stats.Value(StatReplObjects) == 1.0);
        CHECK(stats.Total(StatReplDirtyObjects) == 1 && stats.Total(StatReplQuantized) == fields);
        CHECK(stats.Total(StatReplUnchanged) == 0);
    }

    CHECK(store.Count() == 0);
}

// 여럿을 한 번에 빌려 담는다. 없어진 것이 섞여도 나머지를 자리 순서로 담고, 읽을 수 없으면 아무것도
// 잃지 않는다.
TEST(NetStateCapture_LongPassesSkipOnlyWhatIsGone) {
    constexpr uint32 Count = 150;
    Scene scene;
    NetStateStore store;
    const NetValueContext context;
    NetStateCapture capture(scene.registry, scene.access, scene.schemas, store);
    REQUIRE(capture.TryAttach());
    Array<RootRef<ReplicatedWriter>> roots(scene.allocator);
    for (uint32 index = 0; index < Count; ++index) {
        REQUIRE(roots.TryPushBack(scene.Make<ReplicatedWriter>()));
        REQUIRE(capture.Add(roots[index].Handle(), NetStateOrigin::Spawned, context));
    }

    // 첫 값을 담기 전에 없어진 것은 빠진다. 묶음의 처음과 끝에도 있다.
    const auto isLost = [](uint32 index) noexcept {
        return index % 7 == 3 || index == 0 || index == 63 || index == 64 || index == 149;
    };
    uint32 lost = 0;
    for (uint32 index = 0; index < Count; ++index) {
        if (isLost(index)) {
            ++lost;
            REQUIRE(scene.registry.RequestDestroy(scene.access, roots[index].Handle()));
        }
    }

    {
        // 다른 World의 문맥에서는 읽을 수 없다. 모두 다음 패스에 그대로 남는다.
        const ObjectAccessScope scope(ObjectAccessContext{{0x4e535441, 2}});
        CHECK(capture.Capture(1, context).Error() == ErrorCode::WrongContext);
        CHECK((store.DirtyCount() == Count && capture.Changed().IsEmpty()));
        CHECK(capture.LostCount() == 0);
    }

    const auto isSorted = [&]() noexcept {
        const Span<const NetStateRef> changed = capture.Changed();
        for (usize index = 1; index < changed.Size(); ++index) {
            if (changed[index - 1].cell >= changed[index].cell) {
                return false;
            }
        }

        return true;
    };
    auto first = capture.Capture(2, context);
    REQUIRE(first);
    CHECK((first.Value().objects == Count - lost && capture.Changed().Size() == Count - lost));
    CHECK((capture.LostCount() == lost && store.Count() == Count - lost && isSorted()));
    CHECK((store.DirtyCount() == 0 && store.PendingCreations() == 0));

    // 담은 뒤에 없어진 것은 마지막 값으로 남는다. 다시 보지 않는다.
    uint32 changed = 0;
    for (uint32 index = 0; index < Count; ++index) {
        if (isLost(index)) {
            CHECK(!capture.Find(roots[index].Handle()).IsValid());
            continue;
        }

        REQUIRE(scene.Get(roots[index]).SetSpeed(static_cast<int32>(index) + 1));
        if (index % 5 == 1) {
            REQUIRE(scene.registry.RequestDestroy(scene.access, roots[index].Handle()));
        } else {
            ++changed;
        }
    }

    auto second = capture.Capture(3, context);
    REQUIRE(second);
    CHECK((second.Value().objects == changed && capture.Changed().Size() == changed));
    CHECK((isSorted() && store.DirtyCount() == 0 && store.Count() == Count - lost));
    for (uint32 index = 0; index < Count; ++index) {
        const NetStateRef ref = capture.Find(roots[index].Handle());
        CHECK((isLost(index) || store.Revision(ref) == (index % 5 == 1 ? 2u : 3u)));
    }
}

// 한 패스에 많이 바뀐 뒤에도 그 목록을 끝까지 쥐지 않는다.
TEST(NetStateCapture_ABurstIsGivenBack) {
    constexpr usize Count = NetListTrim::LeastItems * 2;
    SystemAllocator system;
    BinnedAllocator heap(system);
    ScopedNetAllocatorOverride scope(heap);
    Scene scene;
    NetStateStore store;
    NetStateCapture capture(scene.registry, scene.access, scene.schemas, store);
    REQUIRE(capture.TryAttach());
    Array<RootRef<ReplicatedWriter>> roots(scene.allocator);
    for (usize index = 0; index < Count; ++index) {
        REQUIRE(roots.TryPushBack(scene.Make<ReplicatedWriter>()));
        REQUIRE(capture.Add(roots.Last().Handle(), NetStateOrigin::Spawned, {}));
    }

    REQUIRE(capture.Capture(1, {}));
    CHECK(capture.Changed().Size() == Count);
    const usize burst = heap.Stats().liveBytes;
    uint32 revision = 1;
    for (uint32 pass = 0; pass < NetListTrim::Window * 2; ++pass) {
        REQUIRE(capture.Capture(++revision, {}));
    }

    CHECK(heap.Stats().liveBytes + Count * sizeof(NetStateRef) <= burst);
    capture.MarkAllDirty(roots[0].Handle());
    REQUIRE(capture.Capture(++revision, {}));
    for (const RootRef<ReplicatedWriter>& root : roots) {
        capture.Remove(root.Handle());
    }
}

TEST(NetStateCapture_OnlyChangedFieldsGetTheRevision) {
    Scene scene;
    NetStateStore store;
    const NetValueContext context;
    {
        NetStateCapture capture(scene.registry, scene.access, scene.schemas, store);
        REQUIRE(capture.TryAttach());
        auto root = scene.Make<ReplicatedWriterChild>();
        auto other = scene.Make<ReplicatedWriterChild>();
        ReplicatedWriterChild& writer = scene.Get(root);
        auto added = capture.Add(root.Handle(), NetStateOrigin::Spawned, context);
        REQUIRE(added && capture.Add(other.Handle(), NetStateOrigin::Spawned, context));
        const NetStateRef ref = added.Value();
        REQUIRE(capture.Capture(1, context));
        CHECK(capture.Changed().Size() == 2);

        const NetSchema& schema = store.Type(ref)->Schema();
        const usize speed = FieldNamed(schema, "speed");
        const usize bonus = FieldNamed(schema, "bonus");
        const usize damage = FieldNamed(schema, "damage");
        REQUIRE(writer.SetSpeed(5));
        writer.AddBonus(2);
        CHECK(store.IsDirty(ref) && store.DirtyFields(ref).Test(speed) &&
              store.DirtyFields(ref).Test(bonus) && !store.DirtyFields(ref).Test(damage));
        auto second = capture.Capture(2, context);
        REQUIRE(second);
        CHECK(second.Value().objects == 1 && second.Value().fields == 2 &&
              second.Value().unchanged == 0);
        CHECK(capture.Changed().Size() == 1);
        CHECK(store.FieldRevisions(ref)[speed] == 2 && store.FieldRevisions(ref)[bonus] == 2);
        CHECK(store.FieldRevisions(ref)[damage] == 1 && store.Revision(ref) == 2);
        CHECK(store.Creation(ref) == 1);

        // 바뀌었다가 돌아온 값이다.
        REQUIRE(writer.SetSpeed(6) && writer.SetSpeed(5));
        auto third = capture.Capture(3, context);
        REQUIRE(third);
        CHECK(third.Value().fields == 1 && third.Value().unchanged == 1);
        CHECK(capture.Changed().IsEmpty() && store.FieldRevisions(ref)[speed] == 2);

        // NetSplit 필드를 표시하면 멤버 모두를 다시 본다. 순번은 바뀐 멤버만 받는다.
        auto lease = scene.types.Acquire(TypeIdOf<ReplicatedWriterChild>());
        REQUIRE(lease);
        const Guid hit = lease.Value()
                             .Schema()
                             .fields[lease.Value().NetFieldAt(schema.Fields()[damage].source)]
                             .id;
        writer.hit.damage = 70;
        REQUIRE(scene.registry.MarkNetDirty(scene.access, root.Handle(), hit));
        auto fourth = capture.Capture(4, context);
        REQUIRE(fourth);
        CHECK(fourth.Value().fields == 3 && fourth.Value().unchanged == 2);
        CHECK(store.FieldRevisions(ref)[damage] == 4);
        CHECK(store.FieldRevisions(ref)[FieldNamed(schema, "point")] == 1);

        // 직접 대입은 표시 없이는 보이지 않는다.
        writer.speed = 90;
        auto fifth = capture.Capture(5, context);
        REQUIRE(fifth);
        CHECK(fifth.Value().objects == 0);
        capture.MarkAllDirty(root.Handle());
        REQUIRE(capture.Capture(6, context));
        CHECK(store.FieldRevisions(ref)[speed] == 6);
    }

    CHECK(store.Count() == 0);
}

TEST(NetStateCapture_BaselineValuesAreRevisionZero) {
    Scene scene;
    NetStateStore store;
    const NetValueContext context;
    NetStateCapture capture(scene.registry, scene.access, scene.schemas, store);
    REQUIRE(capture.TryAttach());
    auto root = scene.Make<ReplicatedWriter>();
    ReplicatedWriter& writer = scene.Get(root);
    REQUIRE(writer.SetSpeed(25));
    auto added = capture.Add(root.Handle(), NetStateOrigin::Baseline, context);
    REQUIRE(added);
    const NetStateRef ref = added.Value();
    CHECK(!store.IsDirty(ref) && store.Creation(ref) == 0 && store.Revision(ref) == 0);
    auto idle = capture.Capture(1, context);
    REQUIRE(idle);
    CHECK(idle.Value().objects == 0);
    // 이미 담은 값이라 다시 봐도 같다.
    capture.MarkAllDirty(root.Handle());
    auto same = capture.Capture(2, context);
    REQUIRE(same);
    CHECK(same.Value().unchanged == same.Value().fields && capture.Changed().IsEmpty());
    REQUIRE(writer.SetSpeed(26));
    REQUIRE(capture.Capture(3, context));
    CHECK(store.Revision(ref) == 3 && capture.Changed().Size() == 1);
}

TEST(NetStateCapture_RejectedAndFailedFieldsKeepTheLastState) {
    Scene scene;
    SystemAllocator system;
    rocks::test::NFailAllocator failing(system);
    {
        ScopedNetAllocatorOverride scope(failing);
        NetSchemaCache schemas;
        NetStateStore store;
        NetStatBlock stats;
        REQUIRE(stats.TryInitialize(NetStatScope::Host));
        const NetValueContext context{.stats = &stats};
        NetStateCapture capture(scene.registry, scene.access, schemas, store);
        REQUIRE(capture.TryAttach());
        auto root = scene.Make<ReplicatedWriter>();
        ReplicatedWriter& writer = scene.Get(root);
        REQUIRE(writer.title.TryAssign("Ann"));
        auto added = capture.Add(root.Handle(), NetStateOrigin::Spawned, context);
        REQUIRE(added);
        const NetStateRef ref = added.Value();
        const usize title = FieldNamed(store.Type(ref)->Schema(), "title");

        // 새 객체의 필드 하나를 담지 못하면 객체 전체를 다음 패스로 미룬다.
        REQUIRE(capture.Capture(1, NetValueContext{})); // 목록 자리를 먼저 잡는다
        CHECK(store.Creation(ref) == 1);
        auto lateRoot = scene.Make<ReplicatedWriter>();
        REQUIRE(scene.Get(lateRoot).title.TryAssign("Bob"));
        auto late = capture.Add(lateRoot.Handle(), NetStateOrigin::Spawned, context);
        REQUIRE(late);
        failing.FailOnAttempt(1);
        auto failed = capture.Capture(2, context);
        failing.DisableFailure();
        REQUIRE(failed);
        CHECK(failed.Value().deferred == 1 && capture.Changed().IsEmpty());
        CHECK(store.Creation(late.Value()) == NetRevisionPending && store.IsDirty(late.Value()));
        REQUIRE(capture.Capture(3, context));
        CHECK(store.Creation(late.Value()) == 3 && capture.Changed().Size() == 1);
        for (const uint32 revision : store.FieldRevisions(late.Value())) {
            CHECK(revision == 3);
        }

        auto lease = scene.types.Acquire(TypeIdOf<ReplicatedWriter>());
        REQUIRE(lease);
        const Guid id =
            lease.Value()
                .Schema()
                .fields[lease.Value().NetFieldAt(store.Type(ref)->Schema().Fields()[title].source)]
                .id;
        // 이미 있는 객체는 실패한 필드만 남는다.
        REQUIRE(writer.title.TryAssign("Cat"));
        REQUIRE(writer.SetSpeed(8));
        REQUIRE(scene.registry.MarkNetDirty(scene.access, root.Handle(), id));
        failing.FailOnAttempt(1);
        failed = capture.Capture(4, context);
        failing.DisableFailure();
        REQUIRE(failed);
        CHECK(failed.Value().deferred == 1 && capture.Changed().Size() == 1);
        CHECK(store.FieldRevisions(ref)[title] == 1 && store.DirtyFields(ref).Test(title));
        REQUIRE(capture.Capture(5, context));
        CHECK(store.FieldRevisions(ref)[title] == 5 && !store.IsDirty(ref));

        // 상한(8 byte)을 넘은 문자열은 보내지 않는다. 값이 다시 쓰일 때까지 두고 다시 하지 않는다.
        REQUIRE(writer.title.TryAssign("Much too long"));
        REQUIRE(scene.registry.MarkNetDirty(scene.access, root.Handle(), id));
        auto rejected = capture.Capture(6, context);
        REQUIRE(rejected);
        CHECK(rejected.Value().deferred == 0 && capture.Changed().IsEmpty());
        CHECK(!store.IsDirty(ref) && store.FieldRevisions(ref)[title] == 5);
        CHECK(stats.Total(StatQuantizeRejected) == 1);
    }

    CHECK(system.Stats().liveAllocations == 0);
}

TEST(NetStateCapture_FollowsTheObjectLife) {
    Scene scene;
    NetStateStore store;
    const NetValueContext context;
    NetStateCapture capture(scene.registry, scene.access, scene.schemas, store);
    REQUIRE(capture.TryAttach());
    CHECK(capture.Add(ObjectHandle{}, NetStateOrigin::Spawned, context).Error() ==
          ErrorCode::StaleHandle);
    auto bits = scene.Make<ReplicatedSwitch>();
    // 만들 수 없는 schema는 아무것도 남기지 않는다.
    CHECK(capture.Add(bits.Handle(), NetStateOrigin::Spawned, context).Error() ==
          ErrorCode::Unsupported);
    CHECK(store.Count() == 0 && scene.registry.Stats().netWatchedObjects == 0);

    auto root = scene.Make<ReplicatedWriter>();
    const ObjectHandle object = root.Handle();
    REQUIRE(capture.Add(object, NetStateOrigin::Spawned, context));
    REQUIRE(capture.Capture(1, context));
    capture.Remove(object);
    capture.Remove(object);
    CHECK(!capture.Find(object).IsValid() && store.Count() == 0);
    CHECK(!scene.registry.IsNetDirtyWatched(object));

    // 파괴 요청된 객체는 마지막 상태로 남고 다시 읽지 않는다.
    auto added = capture.Add(object, NetStateOrigin::Spawned, context);
    REQUIRE(added);
    REQUIRE(capture.Capture(2, context));
    REQUIRE(scene.Get(root).SetSpeed(4));
    REQUIRE(scene.registry.RequestDestroy(scene.access, object));
    auto skipped = capture.Capture(3, context);
    REQUIRE(skipped);
    CHECK(skipped.Value().objects == 0 && !store.IsDirty(added.Value()));
    CHECK(store.Revision(added.Value()) == 2);

    // 빼지 않은 객체도 회수되면 스스로 빠진다.
    root.Reset();
    REQUIRE(scene.registry.Collect(scene.access));
    CHECK(store.Count() == 0 && !capture.Find(object).IsValid());
    auto next = scene.Make<ReplicatedWriter>();
    CHECK(next.Handle().slot == object.slot);
    CHECK(!capture.Find(next.Handle()).IsValid());
}

TEST(NetStateCapture_ReplacedTypesStartOver) {
    Scene scene;
    NetStateStore store;
    const NetValueContext context;
    NetStateCapture capture(scene.registry, scene.access, scene.schemas, store);
    REQUIRE(capture.TryAttach());
    auto root = scene.Make<ReplicatedWriterChild>();
    REQUIRE(scene.Get(root).SetSpeed(12));
    auto added = capture.Add(root.Handle(), NetStateOrigin::Spawned, context);
    REQUIRE(added);
    REQUIRE(capture.Capture(1, context));
    REQUIRE(scene.types.RegisterRevision(scene.childToken,
                                         GeneratedType<ReplicatedWriterChild>::Schema(),
                                         GeneratedType<ReplicatedWriterChild>::Ops()));
    auto next = scene.types.Acquire(TypeIdOf<ReplicatedWriterChild>());
    REQUIRE(next);
    REQUIRE(scene.registry.ReplaceRevision(scene.access, root.Handle(), next.Value()));
    const NetStateRef moved = capture.Find(root.Handle());
    REQUIRE(moved.IsValid());
    CHECK(!(moved == added.Value()) && store.Count() == 1);
    CHECK(store.Type(moved)->Type().Revision() == next.Value().Revision());
    REQUIRE(capture.Capture(2, context));
    CHECK(store.Creation(moved) == 2 && store.Revision(moved) == 2);
    CHECK(store.ReleaseEmptyPools() == 1);
}

// 객체 안 필드의 복제 지정자가 다른 판으로는 객체를 옮길 수 없다. 거절된 객체는 그대로 복제한다.
TEST(NetStateCapture_ReplacementsKeepTheNetSpecifiers) {
    Scene scene;
    NetStateStore store;
    const NetValueContext context;
    NetStateCapture capture(scene.registry, scene.access, scene.schemas, store);
    REQUIRE(capture.TryAttach());
    auto root = scene.Make<ReplicatedInventory>();
    auto added = capture.Add(root.Handle(), NetStateOrigin::Spawned, context);
    REQUIRE(added);
    REQUIRE(capture.Capture(1, context));

    TypeSchema schema = GeneratedType<ReplicatedInventory>::Schema();
    Array<FieldSchema> fields(scene.allocator);
    FieldNetMeta changed{};
    for (const FieldSchema& field : schema.fields) {
        REQUIRE(fields.TryPushBack(field));
        if (StringView(field.name.Data(), field.name.Size()) == "bytes") {
            changed = *field.net;
            changed.maxCount = 4;
            fields.Last().net = &changed;
        }
    }

    REQUIRE(changed.maxCount == 4);
    schema.fields = fields.View();
    REQUIRE(scene.types.RegisterRevision(scene.inventoryToken, schema,
                                         GeneratedType<ReplicatedInventory>::Ops()));
    auto next = scene.types.Acquire(TypeIdOf<ReplicatedInventory>());
    REQUIRE(next);
    auto replaced = scene.registry.ReplaceRevision(scene.access, root.Handle(), next.Value());
    CHECK(!replaced && replaced.Error() == ErrorCode::TypeMismatch);
    CHECK(capture.Find(root.Handle()) == added.Value());
    REQUIRE(scene.Get(root).order.TryPushBack(3));
    auto pass = capture.Capture(2, context);
    REQUIRE(pass);
    CHECK(pass.Value().objects == 1 && store.Revision(added.Value()) == 2);
}

TEST(NetStateCapture_FailedReplacementsStopReplicating) {
    Scene scene;
    SystemAllocator system;
    rocks::test::NFailAllocator failing(system);
    {
        ScopedNetAllocatorOverride scope(failing);
        NetSchemaCache schemas;
        NetStateStore store;
        const NetValueContext context;
        NetStateCapture capture(scene.registry, scene.access, schemas, store);
        REQUIRE(capture.TryAttach());
        auto root = scene.Make<ReplicatedWriterChild>();
        uint32 revision = 0;
        uint32 failures = 0;
        bool moved = false;
        for (uint32 attempt = 1; attempt < 100 && !moved; ++attempt) {
            if (!capture.Find(root.Handle()).IsValid()) {
                REQUIRE(capture.Add(root.Handle(), NetStateOrigin::Spawned, context));
            }

            REQUIRE(capture.Capture(++revision, context));
            auto registered = scene.types.RegisterRevision(
                scene.childToken, GeneratedType<ReplicatedWriterChild>::Schema(),
                GeneratedType<ReplicatedWriterChild>::Ops());
            REQUIRE(registered);
            scene.childToken = registered.Value();
            auto next = scene.types.Acquire(TypeIdOf<ReplicatedWriterChild>());
            REQUIRE(next);
            failing.FailOnAttempt(attempt);
            auto replaced =
                scene.registry.ReplaceRevision(scene.access, root.Handle(), next.Value());
            failing.DisableFailure();
            REQUIRE(replaced); // 타입은 바뀐다. 멈추는 것은 복제뿐이다
            moved = capture.Find(root.Handle()).IsValid();
            CHECK(moved == scene.registry.IsNetDirtyWatched(root.Handle()));
            CHECK(store.Count() == (moved ? 1u : 0u) && capture.Changed().IsEmpty());
            if (moved) {
                continue;
            }

            ++failures;
            REQUIRE(scene.Get(root).SetSpeed(static_cast<int32>(attempt)));
            auto idle = capture.Capture(++revision, context);
            REQUIRE(idle);
            CHECK(idle.Value().objects == 0);
        }

        CHECK(moved && failures > 0);
    }
}

TEST(NetStateCapture_ChangedForgetsLostObjects) {
    Scene scene;
    NetStateStore store;
    const NetValueContext context;
    NetStateCapture capture(scene.registry, scene.access, scene.schemas, store);
    REQUIRE(capture.TryAttach());
    RootRef<ReplicatedWriter> roots[4];
    NetStateRef refs[4];
    for (usize index = 0; index < 4; ++index) {
        roots[index] = scene.Make<ReplicatedWriter>();
        auto added = capture.Add(roots[index].Handle(), NetStateOrigin::Spawned, context);
        REQUIRE(added);
        refs[index] = added.Value();
    }

    REQUIRE(capture.Capture(1, context));
    CHECK(capture.Changed().Size() == 4);
    capture.Remove(roots[1].Handle());
    CHECK(capture.Changed().Size() == 3);
    roots[3].Reset();
    REQUIRE(scene.registry.Collect(scene.access));
    REQUIRE(capture.Changed().Size() == 2);
    CHECK(capture.Changed()[0] == refs[0] && capture.Changed()[1] == refs[2]);

    // 비운 자리를 새 객체가 써도 목록에 들지 않는다.
    auto next = scene.Make<ReplicatedWriter>();
    auto added = capture.Add(next.Handle(), NetStateOrigin::Spawned, context);
    REQUIRE(added);
    CHECK(added.Value() == refs[1] || added.Value() == refs[3]);
    CHECK(capture.Changed().Size() == 2);
}

TEST(NetStateCapture_VerifyDirtyFindsUnmarkedWrites) {
    Scene scene;
    NetStateStore store;
    NetStatBlock stats;
    REQUIRE(stats.TryInitialize(NetStatScope::Host));
    const NetValueContext context{.stats = &stats};
    NetStateCapture capture(scene.registry, scene.access, scene.schemas, store);
    REQUIRE(capture.TryAttach());
    auto root = scene.Make<ReplicatedWriter>();
    auto other = scene.Make<ReplicatedWriter>();
    ReplicatedWriter& writer = scene.Get(root);
    auto added = capture.Add(root.Handle(), NetStateOrigin::Spawned, context);
    REQUIRE(added && capture.Add(other.Handle(), NetStateOrigin::Spawned, context));
    const auto verify = [&](uint32 portion) noexcept {
        auto missed = capture.VerifyDirty(portion, context);
        CHECK(missed);
        return missed ? missed.Value() : NumericLimits<uint32>::Max();
    };
    CHECK(capture.VerifyDirty(0, context).Error() == ErrorCode::InvalidArgument);
    writer.speed = 3;
    CHECK(verify(1) == 0); // 첫 패스를 기다린다
    REQUIRE(capture.Capture(1, context));
    CHECK(verify(1) == 0);

    writer.speed = 4;
    writer.hit.damage = 9;
    CHECK(verify(1) == 2 && verify(1) == 2); // 고치지 않으므로 다시 찾는다
    CHECK(stats.Total(StatReplMissedDirty) == 4 && !store.IsDirty(added.Value()));
    writer.hit.damage = 0;
    // 나눠 살펴도 한 바퀴에 한 번은 찾는다.
    uint32 found = 0;
    for (uint32 step = 0; step < 2048; ++step) {
        found += verify(2048);
    }

    CHECK(found == 2048 / 1024);

    // 표시된 필드와 양자화할 수 없는 값은 세지 않는다.
    REQUIRE(writer.SetSpeed(5));
    CHECK(verify(1) == 0);
    REQUIRE(capture.Capture(2, context));
    REQUIRE(writer.title.TryAssign("Much too long"));
    CHECK(verify(1) == 0 && stats.Total(StatQuantizeRejected) == 0);
    REQUIRE(writer.title.TryAssign("Ann"));
    CHECK(verify(1) == 1);
    REQUIRE(scene.registry.RequestDestroy(scene.access, root.Handle()));
    CHECK(verify(1) == 0);
}

TEST(NetStateCapture_ContainerElementsGetTheRevision) {
    Scene scene;
    NetStateStore store;
    const NetValueContext context;
    NetStateCapture capture(scene.registry, scene.access, scene.schemas, store);
    REQUIRE(capture.TryAttach());
    auto root = scene.Make<ReplicatedInventory>();
    ReplicatedInventory& inventory = scene.Get(root);
    for (int32 value = 0; value < 8; ++value) {
        REQUIRE(inventory.order.TryPushBack(value));
    }

    // 배치된 객체다. 양쪽이 같은 값에서 시작한다.
    auto added = capture.Add(root.Handle(), NetStateOrigin::Baseline, context);
    REQUIRE(added);
    const NetStateRef ref = added.Value();
    const NetSchema& schema = store.Type(ref)->Schema();
    const usize order = FieldNamed(schema, "order");
    auto client = store.Add(store.Type(ref), FakeObject(900));
    REQUIRE(client);
    REQUIRE(schema.Quantize(order, &inventory.order, store.State(client.Value()), context));
    const auto send = [&](uint32 since) noexcept {
        uint8 wire[256] = {};
        NetBitWriter writer(Span<uint8>(wire, sizeof(wire)));
        schema.WriteSince(order, store.State(ref), since, writer, NetAudience::Observer, context);
        NetBitReader reader(writer.View());
        CHECK(schema.Read(order, reader, store.State(client.Value()), NetAudience::Observer,
                          context));
        CHECK(schema.IsSame(order, store.State(ref), store.State(client.Value())));
        return writer.BitPosition();
    };
    REQUIRE(inventory.order.TrySet(3, 500));
    REQUIRE(capture.Capture(1, context));
    CHECK(store.FieldRevisions(ref)[order] == 1);
    const usize full = send(0);
    REQUIRE(inventory.order.TryPushBack(9));
    REQUIRE(capture.Capture(2, context));
    // 원소 하나: 앞 bit, 원소 수 11, ID 8, 값 10, 지운 수 11
    CHECK(send(1) == 1 + 11 + 8 + 10 + 11 && send(1) < full);
    REQUIRE(inventory.order.TryRemoveAt(0) && inventory.order.TryPushBack(10));
    REQUIRE(capture.Capture(3, context));
    CHECK(send(2) == 1 + 11 + 8 + 10 + 11 + 8);
}

} // namespace net_state_tests_file
} // namespace rocks::net::test
