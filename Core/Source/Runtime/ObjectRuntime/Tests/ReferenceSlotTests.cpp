#include <ReflectionTestFixtures/SubobjectFixture.generated.h>
#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/ConstructionContext.h>
#include <Object/ObjectRegistry.h>
#include <Object/PathTarget.h>
#include <Object/PropertyPath.h>
#include <Object/SubobjectDefaultsContext.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>

// 런타임 참조 칸 시험이다(Docs/Design/ExternalFieldStorage.ko.md XF11 — XF-D33–XF-D38): 손 함수표
// 파생 타입이 native 크기 뒤에 강한 ObjectRef 칸을 붙이고, 칸 필드·칸 소유 필드(선언 subobject)·
// subobject 기본값 hook 문맥(DeclaringType·Transaction)·GC(참조 위치 표 켬/끔)·소유자 범위 검사·
// 등록 검사·revision 배치 대조가 칸을 안다.
using namespace rocks;
using reflection_fixture::SubobjectOwner;
using reflection_fixture::SubobjectPart;

namespace reference_slot_tests_file {

namespace {

constexpr TypeId SlotOwnerType{0x52534c4f, 1};
constexpr TypeId SlotHolderType{0x52534c48, 1};
constexpr Guid ExtraField{0x52534c46, 1};
constexpr Guid FirstSlotField{0x52534c46, 2};
constexpr Guid SecondSlotField{0x52534c46, 3};
constexpr char ExtraName[] = "extra";
constexpr char FirstName[] = "first";
constexpr char SecondName[] = "second";

// hook이 본 문맥이다(시험이 대조한다).
struct HookSeen {
    TypeId declaring{};
    usize index = SubobjectDefaultsContext::NoIndex;
    bool transaction = false;
    ObjectHandle handle{};
    bool written = false;
};

HookSeen hookSeen;

// 손 함수표 소유 클래스의 subobject 기본값 hook이다: 자기 항목을 IndexOf로 고르고 staged 경로로
// count를 쓴다(XF-D37).
Result<void> SlotOwnerHook(SubobjectDefaultsContext& context) noexcept {
    hookSeen.declaring = context.DeclaringType().Schema().id;
    hookSeen.index = context.IndexOf(ExtraField);
    hookSeen.transaction = context.Transaction() != nullptr;
    if (context.Transaction() == nullptr) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    hookSeen.handle = context.SubobjectHandle(hookSeen.index);
    auto part = context.Transaction()->AcquireType(hookSeen.handle);
    if (!part) {
        return Result<void>::Failure(part.Error());
    }

    Guid countField{};
    for (const FieldSchema& field : part.Value().Schema().fields) {
        if (StringView(field.name.Data(), field.name.Size()) == "count") {
            countField = field.id;
        }
    }

    ConstructionContext& transaction = *context.Transaction();
    FieldValue value(transaction.ObjectAllocator());
    value.kind = ValueKind::Int32;
    value.present = true;
    value.signedInteger = 7;
    const PathStep step{countField};
    auto written = PathWrite(transaction.Registry(), transaction.Access(),
                             PathTarget::Staged(transaction, hookSeen.handle),
                             PropertyPath{Span<const PathStep>(&step, 1)}, value);
    hookSeen.written = static_cast<bool>(written);
    return written;
}

// base 레코드의 스키마·함수표를 손 함수표 파생으로 베낀다(Sparks host와 같은 방식 — 칸 필드와
// 칸 subobject 항목을 더한다).
struct DerivedTables {
    explicit DerivedTables(Allocator& allocator) noexcept
        : fields(allocator), fieldOps(allocator), subobjects(allocator), subobjectOps(allocator) {
    }

