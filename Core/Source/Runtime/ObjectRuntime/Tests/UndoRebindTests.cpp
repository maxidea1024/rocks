#include "ForeignModuleOps.h"

#include <ReflectionTestFixtures/ClassDefaultsFixture.generated.h>
#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/DetachedPath.h>
#include <Object/EditObjects.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>

// undo 기록 다시 묶기 시험이다(Docs/Design/ChangeNotification.ko.md CN-D32 — Strata RM1, Sparks
// reload 뒤 기록부가 옛 revision에서 잡은 기록을 새 객체·새 revision에 잇는다): 배치가 같은 클래스
// revision의 값·참조 기록 다시 묶기(옛 lease를 놓음, 묶은 기록을 새 객체에 쓸 수 있음), 같은
// TypeId의 새 revision struct·enum 필드 거부(TypeMismatch — 기록은 그대로), 빈 기록·없는 필드 거부,
// 값 상자 안 weak 교체(ReplaceUndoValueHandles), 다른 모듈의 연산 표를 쓰는 revision에 값 상자를
// 다시 묶기·쓰기(형식 이름으로 견준다 — 참조 기록은 UndoRebindModuleTests.cpp).
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;
using reflection_fixture::DefaultsAbstractBase;
using reflection_fixture::DefaultsCounter;
using reflection_fixture::DefaultsHolder;
using reflection_fixture::DefaultsMode;
using reflection_fixture::DefaultsNest;
using reflection_fixture::DefaultsPair;
using reflection_fixture::DefaultsPoint;

namespace undo_rebind_tests_file {

namespace {

template <class T>
ErrorCode ErrorOf(const Result<T>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
}

// 타입을 하나씩 등록해 token을 쥐고(revision 등록용), 만든 객체의 root를 쥔다(소멸: 객체 →
// Registry → 등록).
struct Fixture {
    explicit Fixture(SystemAllocator& allocator_) noexcept
        : moduleFields{Array<RuntimeFieldOps>(allocator_), Array<RuntimeFieldOps>(allocator_)},
          types(allocator_), registry(allocator_, types, {0x52424E44, 1}),
          access(registry.OwnerAccess()), roots(allocator_) {
    }

    bool Start() noexcept {
        auto modeToken = GeneratedType<DefaultsMode>::Register(types);
        auto pointToken = GeneratedType<DefaultsPoint>::Register(types);
        auto pairToken = GeneratedType<DefaultsPair>::Register(types);
        auto nestToken = GeneratedType<DefaultsNest>::Register(types);
        auto baseToken = GeneratedType<DefaultsAbstractBase>::Register(types);
        auto holderToken = GeneratedType<DefaultsHolder>::Register(types);
        auto counterToken = GeneratedType<DefaultsCounter>::Register(types);
        if (!modeToken || !pointToken || !pairToken || !nestToken || !baseToken || !holderToken ||
            !counterToken) {
            return false;
        }

        mode = modeToken.Value();
        point = pointToken.Value();
        nest = nestToken.Value();
        holder = holderToken.Value();
        return true;
    }

    // T를 만들어 root로 쥐고 handle을 돌려준다(실패면 null).
    template <class T>
    ObjectHandle Make() noexcept {
        auto made = registry.NewObject<T>(access, TypeIdOf<T>(), {}, {});
        if (!made) {
            return ObjectHandle{};
        }

        const ObjectHandle handle = made.Value().Handle();
        auto pinned = registry.TryPin<Object>(access, handle);
        if (!pinned || !roots.TryPushBack(Move(pinned.Value()))) {
            return ObjectHandle{};
        }

        return handle;
    }

    // owner의 지금 값이다(읽지 못하면 nullptr — 다음 Registry 호출 전까지 쓴다).
    DefaultsHolder* Read(ObjectHandle owner) noexcept {
        auto borrowed = registry.Resolve<DefaultsHolder>(access, owner);
        if (!borrowed) {
            return nullptr;
        }

        auto resolved = borrowed.Value().Get();
        return resolved ? resolved.Value() : nullptr;
    }

