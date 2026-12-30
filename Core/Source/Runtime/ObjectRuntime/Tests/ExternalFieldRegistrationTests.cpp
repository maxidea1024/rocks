#include <Core/Memory/SystemAllocator.h>
#include <Object/FieldCodec.h>
#include <Object/FunctionCall.h>
#include <Object/Object.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>

// 객체 밖 필드 등록(Docs/Design/ExternalFieldStorage.ko.md XF1)의 시험이다: 수락(단일
// 값·aggregate), 등록이 값 단위 칸을 엔진 dispatcher로 채움, IsExternalField, 거부(객체 안 칸 함께,
// host 연산 빠짐, 강한 참조, aggregate의 enter 없음, instance hook 규칙, 파생의 저장 모드 변경),
// revision 비교 (HasSameObjectLayout — 객체 밖 필드 집합은 달라도 같다).
using namespace rocks;
namespace external_field_registration_tests_file {

namespace {

struct Host : Object {};

struct HostChild final : Host {};

constexpr TypeId HostType{0x584631, 1};
constexpr TypeId HostChildType{0x584632, 1};
constexpr Guid CountId{0x584631, 0x10};
constexpr Guid ItemsId{0x584631, 0x11};
constexpr Guid TargetId{0x584631, 0x12};
constexpr Guid ExtraId{0x584631, 0x13};

Result<uint32> EncodeBox(const RuntimeExternalFieldOps&, const void*, ArchiveWriter&,
                         FieldEncodeContext&) noexcept {
    return Result<uint32>::Failure(ErrorCode::Unsupported);
}

Result<void> DecodeBox(const RuntimeExternalFieldOps&, ConstructionContext*, ObjectHandle, void*,
                       const FieldView&, FieldDecodeContext&) noexcept {
    return Result<void>::Failure(ErrorCode::Unsupported);
}

Result<void> LoadBox(const RuntimeExternalFieldOps&, const ExternalFieldTarget&, void*) noexcept {
    return Result<void>::Success();
}

Result<void> PrepareBox(const RuntimeExternalFieldOps&, const ExternalFieldTarget&, void*,
                        PreparedExternalStore&) noexcept {
    return Result<void>::Success();
}

void CommitBox(const RuntimeExternalFieldOps&, PreparedExternalStore&) noexcept {
}

void DiscardBox(const RuntimeExternalFieldOps&, PreparedExternalStore&) noexcept {
}

Result<void> EnterBox(detail::PathCursor&, void*) noexcept {
    return Result<void>::Failure(ErrorCode::Unsupported);
}

Result<void> Attach(const RuntimeExternalInstanceOps&, ObjectHandle, Object&) noexcept {
    return Result<void>::Success();
}

void Release(const RuntimeExternalInstanceOps&, ObjectHandle) noexcept {
}

// host 연산 한 벌이다(slot은 형식마다 다르다).
RuntimeExternalFieldOps MakeExternal(const RuntimeParameterOps& slot) noexcept {
    RuntimeExternalFieldOps external;
    external.slot = &slot;
    external.encodeValue = &EncodeBox;
    external.decodeValue = &DecodeBox;
    external.load = &LoadBox;
    external.prepareStore = &PrepareBox;
    external.commitStore = &CommitBox;
    external.discardStore = &DiscardBox;
    return external;
}

FieldSchema ScalarField(Guid id, const char* name, usize length) noexcept {
    FieldSchema field;
    field.id = id;
    field.name = {name, length};
    field.value = {ValueKind::Int32, TypeId{}};
    return field;
}

FieldSchema ArrayField(Guid id) noexcept {
    FieldSchema field;
    field.id = id;
    field.name = {"Items", 5};
    field.value = {ValueKind::Array, TypeId{}};
    field.element = {ValueKind::Int32, TypeId{}};
    field.maxElements = 16;
    return field;
}

RuntimeFieldOps ExternalOps(Guid id, const RuntimeExternalFieldOps& external) noexcept {
    RuntimeFieldOps ops;
    ops.fieldId = id;
    ops.external = &external;
    return ops;
}

RuntimeTypeOps HostOps(Span<const RuntimeFieldOps> fields, bool hooks) noexcept {
    auto ops = MakeRuntimeTypeOps<Host>();
    ops.fields = fields;
    if (hooks) {
        ops.externalInstance.attach = &Attach;
        ops.externalInstance.release = &Release;
    }

    return ops;
}

Result<TypeRegistrationToken> RegisterHost(TypeRegistry& types, Span<const FieldSchema> fields,
                                           Span<const RuntimeFieldOps> ops, bool hooks) noexcept {
    return types.Register({HostType, 1, fields, {"Host", 4}}, HostOps(ops, hooks));
}

// 객체 안 단일 값 필드의 함수표다(등록만 — 부르지 않는다).
RuntimeFieldOps InObjectOps(Guid id) noexcept {
    RuntimeFieldOps ops;
    ops.fieldId = id;
    ops.read = [](const RuntimeFieldOps&, ObjectRegistry&, const ObjectAccessContext&, ObjectHandle,
                  FieldValue&) noexcept { return Result<void>::Success(); };
    ops.write = [](ObjectRegistry&, const ObjectAccessContext&, ObjectHandle,
                   const FieldValue&) noexcept { return Result<void>::Success(); };
    ops.writeStaged = [](const RuntimeFieldOps&, ConstructionContext&, ObjectHandle,
                         const FieldValue&) noexcept { return Result<void>::Success(); };
    return ops;
}

// 객체 밖 필드를 가진 Abstract 기반과 그 구체 파생이다(hook 사슬 규칙).
struct AbstractHost : Object {};

struct ConcreteHost final : AbstractHost {};

constexpr TypeId AbstractHostType{0x584633, 1};
constexpr TypeId ConcreteHostType{0x584634, 1};

} // namespace

// 단일 값·aggregate 객체 밖 필드를 받고, 등록된 복사본의 값 단위 칸을 dispatcher로 채운다(XF1에서
// dispatcher는 Unsupported). 입력 함수표는 바뀌지 않는다.
TEST(ExternalField_RegistersAndBindsDispatch) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    {
        const RuntimeParameterOps intSlot = detail::ParameterOpsOf<int32>();
        const RuntimeParameterOps arraySlot = detail::ParameterOpsOf<Array<int32>>();
        RuntimeExternalFieldOps count = MakeExternal(intSlot);
        RuntimeExternalFieldOps items = MakeExternal(arraySlot);
        items.enter = &EnterBox;
        const FieldSchema fields[] = {ScalarField(CountId, "Count", 5), ArrayField(ItemsId)};
        const RuntimeFieldOps ops[] = {ExternalOps(CountId, count), ExternalOps(ItemsId, items)};
        auto token = RegisterHost(types, fields, ops, true);
        REQUIRE(token);
        CHECK(ops[0].read == nullptr);
        CHECK(ops[0].encode == nullptr);

        auto lease = types.Acquire(HostType);
        REQUIRE(lease);
        const usize countIndex = lease.Value().FieldIndex(CountId);
        const usize itemsIndex = lease.Value().FieldIndex(ItemsId);
        REQUIRE(countIndex != TypeLease::NoField);
        REQUIRE(itemsIndex != TypeLease::NoField);
        CHECK(lease.Value().IsExternalField(countIndex));
        CHECK(lease.Value().IsExternalField(itemsIndex));
        const RuntimeFieldOps* bound = lease.Value().FieldOps(countIndex);
        REQUIRE(bound);
        CHECK(bound->external == &count);
        CHECK(bound->read != nullptr);
        CHECK(bound->writeStaged != nullptr);
        CHECK(bound->readStaged != nullptr);
        CHECK(bound->encode != nullptr);
        CHECK(bound->decode != nullptr);
        CHECK(bound->path == nullptr);

        // dispatcher는 host 연산을 부른다(이 host의 load는 상자를 그대로 두어 기본값 0을 읽는다 —
        // 값 흐름은 ExternalFieldAccessTests).
        ObjectRegistry objects(allocator, types, {0x584631, 1});
        const ObjectAccessContext access = objects.OwnerAccess();
        {
            auto object = objects.NewObject<Host>(access, HostType);
            REQUIRE(object);
            const ObjectHandle handle = object.Value().Handle();
            FieldValue value(allocator);
            REQUIRE(bound->Read(objects, access, handle, value));
            CHECK(value.kind == ValueKind::Int32);
            CHECK(value.signedInteger == 0);
            value.signedInteger = 3;
            CHECK(bound->write(objects, access, handle, value));
        }

        lease.Value().Reset();
        CHECK(objects.Shutdown(access));
        CHECK(types.Unregister(token.Value()));
    }