    Array<FieldSchema> fields;
    Array<RuntimeFieldOps> fieldOps;
    Array<SubobjectSchema> subobjects;
    Array<RuntimeSubobjectOps> subobjectOps;
    TypeSchema schema;
    RuntimeTypeOps ops;
};

void CopyBase(const TypeLease& base, TypeId id, DerivedTables& out) noexcept {
    const TypeSchema& baseSchema = base.Schema();
    const RuntimeTypeOps& baseOps = base.Ops();
    for (const FieldSchema& field : baseSchema.fields) {
        static_cast<void>(out.fields.TryPushBack(field));
    }

    for (const RuntimeFieldOps& field : baseOps.fields) {
        static_cast<void>(out.fieldOps.TryPushBack(field));
    }

    for (const SubobjectSchema& entry : baseSchema.subobjects) {
        static_cast<void>(out.subobjects.TryPushBack(entry));
    }

    for (const RuntimeSubobjectOps& entry : baseOps.subobjects) {
        static_cast<void>(out.subobjectOps.TryPushBack(entry));
    }

    out.schema.id = id;
    out.schema.version = 1;
    out.schema.name = Span<const char>("SlotDerived", 11);
    out.schema.baseType = baseSchema.id;
    out.schema.subobjectListField = baseSchema.subobjectListField;
    out.schema.subobjectRootField = baseSchema.subobjectRootField;
    out.schema.subobjectAttachField = baseSchema.subobjectAttachField;
    out.ops.size = baseOps.size;
    out.ops.alignment = baseOps.alignment;
    out.ops.nativeType = baseOps.nativeType;
    out.ops.nativeBaseType = baseOps.nativeType;
    out.ops.construct = baseOps.construct;
    out.ops.destroy = baseOps.destroy;
    out.ops.trace = baseOps.trace;
    out.ops.referenceLayout = baseOps.referenceLayout;
    out.ops.hasStrongReferences = true;
    out.ops.subobjectListAccess = baseOps.subobjectListAccess;
    out.ops.subobjectRootAccess = baseOps.subobjectRootAccess;
    out.ops.subobjectAttachAccess = baseOps.subobjectAttachAccess;
}

void Publish(DerivedTables& out) noexcept {
    out.schema.fields = out.fields.View();
    out.schema.subobjects = out.subobjects.View();
    out.ops.fields = out.fieldOps.View();
    out.ops.subobjects = out.subobjectOps.View();
}

FieldSchema SlotField(Guid id, const char* name, usize length, TypeId target) noexcept {
    FieldSchema field;
    field.id = id;
    field.kind = FieldKind::ObjectReference;
    field.flags = static_cast<uint32>(FieldFlags::ReadOnly);
    field.name = Span<const char>(name, length);
    field.value = ValueType{ValueKind::ObjectReference, target};
    return field;
}

// SubobjectOwner 파생: 칸 1개 — 선언 subobject "extra"(SubobjectPart)의 소유 필드.
void SlotOwnerTables(const TypeLease& base, DerivedTables& out) noexcept {
    CopyBase(base, SlotOwnerType, out);
    static_cast<void>(out.fields.TryPushBack(
        SlotField(ExtraField, ExtraName, sizeof(ExtraName) - 1, TypeIdOf<SubobjectPart>())));
    static_cast<void>(out.fieldOps.TryPushBack(MakeReferenceSlotFieldOps(ExtraField, 0)));
    static_cast<void>(
        out.subobjects.TryPushBack(SubobjectSchema{ExtraField, TypeIdOf<SubobjectPart>()}));
    RuntimeSubobjectOps entry;
    entry.id = ExtraField;
    entry.referenceSlot = 0;
    static_cast<void>(out.subobjectOps.TryPushBack(entry));
    out.ops.referenceSlotCount = 1;
    out.ops.initSubobjectDefaults = &SlotOwnerHook;
    Publish(out);
}

// SubobjectPart 파생(잎 기반): 칸 2개 — 일반 칸 필드 둘.
void SlotHolderTables(const TypeLease& base, DerivedTables& out) noexcept {
    CopyBase(base, SlotHolderType, out);
    static_cast<void>(out.fields.TryPushBack(
        SlotField(FirstSlotField, FirstName, sizeof(FirstName) - 1, TypeIdOf<SubobjectPart>())));
    static_cast<void>(out.fields.TryPushBack(
        SlotField(SecondSlotField, SecondName, sizeof(SecondName) - 1, TypeIdOf<SubobjectPart>())));
    static_cast<void>(out.fieldOps.TryPushBack(MakeReferenceSlotFieldOps(FirstSlotField, 0)));
    static_cast<void>(out.fieldOps.TryPushBack(MakeReferenceSlotFieldOps(SecondSlotField, 1)));
    out.ops.referenceSlotCount = 2;
    Publish(out);
}

struct Fixture {
    explicit Fixture(Allocator& allocator, bool tables = true) noexcept
        : allocator(allocator), types(allocator),
          registry(allocator, types, {0x52534c54, 1}, Options(tables)) {
    }