    static Guid Id(const char* name) noexcept {
        for (const FieldSchema& field : GeneratedType<DefaultsHolder>::Schema().fields) {
            if (StringView(field.name.Data(), field.name.Size()) == StringView(name)) {
                return field.id;
            }
        }

        return Guid{};
    }

    // object의 지금 형에서 field의 스키마 자리다(없으면 null — lease는 호출자가 쥔 동안 유효).
    const FieldSchema* CurrentField(ObjectHandle object, Guid field, TypeLease& lease) noexcept {
        auto acquired = registry.AcquireType(access, object);
        if (!acquired) {
            return nullptr;
        }

        lease = Move(acquired.Value());
        const usize position = lease.FieldIndex(field);
        return position == TypeLease::NoField ? nullptr : &lease.Schema().fields[position];
    }

    // DefaultsHolder의 새 revision을 같은 배치로 등록한다.
    bool ReviseHolder() noexcept {
        auto next = types.RegisterRevision(holder, GeneratedType<DefaultsHolder>::Schema(),
                                           GeneratedType<DefaultsHolder>::Ops());
        if (!next) {
            return false;
        }

        holder = next.Value();
        return true;
    }

    // DefaultsMode·DefaultsPoint와 그것을 쓰는 DefaultsNest를 새 revision으로 등록한다(TypeId는
    // 그대로, 레코드는 새것 — Sparks enum·struct 선언 변경과 같은 모양).
    bool ReviseValueTypes() noexcept {
        RuntimeEnumOps modeOps;
        modeOps.nativeType = NativeTypeKey<DefaultsMode>();
        auto nextMode =
            types.RegisterRevision(mode, GeneratedType<DefaultsMode>::Schema(), modeOps);
        auto nextPoint = types.RegisterRevision(point, GeneratedType<DefaultsPoint>::Schema(),
                                                GeneratedType<DefaultsPoint>::Ops());
        if (!nextMode || !nextPoint) {
            return false;
        }

        auto nextNest = types.RegisterRevision(nest, GeneratedType<DefaultsNest>::Schema(),
                                               GeneratedType<DefaultsNest>::Ops());
        if (!nextNest) {
            return false;
        }

        mode = nextMode.Value();
        point = nextPoint.Value();
        nest = nextNest.Value();
        return true;
    }

    // DefaultsHolder의 새 revision을 등록한다. 값 필드의 분리·붙이기는 Module이 만든 연산 표를 쓴다
    // (Modular 타깃에서 다른 모듈의 파생 클래스가 상속한 필드를 다루는 모양). Module마다 한 번만
    // 부른다.
    template <int Module, bool Named>
    bool ReviseHolderFrom() noexcept {
        RuntimeTypeOps ops = GeneratedType<DefaultsHolder>::Ops();
        Array<RuntimeFieldOps>& fields = moduleFields[Module];
        if (!fields.TryAppend(ops.fields)) {
            return false;
        }

        using foreign_module_test::ValuePath;
        const struct {
            Guid field;
            FieldPathFunction path;
        } paths[] = {
            {Id("count"),
             &ValuePath<DefaultsHolder, ValueKind::Int32, &DefaultsHolder::count, Module, Named>},
            {Id("label"), &ValuePath<DefaultsHolder, ValueKind::Utf8String, &DefaultsHolder::label,
                                     Module, Named>},
            {Id("values"),
             &ValuePath<DefaultsHolder, ValueKind::Int32, &DefaultsHolder::values, Module, Named>},
            {Id("mode"),
             &ValuePath<DefaultsHolder, ValueKind::Enum, &DefaultsHolder::mode, Module, Named>},
            {Id("point"),
             &ValuePath<DefaultsHolder, ValueKind::Struct, &DefaultsHolder::point, Module, Named>},
        };
        for (const auto& path : paths) {
            bool found = false;
            for (RuntimeFieldOps& field : fields) {
                if (field.fieldId == path.field) {
                    field.path = path.path;
                    found = true;
                }
            }

            if (!found) {
                return false;
            }
        }

        ops.fields = fields.View();
        auto next =
            types.RegisterRevision(holder, GeneratedType<DefaultsHolder>::Schema(), Move(ops));
        if (!next) {
            return false;
        }

        holder = next.Value();
        return true;
    }