    CHECK(types.Shutdown());
}

// 등록 거부(XF-D4·XF-D5·XF-D6): 객체 안 칸과 함께, host 연산 빠짐, 단일 값의 변환 없음, aggregate의
// enter 없음, 강한 참조, instance hook 없음(구체 클래스)·객체 밖 필드 없이 hook.
TEST(ExternalField_RejectsInvalidTables) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    {
        const RuntimeParameterOps intSlot = detail::ParameterOpsOf<int32>();
        const RuntimeParameterOps arraySlot = detail::ParameterOpsOf<Array<int32>>();
        const FieldSchema scalar[] = {ScalarField(CountId, "Count", 5)};
        const FieldSchema array[] = {ArrayField(ItemsId)};

        // 객체 안 칸(read)과 함께 둘 수 없다.
        {
            RuntimeExternalFieldOps external = MakeExternal(intSlot);
            RuntimeFieldOps ops = ExternalOps(CountId, external);
            ops.read = [](const RuntimeFieldOps&, ObjectRegistry&, const ObjectAccessContext&,
                          ObjectHandle, FieldValue&) noexcept { return Result<void>::Success(); };
            CHECK(RegisterHost(types, scalar, {&ops, 1}, true).Error() ==
                  ErrorCode::InvalidArgument);
        }

        // host 연산이 빠지면 안 된다.
        {
            RuntimeExternalFieldOps external = MakeExternal(intSlot);
            external.commitStore = nullptr;
            const RuntimeFieldOps ops = ExternalOps(CountId, external);
            CHECK(RegisterHost(types, scalar, {&ops, 1}, true).Error() ==
                  ErrorCode::InvalidArgument);
        }

        // 단일 값은 FieldValue 변환이 있어야 한다(aggregate slot을 단일 값 필드에).
        {
            const RuntimeExternalFieldOps external = MakeExternal(arraySlot);
            const RuntimeFieldOps ops = ExternalOps(CountId, external);
            CHECK(RegisterHost(types, scalar, {&ops, 1}, true).Error() ==
                  ErrorCode::InvalidArgument);
        }

        // aggregate는 enter가 있어야 한다.
        {
            const RuntimeExternalFieldOps external = MakeExternal(arraySlot);
            const RuntimeFieldOps ops = ExternalOps(ItemsId, external);
            CHECK(RegisterHost(types, array, {&ops, 1}, true).Error() ==
                  ErrorCode::InvalidArgument);
        }

        // Registry 참조(강한 참조)는 객체 밖에 둘 수 없다.
        {
            const RuntimeParameterOps refSlot = detail::ParameterOpsOf<ObjectHandle>();
            const RuntimeExternalFieldOps external = MakeExternal(refSlot);
            FieldSchema reference;
            reference.id = TargetId;
            reference.kind = FieldKind::ObjectReference;
            reference.name = {"Target", 6};
            reference.value = {ValueKind::ObjectReference, TypeId{}};
            const RuntimeFieldOps ops = ExternalOps(TargetId, external);
            CHECK(RegisterHost(types, {&reference, 1}, {&ops, 1}, true).Error() ==
                  ErrorCode::InvalidArgument);
        }

        // 객체 밖 필드가 있는 구체 클래스는 instance hook이 있어야 하고, hook은 attach·release가
        // 함께다(context만·한쪽만은 안 된다).
        {
            const RuntimeExternalFieldOps external = MakeExternal(intSlot);
            const RuntimeFieldOps ops = ExternalOps(CountId, external);
            CHECK(RegisterHost(types, scalar, {&ops, 1}, false).Error() ==
                  ErrorCode::InvalidArgument);
            auto attachOnly = HostOps({}, false);
            attachOnly.externalInstance.attach = &Attach;
            CHECK(types.Register({HostType, 1, {}, {"Host", 4}}, Move(attachOnly)).Error() ==
                  ErrorCode::InvalidArgument);
            static const int marker = 0;
            auto contextOnly = HostOps({}, false);
            contextOnly.externalInstance.context = &marker;
            CHECK(types.Register({HostType, 1, {}, {"Host", 4}}, Move(contextOnly)).Error() ==
                  ErrorCode::InvalidArgument);
        }

        // 객체 밖 필드가 없는 클래스도 hook을 둘 수 있다(필드 없는 스크립트 클래스의 VM instance).
        {
            auto hooked = RegisterHost(types, {}, {}, true);
            REQUIRE(hooked);
            CHECK(types.Unregister(hooked.Value()));
        }

        CHECK(types.Stats().registeredTypes == 0);
    }

    CHECK(types.Shutdown());
}