    static RegistryOptions Options(bool tables) noexcept {
        RegistryOptions options;
        options.referenceTables = tables;
        return options;
    }

    bool Start() noexcept {
        access = registry.OwnerAccess();
        hookSeen = HookSeen{};
        if (!GeneratedType<SubobjectPart>::Register(types) ||
            !GeneratedType<reflection_fixture::SubobjectScenePart>::Register(types) ||
            !GeneratedType<SubobjectOwner>::Register(types)) {
            return false;
        }

        auto owner = types.Acquire(TypeIdOf<SubobjectOwner>());
        auto part = types.Acquire(TypeIdOf<SubobjectPart>());
        if (!owner || !part) {
            return false;
        }

        DerivedTables ownerTables(allocator);
        SlotOwnerTables(owner.Value(), ownerTables);
        DerivedTables holderTables(allocator);
        SlotHolderTables(part.Value(), holderTables);
        auto holder = types.Register(holderTables.schema, Move(holderTables.ops));
        if (!holder) {
            return false;
        }

        holderToken = holder.Value();
        return static_cast<bool>(types.Register(ownerTables.schema, Move(ownerTables.ops)));
    }

    bool Alive(ObjectHandle handle) noexcept {
        auto lifecycle = registry.InspectLifecycle(access, handle);
        return lifecycle && lifecycle.Value() == ObjectLifecycle::Alive;
    }

    Result<ObjectHandle> ReadField(ObjectHandle owner, Guid field) noexcept {
        FieldValue value(allocator);
        const PathStep step{field};
        auto read =
            PathRead(registry, access, owner, PropertyPath{Span<const PathStep>(&step, 1)}, value);
        if (!read) {
            return Result<ObjectHandle>::Failure(read.Error());
        }

        return Result<ObjectHandle>::Success(value.reference);
    }

    Allocator& allocator;
    TypeRegistry types;
    ObjectRegistry registry;
    ObjectAccessContext access;
    TypeRegistrationToken holderToken{};
};

// owner 타입 lease의 칸 field 함수표다.
const RuntimeFieldOps* SlotOps(const TypeLease& lease, Guid field) noexcept {
    for (const RuntimeFieldOps& ops : lease.Ops().fields) {
        if (ops.fieldId == field) {
            return &ops;
        }
    }

    return nullptr;
}

} // namespace

TEST(ReferenceSlot_DeclaredSubobjectInSlot) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    RootRef<Object> owner;
    ObjectHandle parts[MaxClassSubobjects];
    {
        ConstructionContext transaction(fixture.registry, fixture.access);
        auto made = transaction.Create<SubobjectOwner>(SlotOwnerType);
        REQUIRE(made);
        auto created = transaction.CreateDeclaredSubobjects(made.Value(), parts);
        REQUIRE(created);
        CHECK(created.Value() == 4);
        // 칸 소유 필드도 DeclaredSubobject가 읽는다(소유 필드 주소 helper).
        auto declared = transaction.DeclaredSubobject(made.Value(), 3);
        CHECK(declared && declared.Value() == parts[3]);
        auto committed = transaction.Commit();
        REQUIRE(committed);
        owner = Move(committed.Value());
    }