    // Module별 revision의 필드 함수표다(등록부보다 오래 산다 — 먼저 선언).
    static constexpr usize ModuleCount = 2;
    Array<RuntimeFieldOps> moduleFields[ModuleCount];
    TypeRegistry types;
    ObjectRegistry registry;
    ObjectAccessContext access;
    Array<RootRef<Object>> roots;
    TypeRegistrationToken mode{};
    TypeRegistrationToken point{};
    TypeRegistrationToken nest{};
    TypeRegistrationToken holder{};
};

// handle 하나를 다른 handle로 바꾸는 replace의 user다.
struct HandleSwap {
    ObjectHandle from{};
    ObjectHandle to{};
};

ObjectHandle SwapHandle(void* user, ObjectHandle handle) noexcept {
    const auto& swap = *static_cast<const HandleSwap*>(user);
    return handle == swap.from ? swap.to : handle;
}

} // namespace

// 배치가 같은 클래스 revision: 옛 객체에서 잡은 값 상자(int·struct·enum·weak)와 참조 기록이 새
// revision 객체의 필드에 묶이고(새 스키마 자리를 가리킴), 묶을 때마다 옛 revision lease 하나를
// 놓는다. 이미 묶였으면 무동작이다. 묶은 기록은 새 객체에 그대로 쓸 수 있다.
TEST(UndoRebind_SameLayoutRevisionRebinds) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    const ObjectHandle old = fixture.Make<DefaultsHolder>();
    const ObjectHandle target = fixture.Make<DefaultsCounter>();
    REQUIRE(!old.IsNull() && !target.IsNull());
    {
        DefaultsHolder* object = fixture.Read(old);
        REQUIRE(object);
        object->count = 5;
        object->point.x = 9;
        object->mode = DefaultsMode::First;
        object->weak = WeakObjectRef<Object>(target);
        REQUIRE(fixture.registry.SetReference(fixture.access, old, object->link, target));
    }

    Allocator& objects = fixture.registry.ObjectAllocator();
    const Guid valueFields[] = {Fixture::Id("count"), Fixture::Id("point"), Fixture::Id("mode"),
                                Fixture::Id("weak")};
    const Guid linkField = Fixture::Id("link");
    DetachedValue boxes[] = {DetachedValue(objects), DetachedValue(objects), DetachedValue(objects),
                             DetachedValue(objects)};
    for (usize index = 0; index < 4; ++index) {
        REQUIRE(!(valueFields[index] == Guid{}));
        REQUIRE(CaptureUndoValue(fixture.registry, fixture.access, old, valueFields[index],
                                 boxes[index]));
    }

    UndoReferenceValue link(objects);
    REQUIRE(CaptureUndoReferences(fixture.registry, fixture.access, old, linkField, link));

    REQUIRE(fixture.ReviseHolder());
    const ObjectHandle fresh = fixture.Make<DefaultsHolder>();
    REQUIRE(!fresh.IsNull());
    TypeLease current;
    for (usize index = 0; index < 4; ++index) {
        const FieldSchema* field = fixture.CurrentField(fresh, valueFields[index], current);
        REQUIRE(field);
        CHECK(boxes[index].Field() != field);
        const uint32 retiredBefore = fixture.types.Stats().retiredLeases;
        REQUIRE(RebindUndoValue(fixture.registry, fixture.access, fresh, boxes[index]));
        CHECK(boxes[index].Field() == field);
        CHECK(fixture.types.Stats().retiredLeases + 1 == retiredBefore);
    }

    const uint32 retiredBeforeLink = fixture.types.Stats().retiredLeases;
    REQUIRE(RebindUndoReferences(fixture.registry, fixture.access, fresh, link));
    CHECK(fixture.types.Stats().retiredLeases + 1 == retiredBeforeLink);

