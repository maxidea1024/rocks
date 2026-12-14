#include <Base/Compiler.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/ConstructionContext.h>
#include <Object/DetachedPath.h>
#include <Object/EditObjects.h>
#include <Object/FieldNotifications.h>
#include <Object/ExternalFieldOps.h>
#include <Object/ObjectBatchPublish.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <Object/TypeRegistry.h>
#include <ObjectSerialization/ClassDefaults.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <Platform/Memory.h>
#include <TestSupport/Test.h>

// 객체 밖 필드의 경로·분리·그래프(Docs/Design/ExternalFieldStorage.ko.md XF3b — XF-D7·XF-D13)
// 시험이다. 가짜 host(handle별 int32 Count와 int32 배열 Items — attach가 초기값을 채운다)와 엔진
// 형식 상자 연산(detail::MakeExternalFieldOps)으로: 게시 객체의 하위 경로 읽기·쓰기·원소 삽입,
// staged 객체의 최상위·하위 경로 쓰기, 분리·붙이기(옛 값이 상자에 남는 교환, 준비 실패 시 그대로),
// 그래프 저장·로드 왕복.
using namespace rocks;
namespace external_field_path_graph_tests_file {

namespace {

struct Scripted final : Object {};

constexpr TypeId ScriptedType{0x584661, 1};
constexpr Guid CountId{0x584661, 0x10};
constexpr Guid ItemsId{0x584661, 0x11};
constexpr usize MaxInstances = 8;
constexpr usize MaxItems = 8;

struct Instance {
    ObjectHandle handle{};
    int32 count = 0;
    int32 items[MaxItems] = {};
    usize itemCount = 0;
};

// 가짜 host 저장소다(준비 실패 주입·호출 횟수 기록).
struct Host {
    Instance instances[MaxInstances];
    usize count = 0;
    bool failPrepare = false;
    // 참이면 원본 모드(클래스 기본값 레코드)에서 초기값을 주지 못한다(상수식이 아닌 초기값).
    bool rawUnsupported = false;
    // attach가 채우는 Count 초기값이다(원본 모드 초기값 5와 다르게 주면 XF-D11 계약 위반).
    int32 attachCount = 5;
    uint32 commits = 0;
    uint32 discards = 0;

