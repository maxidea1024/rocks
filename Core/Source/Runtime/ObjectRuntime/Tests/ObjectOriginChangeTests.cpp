#include <ReflectionTestFixtures/SubobjectFixture.generated.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/ConstructionContext.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <Platform/Fatal.h>
#include <Platform/Thread.h>
#include <TestSupport/Test.h>

// 생성 출처 바꾸기(ObjectRegistry::SetOrigin — Docs/Design/Prefab 16.31절 PF7e0) 시험이다:
// Default·PrefabNode·InstanceAdded 사이만 바뀌고 ClassSubobject·Runtime은 그대로인지, 생존 객체만
// 받는지, 변경 표지를 올리지 않는지, 붙잡힌 슬롯이 바꾼 출처로 되살아나는지, 다른 스레드 접근이
// WrongThread인지다.
using namespace rocks;
using reflection_fixture::SubobjectOwner;
using reflection_fixture::SubobjectPart;
using reflection_fixture::SubobjectScenePart;

namespace object_origin_change_tests_file {

namespace {

constexpr TypeId OriginNodeType{0x4f5249474e4f4445ULL, 1};    // 'ORIGNODE'
constexpr TypeId OriginPackageType{0x4f52494750414b47ULL, 1}; // 'ORIGPAKG'
constexpr uint64 OriginContextBase = 0x4f524947;

struct OriginNode final : Object {};

struct OriginPackage final : Object {};

template <class T>
RuntimeTypeOps CompleteOriginOps() noexcept {
    RuntimeTypeOps ops = MakeRuntimeTypeOps<T>();
    ops.completeFieldLayout = true;
    return ops;
}

RegistryOptions OriginPackagePolicy() noexcept {
    RegistryOptions options;
    options.policy.packageNativeType = NativeTypeKey<OriginPackage>();
    options.policy.rejectWorldOnly = true;
    return options;
}

struct Fixture {
    explicit Fixture(Allocator& allocator, uint64 instance = 1,
                     RegistryOptions options = {}) noexcept
        : types(allocator), registry(allocator, types, {OriginContextBase, instance}, options) {
    }

    bool Start() noexcept {
        access = registry.OwnerAccess();
        return types.Register({OriginNodeType, 1, {}, {}}, CompleteOriginOps<OriginNode>())
                   .IsOk() &&
               types.Register({OriginPackageType, 1, {}, {}}, CompleteOriginOps<OriginPackage>())
                   .IsOk() &&
               GeneratedType<SubobjectPart>::Register(types) &&
               GeneratedType<SubobjectScenePart>::Register(types) &&
               GeneratedType<SubobjectOwner>::Register(types);
    }

    // origin 트랜잭션에서 outer 아래 name 노드를 만들어 root로 공개한다.
    Result<ObjectHandle> Make(ObjectOrigin origin, ObjectHandle outer, StringView name,
                              RootRef<Object>& root) noexcept {
        ConstructionContext transaction(registry, access);
        if (auto set = transaction.SetCreationOrigin(origin); !set) {
            return Result<ObjectHandle>::Failure(set.Error());
        }

        auto made = transaction.Create<Object>(OriginNodeType, outer, name);
        if (!made) {
            return made;
        }

        const ObjectHandle handle = made.Value();
        if (auto committed = transaction.Commit(Span<const ObjectHandle>(&handle, 1),
                                                Span<RootRef<Object>>(&root, 1));
            !committed) {
            return Result<ObjectHandle>::Failure(committed.Error());
        }

        return Result<ObjectHandle>::Success(handle);
    }

    ObjectOrigin OriginOf(ObjectHandle handle) noexcept {
        auto read = registry.GetOrigin(access, handle);
        CHECK(read);
        return read ? read.Value() : ObjectOrigin::Runtime;
    }

    ErrorCode SetError(ObjectHandle handle, ObjectOrigin origin) noexcept {
        auto changed = registry.SetOrigin(access, handle, origin);
        return changed ? ErrorCode::None : changed.Error();
    }