    // 이미 지금 필드에 묶였으면 무동작이다.
    const FieldSchema* bound = boxes[0].Field();
    REQUIRE(RebindUndoValue(fixture.registry, fixture.access, fresh, boxes[0]));
    CHECK(boxes[0].Field() == bound);
    REQUIRE(RebindUndoReferences(fixture.registry, fixture.access, fresh, link));

    DetachedValue* const values[] = {&boxes[0], &boxes[1], &boxes[2], &boxes[3]};
    const Guid referenceFields[] = {linkField};
    UndoReferenceValue* const references[] = {&link};
    const UndoTarget write{fresh, valueFields, values, referenceFields, references};
    REQUIRE(AssignDetachedValues(fixture.registry, fixture.access, write));
    DefaultsHolder* written = fixture.Read(fresh);
    REQUIRE(written);
    CHECK(written->count == 5);
    CHECK(written->point.x == 9);
    CHECK(written->mode == DefaultsMode::First);
    CHECK(written->weak.Handle() == target);
    CHECK(written->link.Handle() == target);
}

// 같은 TypeId의 새 revision enum·struct(배치가 다를 수 있다)를 담은 필드는 묶지 않는다:
// TypeMismatch이고 상자는 옛 필드·lease를 그대로 쥔다. 형이 그대로인 필드(int)는 묶인다.
TEST(UndoRebind_RevisedValueTypeIsMismatch) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    const ObjectHandle old = fixture.Make<DefaultsHolder>();
    REQUIRE(!old.IsNull());
    Allocator& objects = fixture.registry.ObjectAllocator();
    const Guid fields[] = {Fixture::Id("count"), Fixture::Id("point"), Fixture::Id("mode"),
                           Fixture::Id("nest")};
    DetachedValue boxes[] = {DetachedValue(objects), DetachedValue(objects), DetachedValue(objects),
                             DetachedValue(objects)};
    for (usize index = 0; index < 4; ++index) {
        REQUIRE(
            CaptureUndoValue(fixture.registry, fixture.access, old, fields[index], boxes[index]));
    }

    REQUIRE(fixture.ReviseValueTypes());
    REQUIRE(fixture.ReviseHolder());
    const ObjectHandle fresh = fixture.Make<DefaultsHolder>();
    REQUIRE(!fresh.IsNull());

    REQUIRE(RebindUndoValue(fixture.registry, fixture.access, fresh, boxes[0]));
    for (usize index = 1; index < 4; ++index) {
        const FieldSchema* before = boxes[index].Field();
        CHECK(ErrorOf(RebindUndoValue(fixture.registry, fixture.access, fresh, boxes[index])) ==
              ErrorCode::TypeMismatch);
        CHECK(boxes[index].Field() == before);
        CHECK(!boxes[index].IsEmpty());
    }

    // 옛 객체 자신(옛 revision)에는 여전히 맞는다 — 실패가 상자를 바꾸지 않았다.
    const Guid pointField[] = {fields[1]};
    DetachedValue* const pointBox[] = {&boxes[1]};
    const UndoTarget back{old, pointField, pointBox, {}, {}};
    CHECK(AssignDetachedValues(fixture.registry, fixture.access, back));
}