    // hook 문맥: 사슬 클래스(손 함수표)·자기 항목 번호·instancing 트랜잭션·staged 경로 쓰기.
    CHECK(hookSeen.declaring == SlotOwnerType);
    CHECK(hookSeen.index == 3);
    CHECK(hookSeen.transaction);
    CHECK(hookSeen.handle == parts[3]);
    CHECK(hookSeen.written);
    auto part = fixture.registry.Resolve<SubobjectPart>(fixture.access, parts[3]);
    REQUIRE(part);
    CHECK(part.Value().Get().Value()->count == 7);
    // 칸 필드 읽기(게시 객체)는 subobject handle이고, Outer·이름·목록은 선언 subobject 규칙이다.
    auto extra = fixture.ReadField(owner.Handle(), ExtraField);
    CHECK(extra && extra.Value() == parts[3]);
    auto outer = fixture.registry.GetOuter(fixture.access, parts[3]);
    CHECK(outer && outer.Value() == owner.Handle());
    String name(allocator);
    CHECK(fixture.registry.GetName(fixture.access, parts[3], name) && name.View() == "extra");
    {
        auto view = fixture.registry.Resolve<SubobjectOwner>(fixture.access, owner.Handle());
        REQUIRE(view);
        REQUIRE(view.Value().Get().Value()->parts.Size() == 4);
        CHECK(view.Value().Get().Value()->parts[3] == parts[3]);
    }

    // ReadOnly 칸 필드의 게시 객체 쓰기는 Unsupported다(XF-D35).
    FieldValue value(allocator);
    value.kind = ValueKind::ObjectReference;
    value.present = true;
    const PathStep step{ExtraField};
    auto written = PathWrite(fixture.registry, fixture.access, owner.Handle(),
                             PropertyPath{Span<const PathStep>(&step, 1)}, value);
    CHECK(!written && written.Error() == ErrorCode::Unsupported);
    // 소유 필드 비우기(World의 subobject 파괴)도 칸을 찾는다.
    auto cleared = fixture.registry.ClearSubobjectField(fixture.access, owner.Handle(), parts[3]);
    CHECK(cleared && cleared.Value());
    auto after = fixture.ReadField(owner.Handle(), ExtraField);
    CHECK(after && after.Value().IsNull());
}

// 살아 있는 객체의 선언 subobject 읽기(ScriptRuntime 31장 32.47절 c5-D7): 펼친 표 순서의
// SubobjectGuid와 소유 필드 값(칸 필드 포함), 비운 필드는 null, 표 없는 타입은 0, out이 모자라면
// InvalidArgument(out 그대로), null owner는 Resolve 오류다.
TEST(ReferenceSlot_ReadDeclaredSubobjects) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    RootRef<Object> owner;
    ObjectHandle parts[MaxClassSubobjects];
    {
        ConstructionContext transaction(fixture.registry, fixture.access);
        auto made = transaction.Create<SubobjectOwner>(SlotOwnerType);
        REQUIRE(made);
        auto created = transaction.CreateDeclaredSubobjects(made.Value(), parts);
        REQUIRE(created && created.Value() == 4);
        auto committed = transaction.Commit();
        REQUIRE(committed);
        owner = Move(committed.Value());
    }

    auto type = fixture.registry.AcquireType(fixture.access, owner.Handle());
    REQUIRE(type);
    const Span<const SubobjectSchema> table = type.Value().Schema().subobjects;
    REQUIRE(table.Size() == 4);
    DeclaredSubobjectValue read[MaxClassSubobjects];
    auto count = fixture.registry.ReadDeclaredSubobjects(fixture.access, owner.Handle(), read);
    REQUIRE(count && count.Value() == 4);
    for (usize index = 0; index < 4; ++index) {
        CHECK(read[index].id == table[index].id);
        CHECK(read[index].object == parts[index]);
    }

    // 비운 소유 필드는 null로 읽는다.
    auto cleared = fixture.registry.ClearSubobjectField(fixture.access, owner.Handle(), parts[3]);
    REQUIRE(cleared && cleared.Value());
    count = fixture.registry.ReadDeclaredSubobjects(fixture.access, owner.Handle(), read);
    REQUIRE(count && count.Value() == 4);
    CHECK(read[3].object.IsNull());
    CHECK(read[2].object == parts[2]);

    // 표 없는 타입은 0이다.
    count = fixture.registry.ReadDeclaredSubobjects(fixture.access, parts[0], read);
    CHECK(count && count.Value() == 0);

    // out이 표보다 작으면 InvalidArgument이고 out은 그대로다.
    DeclaredSubobjectValue small[3];
    count = fixture.registry.ReadDeclaredSubobjects(fixture.access, owner.Handle(), small);
    CHECK(!count && count.Error() == ErrorCode::InvalidArgument);
    CHECK(small[0].object.IsNull());

    count = fixture.registry.ReadDeclaredSubobjects(fixture.access, ObjectHandle{}, read);
    CHECK(!count);

    // 끝난(회수된) owner는 handle 규칙의 오류다 — out은 그대로다(31장 32.51절 남은 시험).
    const ObjectHandle ended = owner.Handle();
    owner.Reset();
    REQUIRE(fixture.registry.Collect(fixture.access));
    DeclaredSubobjectValue untouched[MaxClassSubobjects];
    count = fixture.registry.ReadDeclaredSubobjects(fixture.access, ended, untouched);
    CHECK(!count && count.Error() == ErrorCode::StaleHandle);
    CHECK(untouched[0].object.IsNull());
}