// 파생은 상속 필드의 저장 모드(객체 안·밖)를 바꿀 수 없다(TypeMismatch).
TEST(ExternalField_DerivedKeepsStorageMode) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    {
        const RuntimeParameterOps intSlot = detail::ParameterOpsOf<int32>();
        const RuntimeExternalFieldOps external = MakeExternal(intSlot);
        const FieldSchema fields[] = {ScalarField(CountId, "Count", 5)};
        const RuntimeFieldOps baseOps[] = {ExternalOps(CountId, external)};
        auto base = RegisterHost(types, fields, baseOps, true);
        REQUIRE(base);

        // 파생이 같은 필드를 객체 안 함수표로 싣는다.
        RuntimeFieldOps inObject;
        inObject.fieldId = CountId;
        inObject.read = [](const RuntimeFieldOps&, ObjectRegistry&, const ObjectAccessContext&,
                           ObjectHandle, FieldValue&) noexcept { return Result<void>::Success(); };
        inObject.write = [](ObjectRegistry&, const ObjectAccessContext&, ObjectHandle,
                            const FieldValue&) noexcept { return Result<void>::Success(); };
        inObject.writeStaged = [](const RuntimeFieldOps&, ConstructionContext&, ObjectHandle,
                                  const FieldValue&) noexcept { return Result<void>::Success(); };
        auto childOps = MakeRuntimeTypeOps<HostChild>();
        childOps.nativeBaseType = NativeTypeKey<Host>();
        childOps.fields = {&inObject, 1};
        childOps.externalInstance.attach = &Attach;
        childOps.externalInstance.release = &Release;
        TypeSchema child{HostChildType, 1, fields, {"HostChild", 9}};
        child.baseType = HostType;
        CHECK(types.Register(child, Move(childOps)).Error() == ErrorCode::TypeMismatch);
        CHECK(types.Unregister(base.Value()));
    }

    CHECK(types.Shutdown());
}