// 거부: 빈 상자·빈 기록 InvalidArgument, 지금 형에 그 필드가 없음 NotFound(다른 클래스 객체),
// 죽은 대상의 handle은 조회 오류다. 실패는 기록을 바꾸지 않는다.
TEST(UndoRebind_Rejects) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    const ObjectHandle holder = fixture.Make<DefaultsHolder>();
    const ObjectHandle counter = fixture.Make<DefaultsCounter>();
    REQUIRE(!holder.IsNull() && !counter.IsNull());
    Allocator& objects = fixture.registry.ObjectAllocator();

    DetachedValue empty(objects);
    UndoReferenceValue emptyRecord(objects);
    CHECK(ErrorOf(RebindUndoValue(fixture.registry, fixture.access, holder, empty)) ==
          ErrorCode::InvalidArgument);
    CHECK(ErrorOf(RebindUndoReferences(fixture.registry, fixture.access, holder, emptyRecord)) ==
          ErrorCode::InvalidArgument);

    DetachedValue count(objects);
    REQUIRE(
        CaptureUndoValue(fixture.registry, fixture.access, holder, Fixture::Id("count"), count));
    UndoReferenceValue link(objects);
    REQUIRE(
        CaptureUndoReferences(fixture.registry, fixture.access, holder, Fixture::Id("link"), link));
    const FieldSchema* before = count.Field();
    CHECK(ErrorOf(RebindUndoValue(fixture.registry, fixture.access, counter, count)) ==
          ErrorCode::NotFound);
    CHECK(count.Field() == before);
    CHECK(ErrorOf(RebindUndoReferences(fixture.registry, fixture.access, counter, link)) ==
          ErrorCode::NotFound);
    CHECK(link.FieldId() == Fixture::Id("link"));

    CHECK(ErrorOf(RebindUndoValue(fixture.registry, fixture.access, ObjectHandle{}, count)) !=
          ErrorCode::None);
    CHECK(count.Field() == before);
}

// 값 상자 안 weak 교체: 가리키는 handle만 replace의 결과로 바뀌고 바꾼 수를 낸다(같은 handle이면
// 그대로, null이면 지우기). weak를 담을 수 없는 필드·빈 상자는 0, replace 없음은 InvalidArgument다.
// 상자의 ReadOnly 쓰기 허용은 원래대로 남는다. 바꾼 상자를 객체에 쓰면 그 handle이 된다.
TEST(UndoRebind_ReplaceUndoValueHandles) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    const ObjectHandle holder = fixture.Make<DefaultsHolder>();
    const ObjectHandle first = fixture.Make<DefaultsCounter>();
    const ObjectHandle second = fixture.Make<DefaultsCounter>();
    REQUIRE(!holder.IsNull() && !first.IsNull() && !second.IsNull());
    {
        DefaultsHolder* object = fixture.Read(holder);
        REQUIRE(object);
        object->weak = WeakObjectRef<Object>(first);
    }

    Allocator& objects = fixture.registry.ObjectAllocator();
    const Guid weakField[] = {Fixture::Id("weak")};
    DetachedValue weak(objects);
    REQUIRE(CaptureUndoValue(fixture.registry, fixture.access, holder, weakField[0], weak));
    const bool acceptedBefore = weak.AcceptsReadOnlyWrites();

    HandleSwap swap{first, second};
    auto replaced =
        ReplaceUndoValueHandles(fixture.registry, fixture.access, weak, &SwapHandle, &swap);
    REQUIRE(replaced);
    CHECK(replaced.Value() == 1);
    CHECK(weak.AcceptsReadOnlyWrites() == acceptedBefore);
    auto again =
        ReplaceUndoValueHandles(fixture.registry, fixture.access, weak, &SwapHandle, &swap);
    REQUIRE(again);
    CHECK(again.Value() == 0);

    DetachedValue* const weakBox[] = {&weak};
    const UndoTarget write{holder, weakField, weakBox, {}, {}};
    REQUIRE(AssignDetachedValues(fixture.registry, fixture.access, write));
    {
        DefaultsHolder* object = fixture.Read(holder);
        REQUIRE(object);
        CHECK(object->weak.Handle() == second);
    }

    // 상자는 쓰기 전 값(first)을 담는다 — 끝난 객체로 보고 지운다.
    HandleSwap clear{first, ObjectHandle{}};
    auto cleared =
        ReplaceUndoValueHandles(fixture.registry, fixture.access, weak, &SwapHandle, &clear);
    REQUIRE(cleared);
    CHECK(cleared.Value() == 1);
    REQUIRE(AssignDetachedValues(fixture.registry, fixture.access, write));
    {
        DefaultsHolder* object = fixture.Read(holder);
        REQUIRE(object);
        CHECK(object->weak.Handle().IsNull());
    }

    DetachedValue count(objects);
    REQUIRE(
        CaptureUndoValue(fixture.registry, fixture.access, holder, Fixture::Id("count"), count));
    auto none =
        ReplaceUndoValueHandles(fixture.registry, fixture.access, count, &SwapHandle, &swap);
    REQUIRE(none);
    CHECK(none.Value() == 0);
    DetachedValue empty(objects);
    auto nothing =
        ReplaceUndoValueHandles(fixture.registry, fixture.access, empty, &SwapHandle, &swap);
    REQUIRE(nothing);
    CHECK(nothing.Value() == 0);
    CHECK(ErrorOf(ReplaceUndoValueHandles(fixture.registry, fixture.access, weak, nullptr,
                                          &swap)) == ErrorCode::InvalidArgument);
}

