#include "ForeignModuleOps.h"

#include <ReflectionTestFixtures/AssignFixture.generated.h>
#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/DetachedPath.h>
#include <Object/EditObjects.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <Object/StructRefArray.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>

// 다른 모듈의 연산 표를 쓰는 revision에 undo 참조 기록을 다시 묶고 쓰는 시험이다(Docs/Design/
// ChangeNotification.ko.md CN-D32 "모듈 사이의 같은 형식" — 값 상자는 UndoRebindTests.cpp): 참조
// 배열·참조 Map의 준비 표와 struct 원소 배열의 원소 표가 모듈마다 달라도 C++ 형식이 같으면 되고,
// 형식 이름이 없으면 TypeMismatch다. 다시 묶은 기록은 지금 모듈의 표를 쥔다. struct 배열 값은
// struct 등록이 바뀌면 이름이 같아도 거부한다.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;
using reflection_fixture::AssignAtom;
using reflection_fixture::AssignBundle;
using reflection_fixture::AssignHolder;
using reflection_fixture::AssignInner;
using reflection_fixture::AssignKindBase;
using reflection_fixture::AssignMixed;
using reflection_fixture::AssignPoint;
using reflection_fixture::AssignTarget;

namespace undo_rebind_module_tests_file {

namespace {

template <class T>
ErrorCode ErrorOf(const Result<T>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
}

Guid Id(const char* name) noexcept {
    for (const FieldSchema& field : GeneratedType<AssignHolder>::Schema().fields) {
        if (StringView(field.name.Data(), field.name.Size()) == StringView(name)) {
            return field.id;
        }
    }

    return Guid{};
}

// 다른 모듈의 원소 표(UseForeignElements)로 원소를 없앤 수다.
int32 foreignDestroyed = 0;

ObjectHandle KeepHandle(void*, ObjectHandle handle) noexcept {
    return handle;
}

// 타입을 하나씩 등록해 token을 쥐고, 만든 객체의 root를 쥔다(소멸: 객체 → Registry → 등록).
struct Fixture {
    explicit Fixture(SystemAllocator& allocator_) noexcept
        : moduleFields{Array<RuntimeFieldOps>(allocator_), Array<RuntimeFieldOps>(allocator_)},
          types(allocator_), registry(allocator_, types, {0x5242464D, 1}),
          access(registry.OwnerAccess()), roots(allocator_) {
    }

    bool Start() noexcept {
        auto pointToken = GeneratedType<AssignPoint>::Register(types);
        auto atomToken = GeneratedType<AssignAtom>::Register(types);
        auto innerToken = GeneratedType<AssignInner>::Register(types);
        auto kindToken = GeneratedType<AssignKindBase>::Register(types);
        auto targetToken = GeneratedType<AssignTarget>::Register(types);
        auto mixedToken = GeneratedType<AssignMixed>::Register(types);
        auto bundleToken = GeneratedType<AssignBundle>::Register(types);
        auto holderToken = GeneratedType<AssignHolder>::Register(types);
        if (!pointToken || !atomToken || !innerToken || !kindToken || !targetToken || !mixedToken ||
            !bundleToken || !holderToken) {
            return false;
        }

        point = pointToken.Value();
        holder = holderToken.Value();
        return true;
    }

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

    // owner의 Borrow를 쥔 채 edit(object)를 부른다(컨테이너 변경 계약).
    template <class F>
    ErrorCode Edit(ObjectHandle owner, F&& edit) noexcept {
        auto borrowed = registry.Resolve<AssignHolder>(access, owner);
        if (!borrowed) {
            return borrowed.Error();
        }

        auto resolved = borrowed.Value().Get();
        if (!resolved) {
            return resolved.Error();
        }

        const Result<void> edited = edit(*resolved.Value());
        return edited ? ErrorCode::None : edited.Error();
    }

    // AssignHolder의 새 revision을 등록한다. group·named의 준비 표와 points의 값 표는 Module이 만든
    // 것이다. Module마다 한 번만 부른다.
    template <int Module, bool Named>
    bool ReviseHolderFrom() noexcept {
        RuntimeTypeOps ops = GeneratedType<AssignHolder>::Ops();
        Array<RuntimeFieldOps>& fields = moduleFields[Module];
        if (!fields.TryAppend(ops.fields)) {
            return false;
        }

        using foreign_module_test::ReferencePath;
        using foreign_module_test::ValuePath;
        usize replaced = 0;
        for (RuntimeFieldOps& field : fields) {
            if (field.fieldId == Id("group")) {
                field.path = &ReferencePath<AssignHolder, &AssignHolder::group, Module, Named>;
                ++replaced;
            } else if (field.fieldId == Id("named")) {
                field.path = &ReferencePath<AssignHolder, &AssignHolder::named, Module, Named>;
                ++replaced;
            } else if (field.fieldId == Id("points")) {
                field.path = &ValuePath<AssignHolder, ValueKind::Struct, &AssignHolder::points,
                                        Module, Named>;
                ++replaced;
            }
        }

        ops.fields = fields.View();
        auto next =
            types.RegisterRevision(holder, GeneratedType<AssignHolder>::Schema(), Move(ops));
        if (!next || replaced != 3) {
            return false;
        }

        holder = next.Value();
        return true;
    }