// revision 비교는 객체 안 필드만 본다(XF-D9): 객체 밖 필드를 더한 revision은 같은 저장 배치다.
TEST(ExternalField_RevisionIgnoresExternalFields) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    {
        const RuntimeParameterOps intSlot = detail::ParameterOpsOf<int32>();
        const RuntimeExternalFieldOps external = MakeExternal(intSlot);
        const FieldSchema first[] = {ScalarField(CountId, "Count", 5)};
        const RuntimeFieldOps firstOps[] = {ExternalOps(CountId, external)};
        auto token = RegisterHost(types, first, firstOps, true);
        REQUIRE(token);
        auto before = types.Acquire(HostType);
        REQUIRE(before);

        // 객체 밖 필드를 하나 더하고 앞에 끼운다(색인이 밀려도 같다).
        const FieldSchema second[] = {ScalarField(ExtraId, "Extra", 5),
                                      ScalarField(CountId, "Count", 5)};
        const RuntimeFieldOps secondOps[] = {ExternalOps(ExtraId, external),
                                             ExternalOps(CountId, external)};
        auto revised = types.RegisterRevision(token.Value(), {HostType, 1, second, {"Host", 4}},
                                              HostOps(secondOps, true));
        REQUIRE(revised);
        auto after = types.Acquire(HostType);
        REQUIRE(after);
        CHECK(after.Value().Revision() == before.Value().Revision() + 1);
        CHECK(before.Value().HasSameObjectLayout(after.Value()));
        CHECK(after.Value().HasSameObjectLayout(before.Value()));
        before.Value().Reset();
        after.Value().Reset();
        CHECK(types.Unregister(revised.Value()));
    }

    CHECK(types.Shutdown());
}