// 칸만이 붙잡은 객체가 GC에 살아남고, 칸 주인이 사라지면 회수된다(참조 위치 표 켬·끔 — XF-D34).
// 같은 trace의 두 타입(SubobjectPart·칸 2개 파생)이 GC 항목을 나눈다.
void CheckSlotKeepsAlive(bool tables) noexcept {
    SystemAllocator allocator;
    Fixture fixture(allocator, tables);
    REQUIRE(fixture.Start());
    auto plainPart =
        fixture.registry.NewObject<SubobjectPart>(fixture.access, TypeIdOf<SubobjectPart>());
    REQUIRE(plainPart);
    RootRef<Object> holder;
    ObjectHandle first;
    ObjectHandle second;
    {
        ConstructionContext transaction(fixture.registry, fixture.access);
        auto made = transaction.Create<SubobjectPart>(SlotHolderType);
        auto a = transaction.Create<SubobjectPart>(TypeIdOf<SubobjectPart>());
        auto b = transaction.Create<SubobjectPart>(TypeIdOf<SubobjectPart>());
        REQUIRE(made && a && b);
        first = a.Value();
        second = b.Value();
        auto type = transaction.AcquireType(made.Value());
        REQUIRE(type);
        // 칸은 null로 시작한다.
        FieldValue read(allocator);
        const RuntimeFieldOps* firstOps = SlotOps(type.Value(), FirstSlotField);
        const RuntimeFieldOps* secondOps = SlotOps(type.Value(), SecondSlotField);
        REQUIRE(firstOps != nullptr && secondOps != nullptr);
        REQUIRE(firstOps->ReadStaged(transaction, made.Value(), read));
        CHECK(read.reference.IsNull());
        FieldValue value(allocator);
        value.kind = ValueKind::ObjectReference;
        value.present = true;
        value.reference = first;
        REQUIRE(firstOps->WriteStaged(transaction, made.Value(), value));
        value.reference = second;
        REQUIRE(secondOps->WriteStaged(transaction, made.Value(), value));
        REQUIRE(firstOps->ReadStaged(transaction, made.Value(), read));
        CHECK(read.reference == first);
        // present가 거짓인 값(Record의 null 참조)은 칸을 비운다.
        FieldValue absent(allocator);
        absent.kind = ValueKind::ObjectReference;
        REQUIRE(firstOps->WriteStaged(transaction, made.Value(), absent));
        REQUIRE(firstOps->ReadStaged(transaction, made.Value(), read));
        CHECK(read.reference.IsNull());
        value.reference = first;
        REQUIRE(firstOps->WriteStaged(transaction, made.Value(), value));
        // 기대 타입 밖 대상은 TypeMismatch다(칸 필드 대상 = SubobjectPart, 대상 = 소유 클래스).
        auto stranger = transaction.Create<SubobjectOwner>(TypeIdOf<SubobjectOwner>());
        REQUIRE(stranger);
        value.reference = stranger.Value();
        auto mismatch = secondOps->WriteStaged(transaction, made.Value(), value);
        CHECK(!mismatch && mismatch.Error() == ErrorCode::TypeMismatch);
        auto committed = transaction.Commit();
        REQUIRE(committed);
        holder = Move(committed.Value());
    }

    REQUIRE(fixture.registry.Collect(fixture.access));
    CHECK(fixture.Alive(first));
    CHECK(fixture.Alive(second));
    CHECK(fixture.Alive(plainPart.Value().Handle()));
    auto readFirst = fixture.ReadField(holder.Handle(), FirstSlotField);
    CHECK(readFirst && readFirst.Value() == first);
    holder.Reset();
    REQUIRE(fixture.registry.Collect(fixture.access));
    CHECK(!fixture.Alive(first));
    CHECK(!fixture.Alive(second));
    CHECK(fixture.Alive(plainPart.Value().Handle()));
}

