#include "NetValueTestSupport.h"

#include <ReflectionTestFixtures/ReplicatedFixture.generated.h>
#include <CoreTypeBindings/CoreTypeBindings.module.generated.h>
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
using reflection_fixture::ReplicatedLinks;
using reflection_fixture::ReplicatedWriter;
using reflection_fixture::ReplicatedWriterChild;

struct Scene {
    Scene() noexcept
        : types(allocator), bindings(types, allocator),
          registry(allocator, types, {0x4e535441, 1}) {
        REQUIRE(generated::CoreTypeBindings::RegisterModuleTypes(bindings));
        REQUIRE(GeneratedType<ReplicatedHit>::Register(types));
        REQUIRE(GeneratedType<ReplicatedWriter>::Register(types));
        auto child = GeneratedType<ReplicatedWriterChild>::Register(types);
        REQUIRE(child);
        childToken = child.Value();
        REQUIRE(GeneratedType<ReplicatedLinks>::Register(types));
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
    auto links = scene.Make<ReplicatedLinks>();
    // 만들 수 없는 schema는 아무것도 남기지 않는다.
    CHECK(capture.Add(links.Handle(), NetStateOrigin::Spawned, context).Error() ==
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

} // namespace net_state_tests_file
} // namespace rocks::net::test