// 거부 사례 나머지(XF-D4·XF-D5): 객체 안 칸(apply·setter·getter·storage·path) 하나씩, Event,
// EditorOnly, 단일 값의 변환 반쪽, prepareStore·discardStore 빠짐, 같은 FieldId 두 번.
TEST(ExternalField_RejectsEachInObjectSlotAndFlag) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    {
        const RuntimeParameterOps intSlot = detail::ParameterOpsOf<int32>();
        const RuntimeExternalFieldOps external = MakeExternal(intSlot);
        const FieldSchema scalar[] = {ScalarField(CountId, "Count", 5)};
        for (uint32 slot = 0; slot < 5; ++slot) {
            RuntimeFieldOps ops = ExternalOps(CountId, external);
            switch (slot) {
            case 0:
                ops.apply = [](Object&) noexcept {};
                break;
            case 1:
                ops.setter = [](Object&, void*) noexcept { return Result<void>::Success(); };
                break;
            case 2:
                ops.getter = [](const Object&, void*, Allocator&) noexcept {
                    return Result<void>::Success();
                };
                break;
            case 3:
                ops.storage = [](const Object&) noexcept { return Span<const uint8>(); };
                break;
            default:
                ops.path = [](const RuntimeFieldOps&, detail::PathCursor&) noexcept {
                    return Result<void>::Success();
                };
                break;
            }

            CHECK(RegisterHost(types, scalar, {&ops, 1}, true).Error() ==
                  ErrorCode::InvalidArgument);
        }

        // Event·EditorOnly 필드는 객체 밖에 둘 수 없다.
        {
            FieldSchema event = ScalarField(CountId, "Count", 5);
            event.kind = FieldKind::Event;
            const RuntimeFieldOps ops = ExternalOps(CountId, external);
            CHECK(RegisterHost(types, {&event, 1}, {&ops, 1}, true).Error() ==
                  ErrorCode::InvalidArgument);
            FieldSchema editorOnly = ScalarField(CountId, "Count", 5);
            editorOnly.flags = static_cast<uint32>(FieldFlags::EditorOnly);
            CHECK(RegisterHost(types, {&editorOnly, 1}, {&ops, 1}, true).Error() ==
                  ErrorCode::InvalidArgument);
        }

        // 단일 값의 변환이 반쪽이면 안 된다.
        {
            RuntimeParameterOps half = intSlot;
            half.write = nullptr;
            const RuntimeExternalFieldOps halfExternal = MakeExternal(half);
            const RuntimeFieldOps ops = ExternalOps(CountId, halfExternal);
            CHECK(RegisterHost(types, scalar, {&ops, 1}, true).Error() ==
                  ErrorCode::InvalidArgument);
        }

        // 두 단계 store의 나머지 연산도 있어야 한다.
        {
            RuntimeExternalFieldOps noPrepare = MakeExternal(intSlot);
            noPrepare.prepareStore = nullptr;
            RuntimeExternalFieldOps noDiscard = MakeExternal(intSlot);
            noDiscard.discardStore = nullptr;
            const RuntimeFieldOps prepareOps = ExternalOps(CountId, noPrepare);
            const RuntimeFieldOps discardOps = ExternalOps(CountId, noDiscard);
            CHECK(RegisterHost(types, scalar, {&prepareOps, 1}, true).Error() ==
                  ErrorCode::InvalidArgument);
            CHECK(RegisterHost(types, scalar, {&discardOps, 1}, true).Error() ==
                  ErrorCode::InvalidArgument);
        }

        // 같은 필드의 객체 밖 함수표가 두 번이면 AlreadyExists다(필드 수와 함수표 수는 같다).
        {
            const FieldSchema pair[] = {ScalarField(CountId, "Count", 5),
                                        ScalarField(ExtraId, "Extra", 5)};
            const RuntimeFieldOps ops[] = {ExternalOps(CountId, external),
                                           ExternalOps(CountId, external)};
            CHECK(RegisterHost(types, pair, ops, true).Error() == ErrorCode::AlreadyExists);
        }

        CHECK(types.Stats().registeredTypes == 0);
    }

    CHECK(types.Shutdown());
}