TEST(ReferenceSlot_KeepsTargetAliveWithTables) {
    CheckSlotKeepsAlive(true);
}

TEST(ReferenceSlot_KeepsTargetAliveWithTrace) {
    CheckSlotKeepsAlive(false);
}

TEST(ReferenceSlot_OwnerRangeIncludesSlots) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    ConstructionContext transaction(fixture.registry, fixture.access);
    auto made = transaction.Create<SubobjectPart>(SlotHolderType);
    auto target = transaction.Create<SubobjectPart>(TypeIdOf<SubobjectPart>());
    REQUIRE(made && target);
    auto type = transaction.AcquireType(made.Value());
    auto object = transaction.GetForWrite<SubobjectPart>(made.Value());
    REQUIRE(type && object);
    // 마지막 칸은 소유자 저장소 안이고(쓰기 성공), 칸 끝 바로 밖은 InvalidArgument다.
    ObjectHandle* last = type.Value().ReferenceSlot(*object.Value(), 1);
    REQUIRE(last != nullptr);
    CHECK(type.Value().ReferenceSlot(*object.Value(), 2) == nullptr);
    CHECK(transaction.SetReference(made.Value(), *reinterpret_cast<ObjectRef<Object>*>(last),
                                   target.Value()));
    auto outside = transaction.SetReference(
        made.Value(), *reinterpret_cast<ObjectRef<Object>*>(last + 1), target.Value());
    CHECK(!outside && outside.Error() == ErrorCode::InvalidArgument);
}