// 참조 기록: 같은 FieldId·같은 모양이어도 기대 타입이 바뀐 필드(ObjectRef<Object> →
// ObjectRef<DefaultsCounter>)에는 묶지 않는다(TypeMismatch — 적용 때 경로가 대상 타입을 거부할 것을
// 미리 본다). 기록은 옛 lease를 그대로 쥐고 옛 객체에 여전히 쓸 수 있다.
TEST(UndoRebind_ReferenceTypeChangeIsMismatch) {
    SystemAllocator allocator;
    // revision 스키마 사본은 등록부보다 오래 산다(먼저 선언).
    Array<FieldSchema> revisedFields(allocator);
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    const ObjectHandle old = fixture.Make<DefaultsHolder>();
    const ObjectHandle target = fixture.Make<DefaultsCounter>();
    REQUIRE(!old.IsNull() && !target.IsNull());
    {
        DefaultsHolder* object = fixture.Read(old);
        REQUIRE(object);
        REQUIRE(fixture.registry.SetReference(fixture.access, old, object->link, target));
    }

    Allocator& objects = fixture.registry.ObjectAllocator();
    const Guid linkField = Fixture::Id("link");
    UndoReferenceValue link(objects);
    REQUIRE(CaptureUndoReferences(fixture.registry, fixture.access, old, linkField, link));

    const TypeSchema& schema = GeneratedType<DefaultsHolder>::Schema();
    REQUIRE(revisedFields.TryAppend(schema.fields));
    bool changed = false;
    for (FieldSchema& field : revisedFields) {
        if (field.id == linkField) {
            field.value.type = TypeIdOf<DefaultsCounter>();
            changed = true;
        }
    }

    REQUIRE(changed);
    TypeSchema revised = schema;
    revised.fields = revisedFields.View();
    auto next = fixture.types.RegisterRevision(fixture.holder, revised,
                                               GeneratedType<DefaultsHolder>::Ops());
    REQUIRE(next);
    fixture.holder = next.Value();
    const ObjectHandle fresh = fixture.Make<DefaultsHolder>();
    REQUIRE(!fresh.IsNull());

    CHECK(ErrorOf(RebindUndoReferences(fixture.registry, fixture.access, fresh, link)) ==
          ErrorCode::TypeMismatch);
    CHECK(link.FieldId() == linkField);
    const Guid referenceFields[] = {linkField};
    UndoReferenceValue* const references[] = {&link};
    const UndoTarget back{old, {}, {}, referenceFields, references};
    CHECK(AssignDetachedValues(fixture.registry, fixture.access, back));
}

// 형식 이름: 형식이 다르면 다르고, 이름 없는 namespace의 형식을 담으면 비어 있다. 연산 표에는
// Modular 타깃에서만 담는다(Monolithic은 형식마다 표가 하나다).
TEST(UndoRebind_NativeTypeNames) {
    CHECK(!detail::NativeTypeText<int32>().IsEmpty());
    CHECK(detail::NativeTypeText<Array<String>>() == detail::NativeTypeText<Array<String>>());
    CHECK(!(detail::NativeTypeText<Array<String>>() == detail::NativeTypeText<Array<Name>>()));
    CHECK(!(detail::NativeTypeText<int32>() == detail::NativeTypeText<uint32>()));
    CHECK(detail::NativeTypeText<HandleSwap>().IsEmpty());
    CHECK(detail::NativeTypeText<Array<HandleSwap>>().IsEmpty());
    CHECK(detail::ValueOpsOf<String>().typeName.IsEmpty() == (ROCKS_MONOLITHIC != 0));
}