    // object의 items가 다른 모듈의 생성자가 넣은 원소 표를 가리키게 한다(내용은 같고 주소가
    // 다르다).
    ErrorCode UseForeignElements(ObjectHandle object) noexcept {
        static const detail::StructElementOps foreign = [] {
            detail::StructElementOps made = detail::StructElementOpsOf<AssignMixed>::Value;
            made.destroy = [](void* memory) noexcept {
                ++foreignDestroyed;
                detail::StructElementOpsOf<AssignMixed>::Value.destroy(memory);
            };
            return made;
        }();
        return Edit(object, [](AssignHolder& value) noexcept {
            detail::StructRefArrayAccess::Storage(value.items).element = &foreign;
            return Result<void>::Success();
        });
    }

    // Module별 revision의 필드 함수표다(등록부보다 오래 산다 — 먼저 선언).
    static constexpr usize ModuleCount = 2;
    Array<RuntimeFieldOps> moduleFields[ModuleCount];
    TypeRegistry types;
    ObjectRegistry registry;
    ObjectAccessContext access;
    Array<RootRef<Object>> roots;
    TypeRegistrationToken point{};
    TypeRegistrationToken holder{};
};

// 기록할 내용(group [a, b, a], named {left: a, right: b}, items 하나 — weight 7·link b)을 만든다.
ErrorCode Fill(Fixture& fixture, ObjectHandle owner, ObjectHandle a, ObjectHandle b) noexcept {
    return fixture.Edit(owner, [&](AssignHolder& object) noexcept -> Result<void> {
        ObjectRegistry& registry = fixture.registry;
        const ObjectAccessContext& access = fixture.access;
        for (const ObjectHandle target : {a, b, a}) {
            if (auto added = registry.AddReference(access, owner, object.group, target); !added) {
                return added;
            }
        }

        if (auto set = registry.SetMapReference(access, owner, object.named, StringView("left"), a);
            !set) {
            return set;
        }

        if (auto set =
                registry.SetMapReference(access, owner, object.named, StringView("right"), b);
            !set) {
            return set;
        }

        auto index = registry.AddElement(access, owner, object.items);
        if (!index) {
            return Result<void>::Failure(index.Error());
        }

        object.items[index.Value()].weight = 7;
        return registry.SetElementReference(access, owner, object.items, index.Value(),
                                            object.items[index.Value()].link, b);
    });
}

bool IsFilled(const AssignHolder& object, ObjectHandle a, ObjectHandle b) noexcept {
    const ObjectHandle* left = object.named.Find(StringView("left"));
    const ObjectHandle* right = object.named.Find(StringView("right"));
    return object.group.Size() == 3 && object.group[0] == a && object.group[1] == b &&
           object.group[2] == a && object.named.Count() == 2 && left && *left == a && right &&
           *right == b && object.items.Size() == 1 && object.items[0].weight == 7 &&
           object.items[0].link.Handle() == b;
}

bool IsBare(const AssignHolder& object) noexcept {
    return object.group.IsEmpty() && object.named.Count() == 0 && object.items.IsEmpty();
}

} // namespace

// 모듈마다 다른 준비 표·원소 표: 참조 배열·참조 Map·struct 원소 배열의 기록을 새 revision 객체에
// 다시 묶어 쓰고, 묶지 않은 기록(재생성이 쓰는 길)도 쓴다. 기록은 쓰기 전 내용을 돌려받아 옛 객체에
// 다시 쓸 수 있다.
TEST(UndoRebindModule_ReferenceRecordsRebind) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    REQUIRE((fixture.ReviseHolderFrom<0, true>()));
    const ObjectHandle old = fixture.Make<AssignHolder>();
    const ObjectHandle a = fixture.Make<AssignTarget>();
    const ObjectHandle b = fixture.Make<AssignTarget>();
    REQUIRE(!old.IsNull() && !a.IsNull() && !b.IsNull());
    REQUIRE(Fill(fixture, old, a, b) == ErrorCode::None);