TEST(ReferenceSlot_RegistrationRejects) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    auto owner = fixture.types.Acquire(TypeIdOf<SubobjectOwner>());
    auto part = fixture.types.Acquire(TypeIdOf<SubobjectPart>());
    auto holder = fixture.types.Acquire(SlotHolderType);
    REQUIRE(owner && part && holder);
    constexpr TypeId Probe{0x52534c50, 1};
    const auto rejects = [&](auto&& tweak, ErrorCode expected, bool ownerBase = false) {
        DerivedTables tables(allocator);
        if (ownerBase) {
            SlotOwnerTables(owner.Value(), tables);
        } else {
            SlotHolderTables(part.Value(), tables);
        }

        tables.schema.id = Probe;
        tweak(tables);
        Publish(tables);
        auto registered = fixture.types.Register(tables.schema, Move(tables.ops));
        if (registered) {
            static_cast<void>(fixture.types.Unregister(registered.Value()));
        }

        return !registered && registered.Error() == expected;
    };

    // 칸 수 상한, 잎(강한 참조 없음) 선언, 칸 번호 밖, 칸 공유, ReadOnly 아닌 칸 필드.
    CHECK(rejects([](DerivedTables& t) { t.ops.referenceSlotCount = MaxReferenceSlots + 1; },
                  ErrorCode::CapacityExceeded));
    CHECK(rejects([](DerivedTables& t) { t.ops.hasStrongReferences = false; },
                  ErrorCode::InvalidArgument));
    CHECK(rejects([](DerivedTables& t) { t.ops.referenceSlotCount = 1; },
                  ErrorCode::InvalidArgument));
    CHECK(rejects([](DerivedTables& t) { t.fieldOps[t.fieldOps.Size() - 1].referenceSlot = 0; },
                  ErrorCode::InvalidArgument));
    CHECK(rejects([](DerivedTables& t) { t.fields[t.fields.Size() - 1].flags = 0; },
                  ErrorCode::InvalidArgument));
    // subobject 항목: 접근자와 칸 둘 다, 둘 다 없음, 필드 함수표와 다른 칸.
    CHECK(rejects(
        [&](DerivedTables& t) {
            t.subobjectOps[t.subobjectOps.Size() - 1].field =
                owner.Value().Ops().subobjects[0].field;
        },
        ErrorCode::InvalidArgument, true));
    CHECK(rejects(
        [](DerivedTables& t) {
            t.subobjectOps[t.subobjectOps.Size() - 1].referenceSlot = NoReferenceSlot;
        },
        ErrorCode::InvalidArgument, true));
    CHECK(rejects(
        [](DerivedTables& t) {
            t.ops.referenceSlotCount = 2;
            t.subobjectOps[t.subobjectOps.Size() - 1].referenceSlot = 1;
        },
        ErrorCode::InvalidArgument, true));

    // 칸 있는 기반의 파생은 size·정렬을 바꾸지 않고 칸 수는 기반 이상이다.
    const auto derivedRejects = [&](auto&& tweak) {
        DerivedTables tables(allocator);
        CopyBase(holder.Value(), Probe, tables);
        tables.ops.referenceSlotCount = 2;
        tweak(tables);
        Publish(tables);
        auto registered = fixture.types.Register(tables.schema, Move(tables.ops));
        if (registered) {
            static_cast<void>(fixture.types.Unregister(registered.Value()));
        }

        return !registered && registered.Error() == ErrorCode::InvalidArgument;
    };
    CHECK(derivedRejects([](DerivedTables& t) { t.ops.size += 16; }));
    CHECK(derivedRejects([](DerivedTables& t) { t.ops.referenceSlotCount = 1; }));
    // 상속 칸 번호를 바꾸거나(둘을 맞바꿈) 상속 칸 필드를 빼고 그 칸에 새 필드를 두면 거부다.
    CHECK(derivedRejects([](DerivedTables& t) {
        t.fieldOps[t.fieldOps.Size() - 2].referenceSlot = 1;
        t.fieldOps[t.fieldOps.Size() - 1].referenceSlot = 0;
    }));
    CHECK(derivedRejects([](DerivedTables& t) {
        t.fieldOps[t.fieldOps.Size() - 2] = MakeReferenceSlotFieldOps(Guid{0x52534c46, 9}, 0);
    }));
    // 칸 필드의 Notify·객체 안 접근 칸은 거부다.
    CHECK(rejects(
        [](DerivedTables& t) {
            t.fields[t.fields.Size() - 1].flags |= static_cast<uint32>(FieldFlags::Notify);
        },
        ErrorCode::InvalidArgument));
    CHECK(rejects(
        [](DerivedTables& t) {
            t.fieldOps[t.fieldOps.Size() - 1].storage = [](const Object&) noexcept {
                return Span<const uint8>();
            };
        },
        ErrorCode::InvalidArgument));
    CHECK(!derivedRejects([](DerivedTables&) {}));
}

// 버린 트랜잭션의 칸 간선은 관찰자 계수를 되돌린다(Discard trace — XF-D34): 칸이 가리켰던
// 대상은 자기 root를 놓으면 회수된다.
TEST(ReferenceSlot_DiscardedSlotEdge) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    auto target =
        fixture.registry.NewObject<SubobjectPart>(fixture.access, TypeIdOf<SubobjectPart>());
    REQUIRE(target);
    const ObjectHandle handle = target.Value().Handle();
    {
        ConstructionContext transaction(fixture.registry, fixture.access);
        auto made = transaction.Create<SubobjectPart>(SlotHolderType);
        REQUIRE(made);
        auto type = transaction.AcquireType(made.Value());
        REQUIRE(type);
        FieldValue value(allocator);
        value.kind = ValueKind::ObjectReference;
        value.present = true;
        value.reference = handle;
        REQUIRE(
            SlotOps(type.Value(), FirstSlotField)->WriteStaged(transaction, made.Value(), value));
    }

    REQUIRE(fixture.registry.Collect(fixture.access));
    CHECK(fixture.Alive(handle));
    target.Value().Reset();
    REQUIRE(fixture.registry.Collect(fixture.access));
    CHECK(!fixture.Alive(handle));
}