// 모듈마다 다른 연산 표(키·함수·진입 함수의 주소가 다르다)를 쓰는 revision 사이에서도 C++ 형식이
// 같으면 값 상자를 다시 묶고 쓴다. 게시는 지금 모듈의 교환 함수를 쓴다.
TEST(UndoRebind_OtherModuleTablesRebind) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    REQUIRE((fixture.ReviseHolderFrom<0, true>()));
    const ObjectHandle old = fixture.Make<DefaultsHolder>();
    REQUIRE(!old.IsNull());
    {
        DefaultsHolder* object = fixture.Read(old);
        REQUIRE(object);
        object->count = 5;
        REQUIRE(object->label.TryAssign("kept"));
        REQUIRE(object->values.TryPushBack(3));
        REQUIRE(object->values.TryPushBack(4));
        object->mode = DefaultsMode::First;
        object->point.x = 9;
    }

    Allocator& objects = fixture.registry.ObjectAllocator();
    const Guid fields[] = {Fixture::Id("count"), Fixture::Id("label"), Fixture::Id("values"),
                           Fixture::Id("mode"), Fixture::Id("point")};
    DetachedValue rebound[] = {DetachedValue(objects), DetachedValue(objects),
                               DetachedValue(objects), DetachedValue(objects),
                               DetachedValue(objects)};
    DetachedValue direct[] = {DetachedValue(objects), DetachedValue(objects),
                              DetachedValue(objects), DetachedValue(objects),
                              DetachedValue(objects)};
    for (usize index = 0; index < 5; ++index) {
        REQUIRE(
            CaptureUndoValue(fixture.registry, fixture.access, old, fields[index], rebound[index]));
        REQUIRE(
            CaptureUndoValue(fixture.registry, fixture.access, old, fields[index], direct[index]));
    }

    REQUIRE((fixture.ReviseHolderFrom<1, true>()));
    const ObjectHandle first = fixture.Make<DefaultsHolder>();
    const ObjectHandle second = fixture.Make<DefaultsHolder>();
    REQUIRE(!first.IsNull() && !second.IsNull());

    TypeLease current;
    for (usize index = 0; index < 5; ++index) {
        const FieldSchema* field = fixture.CurrentField(first, fields[index], current);
        REQUIRE(field);
        CHECK(rebound[index].Field() != field);
        const uint32 retiredBefore = fixture.types.Stats().retiredLeases;
        REQUIRE(RebindUndoValue(fixture.registry, fixture.access, first, rebound[index]));
        CHECK(rebound[index].Field() == field);
        CHECK(fixture.types.Stats().retiredLeases + 1 == retiredBefore);
    }

    // 다시 묶은 상자와 묶지 않은 상자(재생성이 쓰는 길) 둘 다 새 객체에 쓴다.
    const auto write = [&](ObjectHandle object, DetachedValue(&boxes)[5]) noexcept {
        DetachedValue* const values[] = {&boxes[0], &boxes[1], &boxes[2], &boxes[3], &boxes[4]};
        return AssignDetachedValues(fixture.registry, fixture.access,
                                    UndoTarget{object, fields, values, {}, {}});
    };
    const int32 oldSwaps = foreign_module_test::swapCount<0>;
    const int32 newSwaps = foreign_module_test::swapCount<1>;
    REQUIRE(write(first, rebound));
    REQUIRE(write(second, direct));
    CHECK(foreign_module_test::swapCount<0> == oldSwaps);
    CHECK(foreign_module_test::swapCount<1> == newSwaps + 10);
    for (const ObjectHandle object : {first, second}) {
        const DefaultsHolder* written = fixture.Read(object);
        REQUIRE(written);
        CHECK(written->count == 5);
        CHECK(written->label.View() == StringView("kept"));
        REQUIRE(written->values.Size() == 2);
        CHECK(written->values[0] == 3);
        CHECK(written->values[1] == 4);
        CHECK(written->mode == DefaultsMode::First);
        CHECK(written->point.x == 9);
    }

    // 상자에는 쓰기 전 값이 담겼다 — 옛 revision 객체에도 되쓸 수 있다.
    REQUIRE(write(old, direct));
    const DefaultsHolder* back = fixture.Read(old);
    REQUIRE(back);
    CHECK(back->count == 42);
    CHECK(back->label.IsEmpty());
    CHECK(back->values.IsEmpty());
    CHECK(back->mode == DefaultsMode::Second);
    CHECK(back->point.x == 3);
}