    Instance* Find(ObjectHandle handle) noexcept {
        for (usize index = 0; index < count; ++index) {
            if (instances[index].handle == handle) {
                return &instances[index];
            }
        }

        return nullptr;
    }
};

Host& HostOf(const void* context) noexcept {
    return *static_cast<Host*>(const_cast<void*>(context));
}

Result<void> Attach(const RuntimeExternalInstanceOps& self, ObjectHandle handle, Object&) noexcept {
    Host& host = HostOf(self.context);
    if (host.count == MaxInstances) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    Instance& instance = host.instances[host.count++];
    instance = Instance{};
    instance.handle = handle;
    instance.count = host.attachCount;
    instance.items[0] = 1;
    instance.items[1] = 2;
    instance.items[2] = 3;
    instance.itemCount = 3;
    return Result<void>::Success();
}

void Release(const RuntimeExternalInstanceOps& self, ObjectHandle handle) noexcept {
    Host& host = HostOf(self.context);
    for (usize index = 0; index < host.count; ++index) {
        if (host.instances[index].handle == handle) {
            host.instances[index] = host.instances[host.count - 1];
            --host.count;
            return;
        }
    }
}

struct PreparedCount {
    Instance* target = nullptr;
    int32 value = 0;
};

struct PreparedItems {
    Instance* target = nullptr;
    usize count = 0;
    int32 values[MaxItems] = {};
};

static_assert(sizeof(PreparedItems) <= PreparedExternalStoreBytes);

// 원본 모드(클래스 기본값 레코드 — 모든 대상 칸이 null)인지다.
bool IsRaw(const ExternalFieldTarget& target) noexcept {
    return target.registry == nullptr && target.construction == nullptr;
}

Result<void> LoadCount(const RuntimeExternalFieldOps& self, const ExternalFieldTarget& target,
                       void* box) noexcept {
    if (IsRaw(target)) {
        if (HostOf(self.context).rawUnsupported) {
            return Result<void>::Failure(ErrorCode::Unsupported);
        }

        *static_cast<int32*>(box) = 5;
        return Result<void>::Success();
    }

    Instance* instance = HostOf(self.context).Find(target.handle);
    if (instance == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    *static_cast<int32*>(box) = instance->count;
    return Result<void>::Success();
}

Result<void> PrepareCount(const RuntimeExternalFieldOps& self, const ExternalFieldTarget& target,
                          void* box, PreparedExternalStore& prepared) noexcept {
    Host& host = HostOf(self.context);
    Instance* instance = host.Find(target.handle);
    if (instance == nullptr || host.failPrepare) {
        return Result<void>::Failure(instance == nullptr ? ErrorCode::NotFound
                                                         : ErrorCode::OutOfMemory);
    }

    const PreparedCount ready{instance, *static_cast<const int32*>(box)};
    platform::MemoryCopy(prepared.bytes, &ready, sizeof(ready));
    return Result<void>::Success();
}

void CommitCount(const RuntimeExternalFieldOps& self, PreparedExternalStore& prepared) noexcept {
    PreparedCount ready;
    platform::MemoryCopy(&ready, prepared.bytes, sizeof(ready));
    ready.target->count = ready.value;
    ++HostOf(self.context).commits;
}

Result<void> LoadItems(const RuntimeExternalFieldOps& self, const ExternalFieldTarget& target,
                       void* box) noexcept {
    Array<int32>& items = *static_cast<Array<int32>*>(box);
    items.Clear();
    if (IsRaw(target)) {
        if (HostOf(self.context).rawUnsupported) {
            return Result<void>::Failure(ErrorCode::Unsupported);
        }

        for (int32 value = 1; value <= 3; ++value) {
            if (auto pushed = items.TryPushBack(value); !pushed) {
                return pushed;
            }
        }

        return Result<void>::Success();
    }

    Instance* instance = HostOf(self.context).Find(target.handle);
    if (instance == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    for (usize index = 0; index < instance->itemCount; ++index) {
        if (auto pushed = items.TryPushBack(instance->items[index]); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> PrepareItems(const RuntimeExternalFieldOps& self, const ExternalFieldTarget& target,
                          void* box, PreparedExternalStore& prepared) noexcept {
    Host& host = HostOf(self.context);
    Instance* instance = host.Find(target.handle);
    const Array<int32>& items = *static_cast<const Array<int32>*>(box);
    if (instance == nullptr || host.failPrepare || items.Size() > MaxItems) {
        return Result<void>::Failure(instance == nullptr ? ErrorCode::NotFound
                                                         : ErrorCode::OutOfMemory);
    }

    PreparedItems ready;
    ready.target = instance;
    ready.count = items.Size();
    for (usize index = 0; index < items.Size(); ++index) {
        ready.values[index] = items[index];
    }

    platform::MemoryCopy(prepared.bytes, &ready, sizeof(ready));
    return Result<void>::Success();
}

void CommitItems(const RuntimeExternalFieldOps& self, PreparedExternalStore& prepared) noexcept {
    PreparedItems ready;
    platform::MemoryCopy(&ready, prepared.bytes, sizeof(ready));
    for (usize index = 0; index < ready.count; ++index) {
        ready.target->items[index] = ready.values[index];
    }

    ready.target->itemCount = ready.count;
    ++HostOf(self.context).commits;
}

void Discard(const RuntimeExternalFieldOps& self, PreparedExternalStore&) noexcept {
    ++HostOf(self.context).discards;
}

// 등록된 가짜 host 타입이다(Count — int32, Items — int32 배열, 둘 다 객체 밖).
struct World {
    explicit World(Allocator& allocator) noexcept : types(allocator) {
        count = detail::MakeExternalFieldOps<int32, ValueKind::Int32>();
        count.context = &host;
        count.load = &LoadCount;
        count.prepareStore = &PrepareCount;
        count.commitStore = &CommitCount;
        count.discardStore = &Discard;
        items = detail::MakeExternalFieldOps<Array<int32>, ValueKind::Int32>();
        items.context = &host;
        items.load = &LoadItems;
        items.prepareStore = &PrepareItems;
        items.commitStore = &CommitItems;
        items.discardStore = &Discard;
    }

    bool Register(bool readOnlyItems = false) noexcept {
        fields[0].id = CountId;
        fields[0].name = {"Count", 5};
        fields[0].value = {ValueKind::Int32, TypeId{}};
        fields[0].flags = static_cast<uint32>(FieldFlags::Notify);
        fields[1].id = ItemsId;
        fields[1].name = {"Items", 5};
        fields[1].value = {ValueKind::Array, TypeId{}};
        fields[1].element = {ValueKind::Int32, TypeId{}};
        fields[1].maxElements = 16;
        fields[1].flags = readOnlyItems ? static_cast<uint32>(FieldFlags::ReadOnly) : 0;
        fieldOps[0].fieldId = CountId;
        fieldOps[0].external = &count;
        fieldOps[1].fieldId = ItemsId;
        fieldOps[1].external = &items;
        auto ops = MakeRuntimeTypeOps<Scripted>();
        ops.fields = fieldOps;
        ops.completeFieldLayout = true;
        // 객체 밖 필드만 있다 — dispatcher encode가 원본 모드를 지원한다(XF-D10).
        ops.generatedFieldCodecs = true;
        ops.externalInstance.context = &host;
        ops.externalInstance.attach = &Attach;
        ops.externalInstance.release = &Release;
        return types.Register({ScriptedType, 1, fields, {"Scripted", 8}}, Move(ops)).IsOk();
    }

    bool Parse(const char* text, PropertyPathBuffer& path) noexcept {
        auto lease = types.Acquire(ScriptedType);
        return lease && ParsePropertyPath(lease.Value(), text, path).IsOk();
    }

    TypeRegistry types;
    Host host;
    RuntimeExternalFieldOps count;
    RuntimeExternalFieldOps items;
    FieldSchema fields[2];
    RuntimeFieldOps fieldOps[2];
};

FieldValue IntValue(Allocator& allocator, int32 value) noexcept {
    FieldValue out(allocator);
    out.kind = ValueKind::Int32;
    out.signedInteger = value;
    return out;
}

} // namespace

// 게시 객체: 하위 경로 읽기·쓰기와 원소 삽입은 최상위 값을 host load로 분리한 상자에서 하고 host에
// 넣는다. 최상위 단일 값 쓰기는 등록된 write(dispatcher)다.
TEST(ExternalFieldPath_PublishedSubPaths) {
    SystemAllocator allocator;
    {
        World world(allocator);
        REQUIRE(world.Register());
        ObjectRegistry registry(allocator, world.types, {0x584661, 1});
        const ObjectAccessContext access = registry.OwnerAccess();
        {
            auto object = registry.NewObject<Scripted>(access, ScriptedType);
            REQUIRE(object);
            const ObjectHandle handle = object.Value().Handle();
            PropertyPathBuffer element;
            REQUIRE(world.Parse("Items[1]", element));
            FieldValue read(allocator);
            REQUIRE(PathRead(registry, access, handle, element.View(), read));
            CHECK(read.signedInteger == 2);

            REQUIRE(PathWrite(registry, access, handle, element.View(), IntValue(allocator, 20)));
            Instance* instance = world.host.Find(handle);
            REQUIRE(instance);
            CHECK(instance->items[1] == 20);
            CHECK(instance->itemCount == 3);

            PropertyPathBuffer end;
            REQUIRE(world.Parse("Items[3]", end));
            const FieldValue appended = IntValue(allocator, 4);
            REQUIRE(PathInsertElement(registry, access, handle, end.View(), &appended));
            CHECK(instance->itemCount == 4);
            CHECK(instance->items[3] == 4);

            PropertyPathBuffer top;
            REQUIRE(world.Parse("Count", top));
            REQUIRE(PathWrite(registry, access, handle, top.View(), IntValue(allocator, 7)));
            CHECK(instance->count == 7);
            REQUIRE(PathRead(registry, access, handle, top.View(), read));
            CHECK(read.signedInteger == 7);
        }

        REQUIRE(registry.Shutdown(access));
    }
}

// staged 객체: 최상위 단일 값과 하위 경로 쓰기가 공개 전 객체의 host 저장소에 들어간다.
TEST(ExternalFieldPath_StagedWrites) {
    SystemAllocator allocator;
    {
        World world(allocator);
        REQUIRE(world.Register());
        ObjectRegistry registry(allocator, world.types, {0x584662, 1});
        const ObjectAccessContext access = registry.OwnerAccess();
        {
            ConstructionContext construction(registry, access);
            auto staged = construction.Create<Scripted>(ScriptedType);
            REQUIRE(staged);
            const PathTarget target = PathTarget::Staged(construction, staged.Value());
            PropertyPathBuffer top;
            REQUIRE(world.Parse("Count", top));
            REQUIRE(PathWrite(registry, access, target, top.View(), IntValue(allocator, 11)));
            PropertyPathBuffer element;
            REQUIRE(world.Parse("Items[0]", element));
            REQUIRE(PathWrite(registry, access, target, element.View(), IntValue(allocator, 30)));
            FieldValue read(allocator);
            REQUIRE(PathRead(registry, access, target, element.View(), read));
            CHECK(read.signedInteger == 30);
            Instance* instance = world.host.Find(staged.Value());
            REQUIRE(instance);
            CHECK(instance->count == 11);
            CHECK(instance->items[0] == 30);
            REQUIRE(construction.Commit());
        }

        REQUIRE(registry.Shutdown(access));
    }
}

// Registry 밖 객체(PathTarget::Raw — Docs/Design/ScriptRuntime/28-EI6-Plan.ko.md 32.57절
// c5b3-D3)에는 객체 밖 필드의 instance가 없다: 최상위·하위 경로 읽기·쓰기가 모두 Unsupported다.
TEST(ExternalFieldPath_RawTargetUnsupported) {
    SystemAllocator allocator;
    {
        World world(allocator);
        REQUIRE(world.Register());
        ObjectRegistry registry(allocator, world.types, {0x584669, 1});
        const ObjectAccessContext access = registry.OwnerAccess();
        {
            auto lease = world.types.Acquire(ScriptedType);
            REQUIRE(lease);
            Scripted scripted;
            const PathTarget target = PathTarget::Raw(scripted, lease.Value());
            const char* const paths[] = {"Count", "Items[0]"};
            for (const char* text : paths) {
                PropertyPathBuffer path;
                REQUIRE(world.Parse(text, path));
                auto written =
                    PathWrite(registry, access, target, path.View(), IntValue(allocator, 3));
                CHECK(!written && written.Error() == ErrorCode::Unsupported);
                FieldValue read(allocator);
                auto got = PathRead(registry, access, target, path.View(), read);
                CHECK(!got && got.Error() == ErrorCode::Unsupported);
            }
        }

        REQUIRE(registry.Shutdown(access));
    }
}

// 분리·붙이기: 붙이기는 상자 값을 host에 넣고 옛 값을 상자에 남긴다(묶음 게시 안 확정). 준비가
// 실패하면 붙이기 준비가 실패하고 host는 그대로다.
TEST(ExternalFieldPath_DetachAttachSwaps) {
    SystemAllocator allocator;
    {
        World world(allocator);
        REQUIRE(world.Register());
        ObjectRegistry registry(allocator, world.types, {0x584663, 1});
        const ObjectAccessContext access = registry.OwnerAccess();
        {
            auto object = registry.NewObject<Scripted>(access, ScriptedType);
            REQUIRE(object);
            const ObjectHandle handle = object.Value().Handle();
            Instance* instance = world.host.Find(handle);
            REQUIRE(instance);
            PropertyPathBuffer items;
            REQUIRE(world.Parse("Items", items));
            DetachedValue box(allocator);
            REQUIRE(PathDetach(registry, access, handle, items.View(), box));

            // host 값을 바꾼 뒤 상자([1, 2, 3])를 붙이면 상자 값이 들어가고 옛 값([9])이 상자에
            // 남는다.
            instance->items[0] = 9;
            instance->itemCount = 1;
            {
                PreparedAttach prepared;
                REQUIRE(PathPrepareAttach(registry, access, handle, items.View(), box, prepared));
                // 묶음 게시는 호출자가 owner Borrow를 쥔다.
                auto owner = registry.Resolve<Object>(access, handle);
                REQUIRE(owner);
                auto stamp = registry.MutationStamp(access, handle);
                REQUIRE(stamp);
                auto batch = registry.BeginBatchPublish(access, handle, stamp.Value(), {}, {});
                REQUIRE(batch);
                prepared.Publish(batch.Value());
                batch.Value().End();
            }

            CHECK(instance->itemCount == 3);
            CHECK(instance->items[0] == 1);
            FieldValue read(allocator);
            PropertyPathBuffer first;
            REQUIRE(world.Parse("Items[0]", first));
            REQUIRE(PathRead(registry, access, PathTarget::Value(box), first.View(), read));
            CHECK(read.signedInteger == 9);

            // 준비 실패: host는 그대로이고 확정·버림이 없다.
            const uint32 commits = world.host.commits;
            world.host.failPrepare = true;
            {
                PreparedAttach prepared;
                CHECK(PathPrepareAttach(registry, access, handle, items.View(), box, prepared)
                          .Error() == ErrorCode::OutOfMemory);
            }

            world.host.failPrepare = false;
            CHECK(world.host.commits == commits);
            CHECK(instance->itemCount == 3);

            // 준비한 뒤 게시하지 않으면 소멸이 준비를 버린다.
            const uint32 discards = world.host.discards;
            {
                PreparedAttach prepared;
                REQUIRE(PathPrepareAttach(registry, access, handle, items.View(), box, prepared));
            }

            CHECK(world.host.discards == discards + 1);
            CHECK(instance->itemCount == 3);
        }

        REQUIRE(registry.Shutdown(access));
    }
}

// 그래프 저장·로드: 객체 밖 필드 값이 저장되고, 로드한 객체의 host 저장소(새 attach)에 들어간다.
TEST(ExternalFieldGraph_RoundTrip) {
    SystemAllocator allocator;
    {
        World world(allocator);
        REQUIRE(world.Register());
        ObjectRegistry source(allocator, world.types, {0x584664, 1});
        auto object = source.NewObject<Scripted>(source.OwnerAccess(), ScriptedType);
        REQUIRE(object);
        Instance* original = world.host.Find(object.Value().Handle());
        REQUIRE(original);
        original->count = 9;
        original->items[0] = 4;
        original->items[1] = 5;
        original->itemCount = 2;
        auto bytes =
            SaveObjectGraph(allocator, source, source.OwnerAccess(), object.Value().Handle());
        REQUIRE(bytes);

        ObjectRegistry target(allocator, world.types, {0x584665, 1});
        {
            auto loaded = LoadObjectGraph(allocator, target, world.types, target.OwnerAccess(),
                                          bytes.Value().View());
            REQUIRE(loaded);
            Instance* copy = world.host.Find(loaded.Value().Handle());
            REQUIRE(copy);
            CHECK(copy->count == 9);
            CHECK(copy->itemCount == 2);
            CHECK(copy->items[0] == 4);
            CHECK(copy->items[1] == 5);
        }

        REQUIRE(target.Shutdown(target.OwnerAccess()));
        object.Value().Reset();
        REQUIRE(source.Shutdown(source.OwnerAccess()));
        CHECK(world.host.count == 0);
    }
}

// 최상위 단일 값 경로 쓰기는 등록된 write(같은 값 비교)를 지난다: 같은 값은 통지하지 않고 다른
// 값은 한 번 통지한다.
TEST(ExternalFieldPath_TopWriteSkipsSameValueNotify) {
    SystemAllocator allocator;
    {
        World world(allocator);
        REQUIRE(world.Register());
        ObjectRegistry registry(allocator, world.types, {0x584667, 1});
        const ObjectAccessContext access = registry.OwnerAccess();
        {
            auto object = registry.NewObject<Scripted>(access, ScriptedType);
            REQUIRE(object);
            const ObjectHandle handle = object.Value().Handle();
            uint32 notified = 0;
            auto subscription = registry.TrySubscribe(
                access, handle, NotifyTarget{CountId},
                FieldChangeDelegate::CreateLambda(
                    [&notified](ObjectHandle, Guid) noexcept { ++notified; }));
            REQUIRE(subscription);
            PropertyPathBuffer top;
            REQUIRE(world.Parse("Count", top));
            REQUIRE(PathWrite(registry, access, handle, top.View(), IntValue(allocator, 5)));
            CHECK(notified == 0);
            REQUIRE(PathWrite(registry, access, handle, top.View(), IntValue(allocator, 6)));
            CHECK(notified == 1);
            CHECK(registry.Unsubscribe(access, subscription.Value()));
        }

        REQUIRE(registry.Shutdown(access));
    }
}

// ReadOnly 객체 밖 필드: 경로 쓰기는 거부되고 host는 그대로다.
TEST(ExternalFieldPath_ReadOnlyRejectsPathWrite) {
    SystemAllocator allocator;
    {
        World world(allocator);
        REQUIRE(world.Register(true));
        ObjectRegistry registry(allocator, world.types, {0x584668, 1});
        const ObjectAccessContext access = registry.OwnerAccess();
        {
            auto object = registry.NewObject<Scripted>(access, ScriptedType);
            REQUIRE(object);
            const ObjectHandle handle = object.Value().Handle();
            PropertyPathBuffer element;
            REQUIRE(world.Parse("Items[0]", element));
            CHECK(!PathWrite(registry, access, handle, element.View(), IntValue(allocator, 8)));
            Instance* instance = world.host.Find(handle);
            REQUIRE(instance);
            CHECK(instance->items[0] == 1);
            CHECK(world.host.commits == 0);
        }

        REQUIRE(registry.Shutdown(access));
    }
}

// 클래스 기본값 레코드(XF4 — XF-D10): host가 원본 모드에서 준 초기값으로 레코드를 만들고, 차이
// 쓰기는 레코드와 같은 객체 밖 값을 쓰지 않는다(바뀐 값은 쓰고 로드가 되살린다).
TEST(ExternalFieldDefaults_RecordAndDifferentialSave) {
    SystemAllocator allocator;
    {
        World world(allocator);
        REQUIRE(world.Register());
        auto lease = world.types.Acquire(ScriptedType);
        REQUIRE(lease);
        auto status = ClassifyClassDefaults(lease.Value(), allocator);
        REQUIRE(status);
        CHECK(status.Value().availability == ClassDefaultsAvailability::Present);

        ObjectRegistry source(allocator, world.types, {0x58466a, 1});
        const ObjectAccessContext access = source.OwnerAccess();
        auto plain = source.NewObject<Scripted>(access, ScriptedType);
        auto changed = source.NewObject<Scripted>(access, ScriptedType);
        REQUIRE(plain);
        REQUIRE(changed);
        world.host.Find(changed.Value().Handle())->count = 9;
        ObjectGraphSaveOptions options;
        options.baseline = GraphBaseline::Editor;
        auto plainBytes =
            SaveObjectGraph(allocator, source, access, plain.Value().Handle(), options);
        auto changedBytes =
            SaveObjectGraph(allocator, source, access, changed.Value().Handle(), options);
        REQUIRE(plainBytes);
        REQUIRE(changedBytes);
        CHECK(changedBytes.Value().Size() > plainBytes.Value().Size());

        ObjectRegistry target(allocator, world.types, {0x58466b, 1});
        {
            auto loaded = LoadObjectGraph(allocator, target, world.types, target.OwnerAccess(),
                                          changedBytes.Value().View());
            REQUIRE(loaded);
            Instance* copy = world.host.Find(loaded.Value().Handle());
            REQUIRE(copy);
            CHECK(copy->count == 9);
            CHECK(copy->itemCount == 3);
        }

        REQUIRE(target.Shutdown(target.OwnerAccess()));
        plain.Value().Reset();
        changed.Value().Reset();
        lease.Value().Reset();
        REQUIRE(source.Shutdown(access));
    }
}

// host가 초기값을 주지 못하면 레코드 없는 타입(ExternalDefaults — 경로가 그 필드)이고 기억된다.
TEST(ExternalFieldDefaults_UnavailableWithoutRecord) {
    SystemAllocator allocator;
    {
        World world(allocator);
        world.host.rawUnsupported = true;
        REQUIRE(world.Register());
        auto lease = world.types.Acquire(ScriptedType);
        REQUIRE(lease);
        auto status = ClassifyClassDefaults(lease.Value(), allocator);
        REQUIRE(status);
        CHECK(status.Value().availability == ClassDefaultsAvailability::WithoutRecord);
        CHECK(status.Value().diagnostic.reason == ClassDefaultsReason::ExternalDefaults);
        CHECK(status.Value().diagnostic.fieldPathSteps == 1);
        CHECK(status.Value().diagnostic.fieldPath[0].fieldId == CountId);
        CHECK(IsRememberedClassDefaultsFailure(status.Value().diagnostic));
        lease.Value().Reset();
    }
}

// XF-D11: 생성 직후 객체 밖 필드는 레코드와 같다(FindChangedFields가 비었다). host의 attach
// 초기값이 원본 모드 초기값과 다르면 그 대조가 차이를 잡는다(host가 revision마다 한 번 하는
// 대조 — ScriptRuntime SR-D13).
TEST(ExternalFieldDefaults_FreshObjectMatchesRecord) {
    SystemAllocator allocator;
    {
        World world(allocator);
        REQUIRE(world.Register());
        ObjectRegistry registry(allocator, world.types, {0x58466c, 1});
        const ObjectAccessContext access = registry.OwnerAccess();
        {
            auto fresh = registry.NewObject<Scripted>(access, ScriptedType);
            REQUIRE(fresh);
            Array<PropertyPathBuffer> changed(allocator);
            REQUIRE(
                FindChangedFields(registry, access, fresh.Value().Handle(), allocator, changed));
            CHECK(changed.Size() == 0);

            world.host.attachCount = 6;
            auto mismatched = registry.NewObject<Scripted>(access, ScriptedType);
            REQUIRE(mismatched);
            Array<PropertyPathBuffer> differs(allocator);
            REQUIRE(FindChangedFields(registry, access, mismatched.Value().Handle(), allocator,
                                      differs));
            REQUIRE(differs.Size() == 1);
            CHECK(differs[0].steps[0].fieldId == CountId);
        }

        REQUIRE(registry.Shutdown(access));
    }
}

// 레코드 없는 타입(ExternalDefaults)은 차이 저장에서도 전부 저장하고 왕복이 같다.
TEST(ExternalFieldDefaults_WithoutRecordSavesAll) {
    SystemAllocator allocator;
    {
        World world(allocator);
        world.host.rawUnsupported = true;
        REQUIRE(world.Register());
        ObjectRegistry source(allocator, world.types, {0x58466d, 1});
        const ObjectAccessContext access = source.OwnerAccess();
        auto object = source.NewObject<Scripted>(access, ScriptedType);
        REQUIRE(object);
        world.host.Find(object.Value().Handle())->items[2] = 30;
        ObjectGraphSaveOptions options;
        options.baseline = GraphBaseline::Editor;
        auto bytes = SaveObjectGraph(allocator, source, access, object.Value().Handle(), options);
        REQUIRE(bytes);
        ObjectRegistry target(allocator, world.types, {0x58466e, 1});
        {
            world.host.attachCount = 0;
            auto loaded = LoadObjectGraph(allocator, target, world.types, target.OwnerAccess(),
                                          bytes.Value().View());
            REQUIRE(loaded);
            Instance* copy = world.host.Find(loaded.Value().Handle());
            REQUIRE(copy);
            CHECK(copy->count == 5);
            CHECK(copy->itemCount == 3);
            CHECK(copy->items[2] == 30);
        }

        REQUIRE(target.Shutdown(target.OwnerAccess()));
        object.Value().Reset();
        REQUIRE(source.Shutdown(access));
    }
}

#if ROCKS_WITH_EDITOR_DATA
// undo·redo(CN3b): 기록(CaptureUndoValue — host load)한 값을 ApplyUndo가 객체 밖 필드에 되쓰고(묶음
// 게시 안 host 확정), 상자에 남은 값으로 다시 적용하면 redo다.
TEST(ExternalFieldPath_UndoRedo) {
    SystemAllocator allocator;
    {
        World world(allocator);
        REQUIRE(world.Register());
        ObjectRegistry registry(allocator, world.types, {0x584666, 1});
        const ObjectAccessContext access = registry.OwnerAccess();
        {
            auto object = registry.NewObject<Scripted>(access, ScriptedType);
            REQUIRE(object);
            const ObjectHandle handle = object.Value().Handle();
            Instance* instance = world.host.Find(handle);
            REQUIRE(instance);
            DetachedValue box(registry.ObjectAllocator());
            REQUIRE(CaptureUndoValue(registry, access, handle, ItemsId, box));
            instance->items[0] = 42;
            instance->itemCount = 1;

            const Guid fields[] = {ItemsId};
            DetachedValue* const values[] = {&box};
            const UndoTarget targets[] = {{handle, fields, values}};
            auto undone = ApplyUndo(registry, access, targets);
            REQUIRE(undone);
            CHECK(undone.Value().written == 1);
            CHECK(undone.Value().failed == 0);
            CHECK(instance->itemCount == 3);
            CHECK(instance->items[0] == 1);

            auto redone = ApplyUndo(registry, access, targets);
            REQUIRE(redone);
            CHECK(redone.Value().written == 1);
            CHECK(instance->itemCount == 1);
            CHECK(instance->items[0] == 42);
        }

        REQUIRE(registry.Shutdown(access));
    }
}

// undo 되쓰기는 ReadOnly 객체 밖 필드도 받는다(되쓰기 상자 — CN-D19).
TEST(ExternalFieldPath_UndoRestoresReadOnly) {
    SystemAllocator allocator;
    {
        World world(allocator);
        REQUIRE(world.Register(true));
        ObjectRegistry registry(allocator, world.types, {0x584669, 1});
        const ObjectAccessContext access = registry.OwnerAccess();
        {
            auto object = registry.NewObject<Scripted>(access, ScriptedType);
            REQUIRE(object);
            const ObjectHandle handle = object.Value().Handle();
            Instance* instance = world.host.Find(handle);
            REQUIRE(instance);
            DetachedValue box(registry.ObjectAllocator());
            REQUIRE(CaptureUndoValue(registry, access, handle, ItemsId, box));
            instance->itemCount = 0;
            const Guid fields[] = {ItemsId};
            DetachedValue* const values[] = {&box};
            const UndoTarget targets[] = {{handle, fields, values}};
            auto undone = ApplyUndo(registry, access, targets);
            REQUIRE(undone);
            CHECK(undone.Value().written == 1);
            CHECK(instance->itemCount == 3);
        }

        REQUIRE(registry.Shutdown(access));
    }
}
#endif

} // namespace external_field_path_graph_tests_file