// revision 교체 뒤 새 revision의 GC 항목도 칸을 안다(첫 객체 기반 위치 전달 — ReplaceRevision).
void CheckRevisionKeepsSlot(bool tables) noexcept {
    SystemAllocator allocator;
    Fixture fixture(allocator, tables);
    REQUIRE(fixture.Start());
    RootRef<Object> holder;
    ObjectHandle first;
    {
        ConstructionContext transaction(fixture.registry, fixture.access);
        auto made = transaction.Create<SubobjectPart>(SlotHolderType);
        auto a = transaction.Create<SubobjectPart>(TypeIdOf<SubobjectPart>());
        REQUIRE(made && a);
        first = a.Value();
        auto type = transaction.AcquireType(made.Value());
        REQUIRE(type);
        FieldValue value(allocator);
        value.kind = ValueKind::ObjectReference;
        value.present = true;
        value.reference = first;
        REQUIRE(
            SlotOps(type.Value(), FirstSlotField)->WriteStaged(transaction, made.Value(), value));
        auto committed = transaction.Commit();
        REQUIRE(committed);
        holder = Move(committed.Value());
    }

    auto part = fixture.types.Acquire(TypeIdOf<SubobjectPart>());
    REQUIRE(part);
    DerivedTables revision(allocator);
    SlotHolderTables(part.Value(), revision);
    revision.schema.version = 2;
    auto revised =
        fixture.types.RegisterRevision(fixture.holderToken, revision.schema, Move(revision.ops));
    REQUIRE(revised);
    {
        auto next = fixture.types.Acquire(SlotHolderType);
        REQUIRE(next);
        REQUIRE(fixture.registry.ReplaceRevision(fixture.access, holder.Handle(), next.Value()));
    }

    REQUIRE(fixture.registry.Collect(fixture.access));
    CHECK(fixture.Alive(first));
    holder.Reset();
    REQUIRE(fixture.registry.Collect(fixture.access));
    CHECK(!fixture.Alive(first));
}

TEST(ReferenceSlot_RevisionKeepsSlotWithTables) {
    CheckRevisionKeepsSlot(true);
}

TEST(ReferenceSlot_RevisionKeepsSlotWithTrace) {
    CheckRevisionKeepsSlot(false);
}

TEST(ReferenceSlot_RevisionLayoutComparesSlots) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    auto part = fixture.types.Acquire(TypeIdOf<SubobjectPart>());
    auto holder = fixture.types.Acquire(SlotHolderType);
    REQUIRE(part && holder);
    // 같은 표로 만든 타입은 같은 배치, 칸 수나 칸 번호가 다르면 다른 배치다.
    const auto layoutOf = [&](TypeId id, auto&& tweak) {
        DerivedTables tables(allocator);
        SlotHolderTables(part.Value(), tables);
        tables.schema.id = id;
        tweak(tables);
        Publish(tables);
        auto registered = fixture.types.Register(tables.schema, Move(tables.ops));
        if (!registered) {
            return -1;
        }

        auto lease = fixture.types.Acquire(id);
        const int32 same = !lease ? -1 : holder.Value().HasSameObjectLayout(lease.Value()) ? 1 : 0;
        if (lease) {
            lease.Value().Reset();
        }

        static_cast<void>(fixture.types.Unregister(registered.Value()));
        return same;
    };
    CHECK(layoutOf(TypeId{0x52534c52, 1}, [](DerivedTables&) {}) == 1);
    CHECK(layoutOf(TypeId{0x52534c52, 2}, [](DerivedTables& t) { t.ops.referenceSlotCount = 3; }) ==
          0);
    CHECK(layoutOf(TypeId{0x52534c52, 3}, [](DerivedTables& t) {
              t.fieldOps[t.fieldOps.Size() - 2].referenceSlot = 1;
              t.fieldOps[t.fieldOps.Size() - 1].referenceSlot = 0;
          }) == 0);
}

} // namespace reference_slot_tests_file