// instance hook 규칙(XF-D6): 객체 밖 필드를 가진 Abstract 기반은 hook 없이 등록되고, 그 필드를
// 상속한 구체 파생은 hook이 있어야 한다.
TEST(ExternalField_InstanceHooksFollowChain) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    {
        const RuntimeParameterOps intSlot = detail::ParameterOpsOf<int32>();
        const RuntimeExternalFieldOps external = MakeExternal(intSlot);
        const FieldSchema fields[] = {ScalarField(CountId, "Count", 5)};
        const RuntimeFieldOps baseOps[] = {ExternalOps(CountId, external)};
        auto abstractOps = MakeRuntimeTypeOps<AbstractHost, true>();
        abstractOps.fields = baseOps;
        TypeSchema abstractSchema{AbstractHostType, 1, fields, {"AbstractHost", 12}};
        abstractSchema.flags = static_cast<uint32>(TypeFlags::Abstract);
        auto base = types.Register(abstractSchema, Move(abstractOps));
        REQUIRE(base);

        const auto childOps = [&baseOps](bool hooks) noexcept {
            auto ops = MakeRuntimeTypeOps<ConcreteHost>();
            ops.nativeBaseType = NativeTypeKey<AbstractHost>();
            ops.fields = baseOps;
            if (hooks) {
                ops.externalInstance.attach = &Attach;
                ops.externalInstance.release = &Release;
            }

            return ops;
        };
        TypeSchema child{ConcreteHostType, 1, fields, {"ConcreteHost", 12}};
        child.baseType = AbstractHostType;
        CHECK(types.Register(child, childOps(false)).Error() == ErrorCode::InvalidArgument);
        auto concrete = types.Register(child, childOps(true));
        REQUIRE(concrete);
        CHECK(types.Unregister(concrete.Value()));
        CHECK(types.Unregister(base.Value()));
    }

    CHECK(types.Shutdown());
}

// 상속 객체 밖 필드는 상자 형식(값 ops의 native 타입)도 같아야 한다(TypeMismatch).
TEST(ExternalField_InheritedBoxTypeMustMatch) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    {
        const RuntimeParameterOps intSlot = detail::ParameterOpsOf<int32>();
        const RuntimeParameterOps wideSlot = detail::ParameterOpsOf<int64>();
        const RuntimeExternalFieldOps external = MakeExternal(intSlot);
        const RuntimeExternalFieldOps wide = MakeExternal(wideSlot);
        const FieldSchema fields[] = {ScalarField(CountId, "Count", 5)};
        const RuntimeFieldOps baseOps[] = {ExternalOps(CountId, external)};
        auto base = RegisterHost(types, fields, baseOps, true);
        REQUIRE(base);

        const RuntimeFieldOps wideOps[] = {ExternalOps(CountId, wide)};
        auto childOps = MakeRuntimeTypeOps<HostChild>();
        childOps.nativeBaseType = NativeTypeKey<Host>();
        childOps.fields = wideOps;
        childOps.externalInstance.attach = &Attach;
        childOps.externalInstance.release = &Release;
        TypeSchema child{HostChildType, 1, fields, {"HostChild", 9}};
        child.baseType = HostType;
        CHECK(types.Register(child, Move(childOps)).Error() == ErrorCode::TypeMismatch);
        CHECK(types.Unregister(base.Value()));
    }

    CHECK(types.Shutdown());
}