    TypeRegistry types;
    ObjectRegistry registry;
    ObjectAccessContext access;
};

struct WorkerProbe {
    ObjectRegistry* registry = nullptr;
    ObjectAccessContext access;
    ObjectHandle handle;
    ErrorCode error = ErrorCode::None;
};

void SetOriginFromWorker(void* raw) noexcept {
    auto& probe = *static_cast<WorkerProbe*>(raw);
    auto changed = probe.registry->SetOrigin(probe.access, probe.handle, ObjectOrigin::Default);
    probe.error = changed ? ErrorCode::None : changed.Error();
}

} // namespace

TEST(ObjectOrigin_SetBetweenPrefabOrigins) {
    SystemAllocator allocator;
    {
        Fixture fixture(allocator);
        REQUIRE(fixture.Start());
        RootRef<Object> root;
        auto node = fixture.Make(ObjectOrigin::PrefabNode, {}, "Chair", root);
        REQUIRE(node);
        CHECK(fixture.OriginOf(node.Value()) == ObjectOrigin::PrefabNode);
        // 세 출처 사이는 어느 방향이든 바뀐다.
        const ObjectOrigin sequence[] = {ObjectOrigin::Default,    ObjectOrigin::InstanceAdded,
                                         ObjectOrigin::PrefabNode, ObjectOrigin::InstanceAdded,
                                         ObjectOrigin::Default,    ObjectOrigin::PrefabNode};
        for (const ObjectOrigin next : sequence) {
            REQUIRE(fixture.registry.SetOrigin(fixture.access, node.Value(), next));
            CHECK(fixture.OriginOf(node.Value()) == next);
        }

        // 같은 출처로 바꾸기는 성공이고 그대로다.
        REQUIRE(fixture.registry.SetOrigin(fixture.access, node.Value(), ObjectOrigin::PrefabNode));
        CHECK(fixture.OriginOf(node.Value()) == ObjectOrigin::PrefabNode);
        root.Reset();
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

TEST(ObjectOrigin_SetRejectsFixedOrigins) {
    SystemAllocator allocator;
    {
        Fixture fixture(allocator);
        REQUIRE(fixture.Start());
        RootRef<Object> plainRoot;
        RootRef<Object> runtimeRoot;
        auto plain = fixture.Make(ObjectOrigin::Default, {}, "Plain", plainRoot);
        auto runtime = fixture.Make(ObjectOrigin::Runtime, {}, "Spawned", runtimeRoot);
        REQUIRE(plain && runtime);

        RootRef<Object> ownerRoot;
        ObjectHandle part{};
        {
            ConstructionContext transaction(fixture.registry, fixture.access);
            auto owner = transaction.Create<SubobjectOwner>(TypeIdOf<SubobjectOwner>());
            REQUIRE(owner);
            ObjectHandle parts[MaxClassSubobjects];
            auto created = transaction.CreateDeclaredSubobjects(owner.Value(), parts);
            REQUIRE(created && created.Value() > 0);
            part = parts[0];
            auto committed = transaction.Commit();
            REQUIRE(committed);
            ownerRoot = Move(committed.Value());
        }

        REQUIRE(fixture.OriginOf(part) == ObjectOrigin::ClassSubobject);
        // 고정 출처에서 바꾸기·고정 출처로 바꾸기는 InvalidArgument이고 그대로다.
        const ObjectOrigin changeable[] = {ObjectOrigin::Default, ObjectOrigin::PrefabNode,
                                           ObjectOrigin::InstanceAdded};
        for (const ObjectOrigin next : changeable) {
            CHECK(fixture.SetError(part, next) == ErrorCode::InvalidArgument);
            CHECK(fixture.SetError(runtime.Value(), next) == ErrorCode::InvalidArgument);
        }

        CHECK(fixture.SetError(part, ObjectOrigin::Runtime) == ErrorCode::InvalidArgument);
        CHECK(fixture.SetError(runtime.Value(), ObjectOrigin::ClassSubobject) ==
              ErrorCode::InvalidArgument);
        // 같은 고정 출처로도 바꾸지 않는다(같은 출처 무동작은 바꿀 수 있는 출처만이다).
        CHECK(fixture.SetError(part, ObjectOrigin::ClassSubobject) == ErrorCode::InvalidArgument);
        CHECK(fixture.SetError(runtime.Value(), ObjectOrigin::Runtime) ==
              ErrorCode::InvalidArgument);
        CHECK(fixture.SetError(plain.Value(), ObjectOrigin::ClassSubobject) ==
              ErrorCode::InvalidArgument);
        CHECK(fixture.SetError(plain.Value(), ObjectOrigin::Runtime) == ErrorCode::InvalidArgument);
        CHECK(fixture.OriginOf(part) == ObjectOrigin::ClassSubobject);
        CHECK(fixture.OriginOf(runtime.Value()) == ObjectOrigin::Runtime);
        CHECK(fixture.OriginOf(plain.Value()) == ObjectOrigin::Default);
        plainRoot.Reset();
        runtimeRoot.Reset();
        ownerRoot.Reset();
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 재생성 출처(ScriptRuntime 32장 32.76절 c6a2-D6): SetRegenerationOrigin은 ClassSubobject도 받고
// 그 뒤 일반 Create가 그 출처다. 다른 출처는 SetCreationOrigin과 같고, 모르는 값과 닫힌
// 트랜잭션은 거부한다. SetCreationOrigin은 여전히 ClassSubobject를 거부한다.
TEST(ObjectOrigin_RegenerationOriginAcceptsClassSubobject) {
    SystemAllocator allocator;
    {
        Fixture fixture(allocator);
        REQUIRE(fixture.Start());
        ConstructionContext transaction(fixture.registry, fixture.access);
        CHECK(transaction.SetCreationOrigin(ObjectOrigin::ClassSubobject).Error() ==
              ErrorCode::InvalidArgument);
        CHECK(transaction.CreationOrigin() == ObjectOrigin::Default);
        CHECK(transaction.SetRegenerationOrigin(static_cast<ObjectOrigin>(0xFF)).Error() ==
              ErrorCode::InvalidArgument);
        REQUIRE(transaction.SetRegenerationOrigin(ObjectOrigin::ClassSubobject));
        CHECK(transaction.CreationOrigin() == ObjectOrigin::ClassSubobject);
        auto part = transaction.Create<Object>(OriginNodeType, ObjectHandle{}, "Part");
        REQUIRE(part);
        REQUIRE(transaction.SetRegenerationOrigin(ObjectOrigin::InstanceAdded));
        auto added = transaction.Create<Object>(OriginNodeType, ObjectHandle{}, "Added");
        REQUIRE(added);
        const ObjectHandle handles[] = {part.Value(), added.Value()};
        RootRef<Object> roots[2];
        REQUIRE(transaction.Commit(Span<const ObjectHandle>(handles, 2),
                                   Span<RootRef<Object>>(roots, 2)));
        CHECK(fixture.OriginOf(part.Value()) == ObjectOrigin::ClassSubobject);
        CHECK(fixture.OriginOf(added.Value()) == ObjectOrigin::InstanceAdded);
        CHECK(!transaction.SetRegenerationOrigin(ObjectOrigin::ClassSubobject));
        CHECK(!transaction.SetRegenerationOrigin(ObjectOrigin::Default));
        roots[0].Reset();
        roots[1].Reset();
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

TEST(ObjectOrigin_SetRejectsDeadHandles) {
    SystemAllocator allocator;
    {
        Fixture fixture(allocator);
        REQUIRE(fixture.Start());
        Fixture other(allocator, 2);
        REQUIRE(other.Start());
        RootRef<Object> discardedRoot;
        RootRef<Object> requestedRoot;
        RootRef<Object> foreignRoot;
        auto discarded = fixture.Make(ObjectOrigin::PrefabNode, {}, "Discarded", discardedRoot);
        auto requested = fixture.Make(ObjectOrigin::PrefabNode, {}, "Requested", requestedRoot);
        auto foreign = other.Make(ObjectOrigin::PrefabNode, {}, "Foreign", foreignRoot);
        REQUIRE(discarded && requested && foreign);

        // 파괴 요청·Discard 객체는 RootRef가 붙잡아 이름이 남아도 Destroyed이고 그대로다.
        REQUIRE(fixture.registry.Discard(fixture.access, discarded.Value()));
        REQUIRE(fixture.registry.RequestDestroy(fixture.access, requested.Value()));
        CHECK(fixture.SetError(discarded.Value(), ObjectOrigin::Default) == ErrorCode::Destroyed);
        CHECK(fixture.SetError(requested.Value(), ObjectOrigin::Default) == ErrorCode::Destroyed);
        CHECK(fixture.OriginOf(discarded.Value()) == ObjectOrigin::PrefabNode);
        CHECK(fixture.OriginOf(requested.Value()) == ObjectOrigin::PrefabNode);

        // 무효·다른 Registry handle은 StaleHandle이고 다른 Registry 객체도 그대로다.
        CHECK(fixture.SetError(ObjectHandle{}, ObjectOrigin::Default) == ErrorCode::StaleHandle);
        CHECK(fixture.SetError(foreign.Value(), ObjectOrigin::Default) == ErrorCode::StaleHandle);
        CHECK(other.OriginOf(foreign.Value()) == ObjectOrigin::PrefabNode);

        // 공개 전(Reserved) 객체는 StaleHandle이고 게시 뒤 출처는 트랜잭션 출처 그대로다.
        {
            ConstructionContext transaction(fixture.registry, fixture.access);
            REQUIRE(transaction.SetCreationOrigin(ObjectOrigin::InstanceAdded));
            auto pending = transaction.Create<Object>(OriginNodeType, ObjectHandle{}, "Pending");
            REQUIRE(pending);
            CHECK(fixture.SetError(pending.Value(), ObjectOrigin::Default) ==
                  ErrorCode::StaleHandle);
            const ObjectHandle handle = pending.Value();
            RootRef<Object> pendingRoot;
            REQUIRE(transaction.Commit(Span<const ObjectHandle>(&handle, 1),
                                       Span<RootRef<Object>>(&pendingRoot, 1)));
            CHECK(fixture.OriginOf(handle) == ObjectOrigin::InstanceAdded);
        }

        // 회수된 handle은 StaleHandle이다.
        discardedRoot.Reset();
        requestedRoot.Reset();
        REQUIRE(fixture.registry.Collect(fixture.access));
        CHECK(fixture.SetError(discarded.Value(), ObjectOrigin::Default) == ErrorCode::StaleHandle);
        CHECK(fixture.SetError(requested.Value(), ObjectOrigin::Default) == ErrorCode::StaleHandle);

        // 종료한 Registry는 ShuttingDown이다(handle 검사보다 먼저).
        foreignRoot.Reset();
        REQUIRE(other.registry.Shutdown(other.access));
        CHECK(other.SetError(foreign.Value(), ObjectOrigin::Default) == ErrorCode::ShuttingDown);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

TEST(ObjectOrigin_SetKeepsMutationStamp) {
    SystemAllocator allocator;
    {
        Fixture fixture(allocator);
        REQUIRE(fixture.Start());
        RootRef<Object> root;
        auto node = fixture.Make(ObjectOrigin::InstanceAdded, {}, "Added", root);
        REQUIRE(node);
        auto before = fixture.registry.MutationStamp(fixture.access, node.Value());
        REQUIRE(before);
        REQUIRE(fixture.registry.SetOrigin(fixture.access, node.Value(), ObjectOrigin::Default));
        REQUIRE(fixture.registry.SetOrigin(fixture.access, node.Value(), ObjectOrigin::Default));
        auto after = fixture.registry.MutationStamp(fixture.access, node.Value());
        REQUIRE(after);
        CHECK(after.Value() == before.Value());
        // 실패한 바꾸기도 표지를 올리지 않는다.
        CHECK(fixture.SetError(node.Value(), ObjectOrigin::Runtime) == ErrorCode::InvalidArgument);
        auto failed = fixture.registry.MutationStamp(fixture.access, node.Value());
        REQUIRE(failed);
        CHECK(failed.Value() == before.Value());
        root.Reset();
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 붙잡힌 슬롯은 바꾼 출처로 되살아난다. 붙잡힌 동안(회수 뒤 되살리기 전)의 handle은 바꿀 수 없다.
TEST(ObjectOrigin_SlotHoldRestoresChangedOrigin) {
    SystemAllocator allocator;
    {
        Fixture fixture(allocator);
        REQUIRE(fixture.Start());
        RootRef<Object> levelRoot;
        auto level = fixture.Make(ObjectOrigin::Default, {}, "Level", levelRoot);
        REQUIRE(level);
        RootRef<Object> chairRoot;
        auto chair = fixture.Make(ObjectOrigin::PrefabNode, level.Value(), "Chair", chairRoot);
        REQUIRE(chair);
        auto hold =
            fixture.registry.HoldSlots(fixture.access, Span<const ObjectHandle>(&chair.Value(), 1));
        REQUIRE(hold);
        // Unpack처럼 Default로 바꾼 뒤 지우고 회수한다.
        REQUIRE(fixture.registry.SetOrigin(fixture.access, chair.Value(), ObjectOrigin::Default));
        chairRoot.Reset();
        REQUIRE(fixture.registry.Discard(fixture.access, chair.Value()));
        REQUIRE(fixture.registry.Collect(fixture.access));
        CHECK(fixture.SetError(chair.Value(), ObjectOrigin::PrefabNode) == ErrorCode::Destroyed);

        ConstructionContext revive(fixture.registry, fixture.access);
        REQUIRE(revive.ReviveFrom(hold.Value()));
        REQUIRE(revive.SetCreationOrigin(ObjectOrigin::InstanceAdded));
        auto again = revive.Create<Object>(OriginNodeType, level.Value(), "Chair");
        REQUIRE(again);
        CHECK(again.Value() == chair.Value());
        RootRef<Object> revivedRoot;
        const ObjectHandle revived = again.Value();
        REQUIRE(revive.Commit(Span<const ObjectHandle>(&revived, 1),
                              Span<RootRef<Object>>(&revivedRoot, 1)));
        CHECK(fixture.OriginOf(revived) == ObjectOrigin::Default);
        hold.Value().Release();
        revivedRoot.Reset();
        levelRoot.Reset();
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 패키지 정책 Registry(에셋 패키지)도 같은 규칙이다.
TEST(ObjectOrigin_SetInPackageRegistry) {
    SystemAllocator allocator;
    {
        Fixture fixture(allocator, 3, OriginPackagePolicy());
        REQUIRE(fixture.Start());
        auto package = fixture.registry.NewObject<OriginPackage>(fixture.access, OriginPackageType);
        REQUIRE(package);
        RootRef<Object> root;
        auto node = fixture.Make(ObjectOrigin::PrefabNode, package.Value().Handle(), "Node", root);
        REQUIRE(node);
        REQUIRE(fixture.registry.SetOrigin(fixture.access, node.Value(), ObjectOrigin::Default));
        CHECK(fixture.OriginOf(node.Value()) == ObjectOrigin::Default);
        REQUIRE(
            fixture.registry.SetOrigin(fixture.access, node.Value(), ObjectOrigin::InstanceAdded));
        CHECK(fixture.OriginOf(node.Value()) == ObjectOrigin::InstanceAdded);
        CHECK(fixture.SetError(node.Value(), ObjectOrigin::Runtime) == ErrorCode::InvalidArgument);
        CHECK(fixture.SetError(package.Value().Handle(), ObjectOrigin::ClassSubobject) ==
              ErrorCode::InvalidArgument);
        CHECK(fixture.OriginOf(package.Value().Handle()) == ObjectOrigin::Default);
        root.Reset();
        package.Value().Reset();
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 접근 검사가 먼저다: 다른 스레드는 WrongThread, 다른 문맥은 WrongContext이고 출처는 그대로다.
TEST(ObjectOrigin_SetRejectsWrongAccess) {
    SystemAllocator allocator;
    {
        Fixture fixture(allocator);
        REQUIRE(fixture.Start());
        Fixture other(allocator, 2);
        REQUIRE(other.Start());
        RootRef<Object> root;
        auto node = fixture.Make(ObjectOrigin::PrefabNode, {}, "Chair", root);
        REQUIRE(node);
        auto wrongContext =
            fixture.registry.SetOrigin(other.access, node.Value(), ObjectOrigin::Default);
        CHECK(!wrongContext && wrongContext.Error() == ErrorCode::WrongContext);
        CHECK(fixture.OriginOf(node.Value()) == ObjectOrigin::PrefabNode);
        WorkerProbe probe{&fixture.registry, fixture.access, node.Value()};
        platform::Thread thread;
        if (thread.Start(SetOriginFromWorker, &probe) != platform::ThreadStatus::Success ||
            thread.WaitForCompletion(10000) != platform::WaitResult::Signaled ||
            thread.Join() != platform::ThreadStatus::Success) {
            platform::Fatal("Origin test worker did not finish");
        }

        CHECK(probe.error == ErrorCode::WrongThread);
        CHECK(fixture.OriginOf(node.Value()) == ObjectOrigin::PrefabNode);
        root.Reset();
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

} // namespace object_origin_change_tests_file