// 이름이 없는 표는 키가 다르면 다른 형식이다: 다시 묶기와 쓰기 모두 TypeMismatch이고 상자와 객체는
// 그대로다.
TEST(UndoRebind_UnnamedModuleTablesMismatch) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    REQUIRE((fixture.ReviseHolderFrom<0, true>()));
    const ObjectHandle old = fixture.Make<DefaultsHolder>();
    REQUIRE(!old.IsNull());
    Allocator& objects = fixture.registry.ObjectAllocator();
    REQUIRE((fixture.ReviseHolderFrom<1, false>()));
    const ObjectHandle fresh = fixture.Make<DefaultsHolder>();
    REQUIRE(!fresh.IsNull());
    {
        DefaultsHolder* object = fixture.Read(old);
        REQUIRE(object);
        object->count = 5;
        REQUIRE(object->label.TryAssign("kept"));
    }

    for (const Guid field : {Fixture::Id("count"), Fixture::Id("label")}) {
        DetachedValue box(objects);
        REQUIRE(CaptureUndoValue(fixture.registry, fixture.access, old, field, box));
        const FieldSchema* before = box.Field();
        CHECK(ErrorOf(RebindUndoValue(fixture.registry, fixture.access, fresh, box)) ==
              ErrorCode::TypeMismatch);
        const Guid fields[] = {field};
        DetachedValue* const values[] = {&box};
        CHECK(ErrorOf(AssignDetachedValues(fixture.registry, fixture.access,
                                           UndoTarget{fresh, fields, values, {}, {}})) ==
              ErrorCode::TypeMismatch);
        CHECK(box.Field() == before);
        CHECK(!box.IsEmpty());
    }

    const DefaultsHolder* untouched = fixture.Read(fresh);
    REQUIRE(untouched);
    CHECK(untouched->count == 42);
    CHECK(untouched->label.IsEmpty());
}

// 이름이 같아도 enum·struct 레코드가 새 revision이면 묶지 않는다(배치가 다를 수 있다).
TEST(UndoRebind_OtherModuleRevisedValueTypeIsMismatch) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    REQUIRE((fixture.ReviseHolderFrom<0, true>()));
    const ObjectHandle old = fixture.Make<DefaultsHolder>();
    REQUIRE(!old.IsNull());
    Allocator& objects = fixture.registry.ObjectAllocator();
    DetachedValue count(objects);
    REQUIRE(CaptureUndoValue(fixture.registry, fixture.access, old, Fixture::Id("count"), count));
    DetachedValue mode(objects);
    REQUIRE(CaptureUndoValue(fixture.registry, fixture.access, old, Fixture::Id("mode"), mode));
    DetachedValue point(objects);
    REQUIRE(CaptureUndoValue(fixture.registry, fixture.access, old, Fixture::Id("point"), point));

    REQUIRE(fixture.ReviseValueTypes());
    REQUIRE((fixture.ReviseHolderFrom<1, true>()));
    const ObjectHandle fresh = fixture.Make<DefaultsHolder>();
    REQUIRE(!fresh.IsNull());
    CHECK(RebindUndoValue(fixture.registry, fixture.access, fresh, count));
    for (DetachedValue* box : {&mode, &point}) {
        const FieldSchema* before = box->Field();
        CHECK(ErrorOf(RebindUndoValue(fixture.registry, fixture.access, fresh, *box)) ==
              ErrorCode::TypeMismatch);
        CHECK(box->Field() == before);
    }
}

} // namespace undo_rebind_tests_file

#endif
