#include <Core/Memory/SystemAllocator.h>
#include <Object/ConstructionContext.h>
#include <Object/FieldNotifications.h>
#include <Object/FunctionCall.h>
#include <Object/GeneratedDetachedPathAccess.h>
#include <Object/GeneratedFieldCodec.h>
#include <Object/ObjectFieldShape.h>
#include <Object/ObjectFieldView.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <Object/TypeRegistry.h>
#include <Object/ValueLocation.h>
#include <Platform/Memory.h>
#include <TestSupport/Test.h>

// 객체 밖 필드의 값 단위 접근(Docs/Design/ExternalFieldStorage.ko.md XF3a — XF-D7·XF-D13)의
// 시험이다: 가짜 host(handle별 int32 저장소 — attach가 초기값을 채우고 release가 지운다)로 게시
// 읽기·쓰기, 값 검증이 host보다 먼저, 같은 값 쓰기는 통지 없음·다른 값은 통지, staged 쓰기·읽기와
// 공개 뒤 읽기, 준비 실패면 값이 그대로. 로드 복원 쓰기(PathRestoreWeakReference)는 객체 밖 weak
// 필드도 상자 경유로 쓴다.
using namespace rocks;
namespace external_field_access_tests_file {

namespace {

struct Scripted final : Object {};

constexpr TypeId ScriptedType{0x584651, 1};
constexpr Guid CountId{0x584651, 0x10};
constexpr Guid TargetId{0x584651, 0x11};
constexpr int32 InitialCount = 5;
constexpr usize MaxInstances = 8;

// 가짜 host 저장소다(handle → 값, 준비 실패 주입).
struct FakeStore {
    ObjectHandle handles[MaxInstances] = {};
    int32 values[MaxInstances] = {};
    ObjectHandle targets[MaxInstances] = {};
    usize count = 0;
    bool failPrepare = false;
    uint32 commits = 0;
    // 있으면 준비 안에서 같은 객체에 쓴다(재진입 — Busy여야 한다).
    ObjectRegistry* probe = nullptr;
    const RuntimeFieldOps* probeOps = nullptr;
    ErrorCode probed = ErrorCode::None;

    usize IndexOf(ObjectHandle handle) const noexcept {
        for (usize index = 0; index < count; ++index) {
            if (handles[index] == handle) {
                return index;
            }
        }

        return MaxInstances;
    }