    Allocator& objects = fixture.registry.ObjectAllocator();
    const Guid fields[] = {Id("group"), Id("named"), Id("items")};
    UndoReferenceValue rebound[] = {UndoReferenceValue(objects), UndoReferenceValue(objects),
                                    UndoReferenceValue(objects)};
    UndoReferenceValue direct[] = {UndoReferenceValue(objects), UndoReferenceValue(objects),
                                   UndoReferenceValue(objects)};
    for (usize index = 0; index < 3; ++index) {
        REQUIRE(CaptureUndoReferences(fixture.registry, fixture.access, old, fields[index],
                                      rebound[index]));
        REQUIRE(CaptureUndoReferences(fixture.registry, fixture.access, old, fields[index],
                                      direct[index]));
    }

    REQUIRE((fixture.ReviseHolderFrom<1, true>()));
    const ObjectHandle first = fixture.Make<AssignHolder>();
    const ObjectHandle second = fixture.Make<AssignHolder>();
    REQUIRE(!first.IsNull() && !second.IsNull());
    REQUIRE(fixture.UseForeignElements(first) == ErrorCode::None);
    REQUIRE(fixture.UseForeignElements(second) == ErrorCode::None);

    for (UndoReferenceValue& record : rebound) {
        const uint32 retiredBefore = fixture.types.Stats().retiredLeases;
        REQUIRE(RebindUndoReferences(fixture.registry, fixture.access, first, record));
        CHECK(fixture.types.Stats().retiredLeases < retiredBefore);
    }

    const auto write = [&](ObjectHandle object, UndoReferenceValue(&records)[3]) noexcept {
        UndoReferenceValue* const references[] = {&records[0], &records[1], &records[2]};
        return AssignDetachedValues(fixture.registry, fixture.access,
                                    UndoTarget{object, {}, {}, fields, references});
    };
    REQUIRE(write(first, rebound));
    REQUIRE(write(second, direct));
    for (const ObjectHandle object : {first, second}) {
        CHECK(fixture.Edit(object, [&](AssignHolder& value) noexcept {
            CHECK(IsFilled(value, a, b));
            return Result<void>::Success();
        }) == ErrorCode::None);
    }

    REQUIRE(write(old, direct));
    CHECK(fixture.Edit(old, [](AssignHolder& value) noexcept {
        CHECK(IsBare(value));
        return Result<void>::Success();
    }) == ErrorCode::None);
}

// 다시 묶은 기록은 지금 모듈의 표를 쥔다: 참조 Map 기록의 handle 교체와 struct 원소 기록의 버리기가
// 새 표의 함수를 부른다(옛 모듈이 내려가도 기록을 다룰 수 있다).
TEST(UndoRebindModule_ReboundRecordsUseCurrentTables) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    REQUIRE((fixture.ReviseHolderFrom<0, true>()));
    const ObjectHandle old = fixture.Make<AssignHolder>();
    const ObjectHandle a = fixture.Make<AssignTarget>();
    const ObjectHandle b = fixture.Make<AssignTarget>();
    REQUIRE(!old.IsNull() && !a.IsNull() && !b.IsNull());
    REQUIRE(Fill(fixture, old, a, b) == ErrorCode::None);

    Allocator& objects = fixture.registry.ObjectAllocator();
    UndoReferenceValue named(objects);
    UndoReferenceValue items(objects);
    REQUIRE(CaptureUndoReferences(fixture.registry, fixture.access, old, Id("named"), named));
    REQUIRE(CaptureUndoReferences(fixture.registry, fixture.access, old, Id("items"), items));

    REQUIRE((fixture.ReviseHolderFrom<1, true>()));
    const ObjectHandle fresh = fixture.Make<AssignHolder>();
    REQUIRE(!fresh.IsNull());
    REQUIRE(fixture.UseForeignElements(fresh) == ErrorCode::None);
    const int32 oldCalls = foreign_module_test::replaceCount<0>;
    const int32 newCalls = foreign_module_test::replaceCount<1>;
    CHECK(named.ReplaceTargets(&KeepHandle, nullptr) == 0);
    CHECK(foreign_module_test::replaceCount<0> == oldCalls + 1);

    REQUIRE(RebindUndoReferences(fixture.registry, fixture.access, fresh, named));
    REQUIRE(RebindUndoReferences(fixture.registry, fixture.access, fresh, items));
    CHECK(named.ReplaceTargets(&KeepHandle, nullptr) == 0);
    CHECK(foreign_module_test::replaceCount<0> == oldCalls + 1);
    CHECK(foreign_module_test::replaceCount<1> == newCalls + 1);
    const int32 destroyed = foreignDestroyed;
    items.Reset();
    CHECK(foreignDestroyed == destroyed + 1);
}