// 객체 밖 필드 쓰기도 값 검증(형식)이 dispatcher보다 먼저다.
TEST(ExternalField_WriteValidatesBeforeDispatch) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    {
        const RuntimeParameterOps intSlot = detail::ParameterOpsOf<int32>();
        const RuntimeExternalFieldOps external = MakeExternal(intSlot);
        const FieldSchema fields[] = {ScalarField(CountId, "Count", 5)};
        const RuntimeFieldOps ops[] = {ExternalOps(CountId, external)};
        auto token = RegisterHost(types, fields, ops, true);
        REQUIRE(token);
        auto lease = types.Acquire(HostType);
        REQUIRE(lease);
        const RuntimeFieldOps* bound = lease.Value().FieldOps(lease.Value().FieldIndex(CountId));
        REQUIRE(bound);
        ObjectRegistry objects(allocator, types, {0x584635, 1});
        const ObjectAccessContext access = objects.OwnerAccess();
        {
            auto object = objects.NewObject<Host>(access, HostType);
            REQUIRE(object);
            FieldValue value(allocator);
            value.kind = ValueKind::Float32;
            value.float32 = 1.0f;
            CHECK(bound->write(objects, access, object.Value().Handle(), value).Error() ==
                  ErrorCode::TypeMismatch);
        }

        lease.Value().Reset();
        CHECK(objects.Shutdown(access));
        CHECK(types.Unregister(token.Value()));
    }

    CHECK(types.Shutdown());
}

// revision 비교는 객체 안 필드가 다르거나 같은 ID의 저장 모드가 바뀌면 다르다(XF-D9).
TEST(ExternalField_RevisionDetectsInObjectChanges) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    {
        const RuntimeParameterOps intSlot = detail::ParameterOpsOf<int32>();
        const RuntimeExternalFieldOps external = MakeExternal(intSlot);
        const FieldSchema fields[] = {ScalarField(CountId, "Count", 5),
                                      ScalarField(ExtraId, "Extra", 5)};
        const RuntimeFieldOps firstOps[] = {InObjectOps(CountId), ExternalOps(ExtraId, external)};
        auto token = RegisterHost(types, fields, firstOps, true);
        REQUIRE(token);
        auto first = types.Acquire(HostType);
        REQUIRE(first);

        // 객체 안 필드의 flag가 바뀐 revision은 다르다.
        FieldSchema changed[] = {ScalarField(CountId, "Count", 5),
                                 ScalarField(ExtraId, "Extra", 5)};
        changed[0].flags = static_cast<uint32>(FieldFlags::Transient);
        auto second = types.RegisterRevision(token.Value(), {HostType, 1, changed, {"Host", 4}},
                                             HostOps(firstOps, true));
        REQUIRE(second);
        auto flagged = types.Acquire(HostType);
        REQUIRE(flagged);
        CHECK(!first.Value().HasSameObjectLayout(flagged.Value()));

        // 같은 ID가 객체 안에서 객체 밖으로 옮긴 revision도 다르다.
        const RuntimeFieldOps movedOps[] = {ExternalOps(CountId, external),
                                            ExternalOps(ExtraId, external)};
        auto third = types.RegisterRevision(second.Value(), {HostType, 1, fields, {"Host", 4}},
                                            HostOps(movedOps, true));
        REQUIRE(third);
        auto moved = types.Acquire(HostType);
        REQUIRE(moved);
        CHECK(!first.Value().HasSameObjectLayout(moved.Value()));
        CHECK(!moved.Value().HasSameObjectLayout(first.Value()));
        first.Value().Reset();
        flagged.Value().Reset();
        moved.Value().Reset();
        CHECK(types.Unregister(third.Value()));
    }

    CHECK(types.Shutdown());
}

} // namespace external_field_registration_tests_file