    int32* Find(ObjectHandle handle) noexcept {
        const usize index = IndexOf(handle);
        return index == MaxInstances ? nullptr : &values[index];
    }
};

// 준비한 쓰기다(PreparedExternalStore 안 — 대상 칸과 새 값).
struct PreparedCount {
    int32* slot = nullptr;
    int32 value = 0;
};

static_assert(sizeof(PreparedCount) <= PreparedExternalStoreBytes);

FakeStore& StoreOf(const void* context) noexcept {
    return *static_cast<FakeStore*>(const_cast<void*>(context));
}

Result<void> Attach(const RuntimeExternalInstanceOps& self, ObjectHandle handle, Object&) noexcept {
    FakeStore& store = StoreOf(self.context);
    if (store.count == MaxInstances) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    store.handles[store.count] = handle;
    store.values[store.count] = InitialCount;
    store.targets[store.count] = ObjectHandle{};
    ++store.count;
    return Result<void>::Success();
}

void Release(const RuntimeExternalInstanceOps& self, ObjectHandle handle) noexcept {
    FakeStore& store = StoreOf(self.context);
    for (usize index = 0; index < store.count; ++index) {
        if (store.handles[index] == handle) {
            store.handles[index] = store.handles[store.count - 1];
            store.values[index] = store.values[store.count - 1];
            store.targets[index] = store.targets[store.count - 1];
            --store.count;
            return;
        }
    }
}

Result<uint32> EncodeCount(const RuntimeExternalFieldOps&, const void*, ArchiveWriter&,
                           FieldEncodeContext&) noexcept {
    return Result<uint32>::Failure(ErrorCode::Unsupported);
}

Result<void> DecodeCount(const RuntimeExternalFieldOps&, ConstructionContext*, ObjectHandle, void*,
                         const FieldView&, FieldDecodeContext&) noexcept {
    return Result<void>::Failure(ErrorCode::Unsupported);
}

Result<void> LoadCount(const RuntimeExternalFieldOps& self, const ExternalFieldTarget& target,
                       void* box) noexcept {
    const int32* value = StoreOf(self.context).Find(target.handle);
    if (value == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    *static_cast<int32*>(box) = *value;
    return Result<void>::Success();
}

Result<void> PrepareCount(const RuntimeExternalFieldOps& self, const ExternalFieldTarget& target,
                          void* box, PreparedExternalStore& prepared) noexcept {
    FakeStore& store = StoreOf(self.context);
    if (store.probe != nullptr) {
        FieldValue again(store.probe->ObjectAllocator());
        again.kind = ValueKind::Int32;
        again.signedInteger = 1;
        auto written =
            store.probeOps->write(*store.probe, store.probe->OwnerAccess(), target.handle, again);
        store.probed = written ? ErrorCode::None : written.Error();
    }

    int32* slot = store.Find(target.handle);
    if (slot == nullptr || store.failPrepare) {
        return Result<void>::Failure(slot == nullptr ? ErrorCode::NotFound
                                                     : ErrorCode::OutOfMemory);
    }

    const PreparedCount ready{slot, *static_cast<const int32*>(box)};
    platform::MemoryCopy(prepared.bytes, &ready, sizeof(ready));
    return Result<void>::Success();
}

void CommitCount(const RuntimeExternalFieldOps& self, PreparedExternalStore& prepared) noexcept {
    PreparedCount ready;
    platform::MemoryCopy(&ready, prepared.bytes, sizeof(ready));
    *ready.slot = ready.value;
    ++StoreOf(self.context).commits;
}

void DiscardCount(const RuntimeExternalFieldOps&, PreparedExternalStore&) noexcept {
}

// Target(weak 객체 밖 필드)의 host 연산이다.
struct PreparedTarget {
    ObjectHandle* slot = nullptr;
    ObjectHandle value{};
};

static_assert(sizeof(PreparedTarget) <= PreparedExternalStoreBytes);

Result<void> LoadTarget(const RuntimeExternalFieldOps& self, const ExternalFieldTarget& target,
                        void* box) noexcept {
    FakeStore& store = StoreOf(self.context);
    const usize index = store.IndexOf(target.handle);
    if (index == MaxInstances) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    *static_cast<WeakObjectRef<Scripted>*>(box) = WeakObjectRef<Scripted>(store.targets[index]);
    return Result<void>::Success();
}

Result<void> PrepareTarget(const RuntimeExternalFieldOps& self, const ExternalFieldTarget& target,
                           void* box, PreparedExternalStore& prepared) noexcept {
    FakeStore& store = StoreOf(self.context);
    const usize index = store.IndexOf(target.handle);
    if (index == MaxInstances) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const PreparedTarget ready{&store.targets[index],
                               static_cast<const WeakObjectRef<Scripted>*>(box)->Handle()};
    platform::MemoryCopy(prepared.bytes, &ready, sizeof(ready));
    return Result<void>::Success();
}

void CommitTarget(const RuntimeExternalFieldOps&, PreparedExternalStore& prepared) noexcept {
    PreparedTarget ready;
    platform::MemoryCopy(&ready, prepared.bytes, sizeof(ready));
    *ready.slot = ready.value;
}

// 등록된 가짜 host 타입 하나다(Count — Notify int32 객체 밖 필드).
struct World {
    explicit World(Allocator& allocator) noexcept
        : types(allocator), slot(detail::ParameterOpsOf<int32>()),
          weakSlot(detail::ParameterOpsOf<WeakObjectRef<Scripted>>()) {
        weak.context = &store;
        weak.slot = &weakSlot;
        // 상자 진입 함수다(생성 표·MakeExternalFieldOps와 같다 — 상자 경유 쓰기가 쓴다).
        weak.enter =
            &detail::PathEnterDetached<ValueKind::WeakObjectReference, WeakObjectRef<Scripted>>;
        external.enter = &detail::PathEnterDetached<ValueKind::Int32, int32>;
        weak.encodeValue = &EncodeCount;
        weak.decodeValue = &DecodeCount;
        weak.load = &LoadTarget;
        weak.prepareStore = &PrepareTarget;
        weak.commitStore = &CommitTarget;
        weak.discardStore = &DiscardCount;
        external.context = &store;
        external.slot = &slot;
        external.encodeValue = &EncodeCount;
        external.decodeValue = &DecodeCount;
        external.load = &LoadCount;
        external.prepareStore = &PrepareCount;
        external.commitStore = &CommitCount;
        external.discardStore = &DiscardCount;
    }

    bool Register() noexcept {
        fields[0].id = CountId;
        fields[0].name = {"Count", 5};
        fields[0].value = {ValueKind::Int32, TypeId{}};
        fields[0].flags = countFlags;
        fields[1].id = TargetId;
        fields[1].name = {"Target", 6};
        fields[1].value = {ValueKind::WeakObjectReference, ScriptedType};
        fields[1].flags = targetFlags;
        fieldOps[0].fieldId = CountId;
        fieldOps[0].external = &external;
        fieldOps[1].fieldId = TargetId;
        fieldOps[1].external = &weak;
        auto ops = MakeRuntimeTypeOps<Scripted>();
        ops.fields = fieldOps;
        ops.externalInstance.context = &store;
        ops.externalInstance.attach = &Attach;
        ops.externalInstance.release = &Release;
        auto token = types.Register({ScriptedType, 1, fields, {"Scripted", 8}}, Move(ops));
        if (!token) {
            return false;
        }

        auto lease = types.Acquire(ScriptedType);
        if (!lease) {
            return false;
        }

        bound = lease.Value().FieldOps(lease.Value().FieldIndex(CountId));
        boundTarget = lease.Value().FieldOps(lease.Value().FieldIndex(TargetId));
        return bound != nullptr && boundTarget != nullptr;
    }

    TypeRegistry types;
    FakeStore store;
    RuntimeParameterOps slot;
    RuntimeParameterOps weakSlot;
    RuntimeExternalFieldOps external;
    RuntimeExternalFieldOps weak;
    FieldSchema fields[2];
    RuntimeFieldOps fieldOps[2];
    const RuntimeFieldOps* bound = nullptr;
    const RuntimeFieldOps* boundTarget = nullptr;
    // Target 필드 플래그다(Register 전에 정한다).
    uint32 targetFlags = 0;
    // Count 필드 플래그다(Register 전에 정한다).
    uint32 countFlags = static_cast<uint32>(FieldFlags::Notify);
};

FieldValue IntValue(Allocator& allocator, int32 value) noexcept {
    FieldValue out(allocator);
    out.kind = ValueKind::Int32;
    out.signedInteger = value;
    return out;
}

} // namespace

// 게시 읽기·쓰기: attach가 채운 초기값을 읽고, 쓰면 host 저장소가 바뀐다. 값 형식 검증은 host보다
// 먼저이고, 같은 값 쓰기는 통지하지 않으며 다른 값은 한 번 통지한다.
TEST(ExternalFieldAccess_ReadWritePublished) {
    SystemAllocator allocator;
    {
        World world(allocator);
        REQUIRE(world.Register());
        ObjectRegistry registry(allocator, world.types, {0x584651, 1});
        const ObjectAccessContext access = registry.OwnerAccess();
        {
            auto object = registry.NewObject<Scripted>(access, ScriptedType);
            REQUIRE(object);
            const ObjectHandle handle = object.Value().Handle();
            FieldValue read(allocator);
            REQUIRE(world.bound->Read(registry, access, handle, read));
            CHECK(read.kind == ValueKind::Int32);
            CHECK(read.signedInteger == InitialCount);

            uint32 notified = 0;
            auto subscription = registry.TrySubscribe(
                access, handle, NotifyTarget{CountId},
                FieldChangeDelegate::CreateLambda(
                    [&notified](ObjectHandle, Guid) noexcept { ++notified; }));
            REQUIRE(subscription);

            REQUIRE(world.bound->write(registry, access, handle, IntValue(allocator, 9)));
            CHECK(*world.store.Find(handle) == 9);
            CHECK(notified == 1);
            REQUIRE(world.bound->write(registry, access, handle, IntValue(allocator, 9)));
            CHECK(notified == 1);

            FieldValue wrong(allocator);
            wrong.kind = ValueKind::Float32;
            wrong.float32 = 1.0f;
            CHECK(world.bound->write(registry, access, handle, wrong).Error() ==
                  ErrorCode::TypeMismatch);
            CHECK(*world.store.Find(handle) == 9);
            REQUIRE(world.bound->Read(registry, access, handle, read));
            CHECK(read.signedInteger == 9);
            CHECK(registry.Unsubscribe(access, subscription.Value()));
        }

        REQUIRE(registry.Shutdown(access));
        CHECK(world.store.count == 0);
    }
}

// 객체 밖 필드의 값 자리(Docs/Design/StateTree 13.2절): 값 자리 표가 있는 host 상자만 풀고, 읽는
// 쪽은 host 값의 사본을 본다. 사본을 보는 동안에도 host에 쓸 수 있다.
TEST(ExternalFieldAccess_ReadsThroughFieldView) {
    SystemAllocator allocator;
    {
        World world(allocator);
        world.external.member = &detail::ClassMemberValueOps<int32>();
        REQUIRE(world.Register());
        ObjectRegistry registry(allocator, world.types, {0x584651, 9});
        const ObjectAccessContext access = registry.OwnerAccess();
        {
            auto object = registry.NewObject<Scripted>(access, ScriptedType);
            REQUIRE(object);
            const ObjectHandle handle = object.Value().Handle();
            auto type = world.types.Acquire(ScriptedType);
            REQUIRE(type);

            ValueLocation location;
            const PathStep count[] = {PathStep{CountId}};
            REQUIRE(ResolveObjectValueLocation(registry, access, type.Value(),
                                               PropertyPath{Span<const PathStep>(count)}, {},
                                               location));
            CHECK(location.Kind() == ValueKind::Int32 && location.Steps().IsEmpty());
            CHECK(location.CanCopy() && location.SlotAccess() == nullptr);

            // 표가 없는 host 상자는 C++ 형식을 알 수 없다.
            PropertyPathFailure failure;
            const PathStep target[] = {PathStep{TargetId}};
            auto refused = ResolveObjectValueLocation(registry, access, type.Value(),
                                                      PropertyPath{Span<const PathStep>(target)},
                                                      {}, location, &failure);
            CHECK(!refused && refused.Error() == ErrorCode::Unsupported);
            CHECK(failure.reason == PropertyPathError::NoPathAccess && failure.step == 0);

            ObjectFieldView view(allocator);
            REQUIRE(view.Open(registry, access, handle, ScriptedType, CountId));
            CHECK(*static_cast<const int32*>(view.Value()) == InitialCount);
            REQUIRE(world.bound->write(registry, access, handle, IntValue(allocator, 9)));
            CHECK(*static_cast<const int32*>(view.Value()) == InitialCount);
            const ObjectFieldShape shape =
                ObjectFieldShape::Of(type.Value(), type.Value().FieldIndex(CountId));
            REQUIRE(view.Open(registry, access, handle, ScriptedType, CountId, &shape));
            CHECK(*static_cast<const int32*>(view.Value()) == 9);

            // 같은 id라도 풀 때와 형식이 다르면 열지 않는다.
            const ObjectFieldShape other =
                ObjectFieldShape::Of(type.Value(), type.Value().FieldIndex(TargetId));
            auto opened = view.Open(registry, access, handle, ScriptedType, CountId, &other);
            CHECK(!opened && opened.Error() == ErrorCode::Unsupported);
            CHECK(view.Value() == nullptr);
        }

        REQUIRE(registry.Shutdown(access));
    }
}

// 로드 복원 쓰기(Docs/Design/Prefab/11-Pf5Placement.ko.md 14.8절)는 객체 밖 최상위 weak 필드도
// 쓴다: ReadOnly 자리를 PathWrite는 거부하지만 복원 쓰기는 최상위 값을 상자로 분리해 host
// 준비·확정으로 넣는다. 쓰기 검사는 아무것도 쓰지 않고, null 복원은 값을 비운다.
TEST(ExternalFieldAccess_RestoreWeakTarget) {
    SystemAllocator allocator;
    {
        World world(allocator);
        world.targetFlags =
            static_cast<uint32>(FieldFlags::ReadOnly) | static_cast<uint32>(FieldFlags::Notify);
        REQUIRE(world.Register());
        ObjectRegistry registry(allocator, world.types, {0x584651, 7});
        const ObjectAccessContext access = registry.OwnerAccess();
        {
            auto object = registry.NewObject<Scripted>(access, ScriptedType);
            auto other = registry.NewObject<Scripted>(access, ScriptedType);
            REQUIRE(object && other);
            const ObjectHandle handle = object.Value().Handle();
            const ObjectHandle target = other.Value().Handle();
            const usize slot = world.store.IndexOf(handle);
            REQUIRE(slot != MaxInstances);
            const PathStep steps[] = {{TargetId}};
            const PropertyPath path{Span<const PathStep>(steps, 1)};
            FieldValue value(allocator);
            value.kind = ValueKind::WeakObjectReference;
            value.reference = target;
            CHECK(PathWrite(registry, access, handle, path, value).Error() ==
                  ErrorCode::Unsupported);
            CHECK(world.store.targets[slot].IsNull());

            // 복원 쓰기는 Notify 필드여도 알리지 않는다(로드 fixup — 구독자 코드를 부르지 않는다).
            uint32 notified = 0;
            auto subscription = registry.TrySubscribe(
                access, handle, NotifyTarget{TargetId},
                FieldChangeDelegate::CreateLambda(
                    [&notified](ObjectHandle, Guid) noexcept { ++notified; }));
            REQUIRE(subscription);
            REQUIRE(PathCheckRestoreWeakReference(registry, access, handle, path, target));
            CHECK(world.store.targets[slot].IsNull());
            REQUIRE(PathRestoreWeakReference(registry, access, handle, path, target));
            CHECK(world.store.targets[world.store.IndexOf(handle)] == target);
            REQUIRE(PathRestoreWeakReference(registry, access, handle, path, ObjectHandle{}));
            CHECK(world.store.targets[world.store.IndexOf(handle)].IsNull());
            CHECK(notified == 0);
            CHECK(registry.Unsubscribe(access, subscription.Value()));
        }

        REQUIRE(registry.Shutdown(access));
        CHECK(world.store.count == 0);
    }
}

// 값 복원 쓰기(PathRestoreValue — Docs/Design/Prefab/11-Pf5Placement.ko.md 14.9절)도 객체 밖 최상위
// 필드를 상자 경유로 쓴다: ReadOnly Notify 자리를 PathWrite는 거부하지만 복원 쓰기는 알리지 않고
// 쓴다.
TEST(ExternalFieldAccess_RestoreValue) {
    SystemAllocator allocator;
    {
        World world(allocator);
        world.countFlags =
            static_cast<uint32>(FieldFlags::ReadOnly) | static_cast<uint32>(FieldFlags::Notify);
        REQUIRE(world.Register());
        ObjectRegistry registry(allocator, world.types, {0x584651, 8});
        const ObjectAccessContext access = registry.OwnerAccess();
        {
            auto object = registry.NewObject<Scripted>(access, ScriptedType);
            REQUIRE(object);
            const ObjectHandle handle = object.Value().Handle();
            const PathStep steps[] = {{CountId}};
            const PropertyPath path{Span<const PathStep>(steps, 1)};
            CHECK(PathWrite(registry, access, handle, path, IntValue(allocator, 5)).Error() ==
                  ErrorCode::Unsupported);
            CHECK(*world.store.Find(handle) == InitialCount);

            uint32 notified = 0;
            auto subscription = registry.TrySubscribe(
                access, handle, NotifyTarget{CountId},
                FieldChangeDelegate::CreateLambda(
                    [&notified](ObjectHandle, Guid) noexcept { ++notified; }));
            REQUIRE(subscription);
            REQUIRE(PathRestoreValue(registry, access, handle, path, IntValue(allocator, 5)));
            CHECK(*world.store.Find(handle) == 5);
            CHECK(notified == 0);
            CHECK(registry.Unsubscribe(access, subscription.Value()));
        }

        REQUIRE(registry.Shutdown(access));
        CHECK(world.store.count == 0);
    }
}

// 준비가 실패하면 값은 그대로이고 확정은 불리지 않는다(XF-D13).
TEST(ExternalFieldAccess_PrepareFailureKeepsValue) {
    SystemAllocator allocator;
    {
        World world(allocator);
        REQUIRE(world.Register());
        ObjectRegistry registry(allocator, world.types, {0x584652, 1});
        const ObjectAccessContext access = registry.OwnerAccess();
        {
            auto object = registry.NewObject<Scripted>(access, ScriptedType);
            REQUIRE(object);
            const ObjectHandle handle = object.Value().Handle();
            world.store.failPrepare = true;
            CHECK(world.bound->write(registry, access, handle, IntValue(allocator, 3)).Error() ==
                  ErrorCode::OutOfMemory);
            CHECK(*world.store.Find(handle) == InitialCount);
            CHECK(world.store.commits == 0);
            world.store.failPrepare = false;
        }

        REQUIRE(registry.Shutdown(access));
    }
}

// staged 쓰기·읽기는 공개 전 객체의 host 저장소를 쓰고, 공개 뒤 같은 값이 읽힌다.
TEST(ExternalFieldAccess_StagedWriteThenPublish) {
    SystemAllocator allocator;
    {
        World world(allocator);
        REQUIRE(world.Register());
        ObjectRegistry registry(allocator, world.types, {0x584653, 1});
        const ObjectAccessContext access = registry.OwnerAccess();
        ObjectHandle handle{};
        {
            ConstructionContext construction(registry, access);
            auto staged = construction.Create<Scripted>(ScriptedType);
            REQUIRE(staged);
            handle = staged.Value();
            REQUIRE(world.bound->WriteStaged(construction, handle, IntValue(allocator, 7)));
            FieldValue read(allocator);
            REQUIRE(world.bound->ReadStaged(construction, handle, read));
            CHECK(read.signedInteger == 7);
            auto committed = construction.Commit();
            REQUIRE(committed);
            FieldValue published(allocator);
            REQUIRE(world.bound->Read(registry, access, handle, published));
            CHECK(published.signedInteger == 7);
        }

        REQUIRE(registry.Shutdown(access));
    }
}

// 쓰기 검사(PathCheckWrite)는 staged 객체의 객체 밖 최상위 필드를 쓰지 않는다(dispatcher 쓰기로
// 가지 않고 검증만 한다 — Docs/Design/RocksStrata/18-SelectionAndCommands/ 18.7절). 값 종류가
// 다르면 TypeMismatch다.
TEST(ExternalFieldAccess_StagedCheckWriteDoesNotWrite) {
    SystemAllocator allocator;
    {
        World world(allocator);
        REQUIRE(world.Register());
        ObjectRegistry registry(allocator, world.types, {0x584656, 1});
        const ObjectAccessContext access = registry.OwnerAccess();
        {
            ConstructionContext construction(registry, access);
            auto staged = construction.Create<Scripted>(ScriptedType);
            REQUIRE(staged);
            const ObjectHandle handle = staged.Value();
            const PathStep steps[] = {{CountId}};
            const PathTarget target = PathTarget::Staged(construction, handle);
            CHECK(PathCheckWrite(registry, access, target, PropertyPath{steps},
                                 IntValue(allocator, 9)));
            FieldValue read(allocator);
            REQUIRE(world.bound->ReadStaged(construction, handle, read));
            CHECK(read.signedInteger == InitialCount);
            FieldValue flag(allocator);
            flag.kind = ValueKind::Bool;
            flag.boolean = true;
            auto mismatch = PathCheckWrite(registry, access, target, PropertyPath{steps}, flag);
            CHECK(!mismatch && mismatch.Error() == ErrorCode::TypeMismatch);
            REQUIRE(construction.Commit());
        }

        REQUIRE(registry.Shutdown(access));
    }
}

// host 준비 안의 같은 객체 쓰기는 Busy다(쓰기가 encode 고정을 쥔다 — XF-D3), 바깥 쓰기는 성공한다.
TEST(ExternalFieldAccess_PrepareReentryIsBusy) {
    SystemAllocator allocator;
    {
        World world(allocator);
        REQUIRE(world.Register());
        ObjectRegistry registry(allocator, world.types, {0x584654, 1});
        const ObjectAccessContext access = registry.OwnerAccess();
        {
            auto object = registry.NewObject<Scripted>(access, ScriptedType);
            REQUIRE(object);
            const ObjectHandle handle = object.Value().Handle();
            world.store.probe = &registry;
            world.store.probeOps = world.bound;
            REQUIRE(world.bound->write(registry, access, handle, IntValue(allocator, 4)));
            world.store.probe = nullptr;
            CHECK(world.store.probed == ErrorCode::Busy);
            CHECK(*world.store.Find(handle) == 4);
        }

        REQUIRE(registry.Shutdown(access));
    }
}

// weak 객체 밖 필드의 staged 쓰기는 같은 트랜잭션의 공개 전 객체를 대상으로 받는다(트랜잭션 인지
// 검사 — 생성 staged 쓰기와 같다), 공개 뒤에도 같은 대상을 읽는다.
TEST(ExternalFieldAccess_StagedWeakTargetInTransaction) {
    SystemAllocator allocator;
    {
        World world(allocator);
        REQUIRE(world.Register());
        ObjectRegistry registry(allocator, world.types, {0x584655, 1});
        const ObjectAccessContext access = registry.OwnerAccess();
        {
            ConstructionContext construction(registry, access);
            auto owner = construction.Create<Scripted>(ScriptedType);
            auto target = construction.Create<Scripted>(ScriptedType);
            REQUIRE(owner);
            REQUIRE(target);
            FieldValue value(allocator);
            value.kind = ValueKind::WeakObjectReference;
            value.reference = target.Value();
            REQUIRE(world.boundTarget->WriteStaged(construction, owner.Value(), value));
            FieldValue read(allocator);
            REQUIRE(world.boundTarget->ReadStaged(construction, owner.Value(), read));
            CHECK(read.reference == target.Value());
            const ObjectHandle roots[] = {owner.Value(), target.Value()};
            RootRef<Object> held[2];
            REQUIRE(construction.Commit(roots, held));
            FieldValue published(allocator);
            REQUIRE(world.boundTarget->Read(registry, access, owner.Value(), published));
            CHECK(published.reference == target.Value());
        }

        REQUIRE(registry.Shutdown(access));
    }
}

} // namespace external_field_access_tests_file