// 이름이 없는 준비 표는 주소가 다르면 다른 형식이다: 다시 묶기와 쓰기 모두 TypeMismatch이고 객체는
// 그대로이며 기록은 옛 객체에 여전히 쓸 수 있다.
TEST(UndoRebindModule_UnnamedReferenceRecordsMismatch) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    REQUIRE((fixture.ReviseHolderFrom<0, true>()));
    const ObjectHandle old = fixture.Make<AssignHolder>();
    const ObjectHandle a = fixture.Make<AssignTarget>();
    const ObjectHandle b = fixture.Make<AssignTarget>();
    REQUIRE(!old.IsNull() && !a.IsNull() && !b.IsNull());
    REQUIRE(Fill(fixture, old, a, b) == ErrorCode::None);

    Allocator& objects = fixture.registry.ObjectAllocator();
    const Guid fields[] = {Id("group"), Id("named")};
    UndoReferenceValue records[] = {UndoReferenceValue(objects), UndoReferenceValue(objects)};
    for (usize index = 0; index < 2; ++index) {
        REQUIRE(CaptureUndoReferences(fixture.registry, fixture.access, old, fields[index],
                                      records[index]));
    }

    REQUIRE((fixture.ReviseHolderFrom<1, false>()));
    const ObjectHandle fresh = fixture.Make<AssignHolder>();
    REQUIRE(!fresh.IsNull());
    for (usize index = 0; index < 2; ++index) {
        CHECK(ErrorOf(RebindUndoReferences(fixture.registry, fixture.access, fresh,
                                           records[index])) == ErrorCode::TypeMismatch);
        const Guid field[] = {fields[index]};
        UndoReferenceValue* const reference[] = {&records[index]};
        CHECK(ErrorOf(AssignDetachedValues(fixture.registry, fixture.access,
                                           UndoTarget{fresh, {}, {}, field, reference})) ==
              ErrorCode::TypeMismatch);
        CHECK(records[index].FieldId() == fields[index]);
        CHECK(AssignDetachedValues(fixture.registry, fixture.access,
                                   UndoTarget{old, {}, {}, field, reference}));
    }

    CHECK(fixture.Edit(fresh, [](AssignHolder& value) noexcept {
        CHECK(IsBare(value));
        return Result<void>::Success();
    }) == ErrorCode::None);
    CHECK(fixture.Edit(old, [&](AssignHolder& value) noexcept {
        CHECK(IsFilled(value, a, b));
        return Result<void>::Success();
    }) == ErrorCode::None);
}

// struct 배열 값(키가 모듈마다 다른 형식): struct 등록이 그대로면 묶고 쓰고, 새 revision이면 이름이
// 같아도 다시 묶기와 쓰기가 TypeMismatch다.
TEST(UndoRebindModule_StructArrayValues) {
    for (const bool revised : {false, true}) {
        SystemAllocator allocator;
        Fixture fixture(allocator);
        REQUIRE(fixture.Start());
        REQUIRE((fixture.ReviseHolderFrom<0, true>()));
        const ObjectHandle old = fixture.Make<AssignHolder>();
        REQUIRE(!old.IsNull());
        REQUIRE(fixture.Edit(old, [](AssignHolder& value) noexcept {
            return value.points.TryPushBack(AssignPoint{3, 4});
        }) == ErrorCode::None);

        Allocator& objects = fixture.registry.ObjectAllocator();
        const Guid fields[] = {Id("points")};
        DetachedValue direct(objects);
        REQUIRE(CaptureUndoValue(fixture.registry, fixture.access, old, fields[0], direct));
        DetachedValue rebound(objects);
        REQUIRE(CaptureUndoValue(fixture.registry, fixture.access, old, fields[0], rebound));

        if (revised) {
            auto next =
                fixture.types.RegisterRevision(fixture.point, GeneratedType<AssignPoint>::Schema(),
                                               GeneratedType<AssignPoint>::Ops());
            REQUIRE(next);
            fixture.point = next.Value();
        }

        REQUIRE((fixture.ReviseHolderFrom<1, true>()));
        const ObjectHandle fresh = fixture.Make<AssignHolder>();
        REQUIRE(!fresh.IsNull());
        const ErrorCode expected = revised ? ErrorCode::TypeMismatch : ErrorCode::None;
        CHECK(ErrorOf(RebindUndoValue(fixture.registry, fixture.access, fresh, rebound)) ==
              expected);
        DetachedValue* const values[] = {&direct};
        CHECK(ErrorOf(AssignDetachedValues(fixture.registry, fixture.access,
                                           UndoTarget{fresh, fields, values, {}, {}})) == expected);
        CHECK(fixture.Edit(fresh, [revised](AssignHolder& value) noexcept {
            CHECK(value.points.Size() == (revised ? 0u : 1u));
            CHECK(revised ||
                  (value.points.Size() == 1 && value.points[0].x == 3 && value.points[0].y == 4));
            return Result<void>::Success();
        }) == ErrorCode::None);
    }
}

} // namespace undo_rebind_module_tests_file

#endif
