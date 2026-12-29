#include "ForeignModuleOps.h"

#include <ReflectionTestFixtures/MapFixture.generated.h>
#include <ReflectionTestFixtures/NotifyFixture.generated.h>
#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/EditObjects.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>

// enum을 담은 컨테이너의 undo 기록을 다른 모듈의 표를 쓰는 revision에 다시 묶고 쓰는 시험이다
// (Docs/Design/ChangeNotification.ko.md CN-D32 "모듈 사이의 같은 형식"). 컨테이너 형식의 키는
// 모듈마다 달라 이름으로 견주므로, 키 enum·값 enum의 등록이 바뀌었는지는 따로 봐야 한다: 그대로면
// 묶고 쓰고, 새 revision이면 다시 묶기와 쓰기가 TypeMismatch다.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;
using namespace rocks::reflection_fixture;

namespace undo_rebind_enum_tests_file {

namespace {

template <class T>
ErrorCode ErrorOf(const Result<T>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
}

template <class T>
Guid Id(const char* name) noexcept {
    for (const FieldSchema& field : GeneratedType<T>::Schema().fields) {
        if (StringView(field.name.Data(), field.name.Size()) == StringView(name)) {
            return field.id;
        }
    }

    return Guid{};
}

// enum E의 등록과 그것을 쓰는 클래스 Owner의 등록을 token으로 쥔다(소멸: 객체 → Registry → 등록).
template <class Owner, class E>
struct Fixture {
    explicit Fixture(SystemAllocator& allocator_) noexcept
        : moduleFields{Array<RuntimeFieldOps>(allocator_), Array<RuntimeFieldOps>(allocator_)},
          types(allocator_), registry(allocator_, types, {0x52424545, 1}),
          access(registry.OwnerAccess()), roots(allocator_) {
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

    // owner의 Borrow를 쥔 채 edit(object)를 부른다.
    template <class F>
    ErrorCode Edit(ObjectHandle owner, F&& edit) noexcept {
        auto borrowed = registry.Resolve<Owner>(access, owner);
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

    // E의 새 revision을 등록한다(TypeId·값은 그대로, 레코드는 새것).
    bool ReviseEnum() noexcept {
        RuntimeEnumOps ops;
        ops.nativeType = NativeTypeKey<E>();
        auto next = types.RegisterRevision(enumeration, GeneratedType<E>::Schema(), ops);
        if (!next) {
            return false;
        }

        enumeration = next.Value();
        return true;
    }

    // Owner의 새 revision을 등록한다. field의 경로 thunk는 path다. Module마다 한 번만 부른다.
    bool ReviseOwner(usize module, Guid field, FieldPathFunction path) noexcept {
        RuntimeTypeOps ops = GeneratedType<Owner>::Ops();
        Array<RuntimeFieldOps>& fields = moduleFields[module];
        if (!fields.TryAppend(ops.fields)) {
            return false;
        }

        bool found = false;
        for (RuntimeFieldOps& each : fields) {
            if (each.fieldId == field) {
                each.path = path;
                found = true;
            }
        }

        ops.fields = fields.View();
        auto next = types.RegisterRevision(owner, GeneratedType<Owner>::Schema(), Move(ops));
        if (!next || !found) {
            return false;
        }

        owner = next.Value();
        return true;
    }

    // Module별 revision의 필드 함수표다(등록부보다 오래 산다 — 먼저 선언).
    static constexpr usize ModuleCount = 2;
    Array<RuntimeFieldOps> moduleFields[ModuleCount];
    TypeRegistry types;
    ObjectRegistry registry;
    ObjectAccessContext access;
    Array<RootRef<Object>> roots;
    TypeRegistrationToken enumeration{};
    TypeRegistrationToken owner{};
};

using MapFixture = Fixture<MapHolder, MapColor>;

bool StartMaps(MapFixture& fixture) noexcept {
    TypeRegistry& types = fixture.types;
    auto color = GeneratedType<MapColor>::Register(types);
    if (!color || !GeneratedType<MapKeyBase>::Register(types) ||
        !GeneratedType<MapKeyDerived>::Register(types) ||
        !GeneratedType<MapPoint>::Register(types) ||
        !GeneratedType<MapVersioned>::Register(types) || !GeneratedType<MapLink>::Register(types) ||
        !GeneratedType<MapBag>::Register(types) || !GeneratedType<MapTagBag>::Register(types) ||
        !GeneratedType<MapPerPlatform>::Register(types)) {
        return false;
    }

    auto holder = GeneratedType<MapHolder>::Register(types);
    if (!holder) {
        return false;
    }

    fixture.enumeration = color.Value();
    fixture.owner = holder.Value();
    return true;
}

// Map 필드 Member(name)의 기록을 잡고, reviseEnum이면 enum을, 늘 클래스를 다른 모듈의 표로 새로
// 등록한 뒤 다시 묶기와 묶지 않은 쓰기를 해 본다. fill은 항목 하나를 넣고 filled는 그 항목이 있는지
// 본다.
template <ValueKind Target, auto Member, class Fill, class Filled>
void CheckMapField(const char* name, bool reviseEnum, Fill&& fill, Filled&& filled) noexcept {
    using foreign_module_test::ValuePath;
    SystemAllocator allocator;
    MapFixture fixture(allocator);
    REQUIRE(StartMaps(fixture));
    const Guid fields[] = {Id<MapHolder>(name)};
    REQUIRE(fixture.ReviseOwner(0, fields[0], &ValuePath<MapHolder, Target, Member, 0, true>));
    const ObjectHandle old = fixture.Make<MapHolder>();
    REQUIRE(!old.IsNull());
    REQUIRE(fixture.Edit(old, fill) == ErrorCode::None);

    Allocator& objects = fixture.registry.ObjectAllocator();
    DetachedValue rebound(objects);
    DetachedValue direct(objects);
    REQUIRE(CaptureUndoValue(fixture.registry, fixture.access, old, fields[0], rebound));
    REQUIRE(CaptureUndoValue(fixture.registry, fixture.access, old, fields[0], direct));

    REQUIRE(!reviseEnum || fixture.ReviseEnum());
    REQUIRE(fixture.ReviseOwner(1, fields[0], &ValuePath<MapHolder, Target, Member, 1, true>));
    const ObjectHandle fresh = fixture.Make<MapHolder>();
    REQUIRE(!fresh.IsNull());
    const ErrorCode expected = reviseEnum ? ErrorCode::TypeMismatch : ErrorCode::None;
    CHECK(ErrorOf(RebindUndoValue(fixture.registry, fixture.access, fresh, rebound)) == expected);
    DetachedValue* const values[] = {&direct};
    CHECK(ErrorOf(AssignDetachedValues(fixture.registry, fixture.access,
                                       UndoTarget{fresh, fields, values, {}, {}})) == expected);
    CHECK(fixture.Edit(fresh, [&](MapHolder& value) noexcept {
        CHECK(filled(value) == !reviseEnum);
        return Result<void>::Success();
    }) == ErrorCode::None);
}

} // namespace

// 키가 enum인 Map과 값이 enum인 Map의 값 상자다.
TEST(UndoRebindEnum_MapValueRecords) {
    for (const bool reviseEnum : {false, true}) {
        CheckMapField<ValueKind::Utf8String, &MapHolder::colorNames>(
            "colorNames", reviseEnum,
            [](MapHolder& value) noexcept {
                String text(value.colorNames.GetAllocator());
                if (auto assigned = text.TryAssign("green"); !assigned) {
                    return assigned;
                }

                auto added = value.colorNames.Insert(MapColor::Green, Move(text));
                return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
            },
            [](const MapHolder& value) noexcept {
                const String* found = value.colorNames.Find(MapColor::Green);
                return found != nullptr && found->View() == StringView("green");
            });
        CheckMapField<ValueKind::Enum, &MapHolder::guidColors>(
            "guidColors", reviseEnum,
            [](MapHolder& value) noexcept {
                auto added = value.guidColors.Insert(Guid{1, 2}, MapColor::Blue);
                return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
            },
            [](const MapHolder& value) noexcept {
                const MapColor* found = value.guidColors.Find(Guid{1, 2});
                return found != nullptr && *found == MapColor::Blue;
            });
    }
}

// 키가 enum인 참조 Map의 기록이다. 거부된 기록은 옛 객체에 여전히 쓸 수 있다.
TEST(UndoRebindEnum_ReferenceMapRecords) {
    using foreign_module_test::ReferencePath;
    for (const bool reviseEnum : {false, true}) {
        SystemAllocator allocator;
        Fixture<NotifyHolder, NotifyKind> fixture(allocator);
        TypeRegistry& types = fixture.types;
        auto kind = GeneratedType<NotifyKind>::Register(types);
        REQUIRE(kind);
        REQUIRE(GeneratedType<NotifyModel>::Register(types));
        REQUIRE(GeneratedType<NotifyPoint>::Register(types));
        REQUIRE(GeneratedType<NotifySlot>::Register(types));
        auto holder = GeneratedType<NotifyHolder>::Register(types);
        REQUIRE(holder);
        fixture.enumeration = kind.Value();
        fixture.owner = holder.Value();

        const Guid fields[] = {Id<NotifyHolder>("byKind")};
        REQUIRE(fixture.ReviseOwner(0, fields[0],
                                    &ReferencePath<NotifyHolder, &NotifyHolder::byKind, 0, true>));
        const ObjectHandle old = fixture.Make<NotifyHolder>();
        const ObjectHandle model = fixture.Make<NotifyModel>();
        REQUIRE(!old.IsNull() && !model.IsNull());
        REQUIRE(fixture.Edit(old, [&](NotifyHolder& value) noexcept {
            return fixture.registry.SetMapReference(fixture.access, old, value.byKind,
                                                    NotifyKind::Second, model);
        }) == ErrorCode::None);

        Allocator& objects = fixture.registry.ObjectAllocator();
        UndoReferenceValue rebound(objects);
        UndoReferenceValue direct(objects);
        REQUIRE(CaptureUndoReferences(fixture.registry, fixture.access, old, fields[0], rebound));
        REQUIRE(CaptureUndoReferences(fixture.registry, fixture.access, old, fields[0], direct));

        REQUIRE((!reviseEnum || fixture.ReviseEnum()));
        REQUIRE(fixture.ReviseOwner(1, fields[0],
                                    &ReferencePath<NotifyHolder, &NotifyHolder::byKind, 1, true>));
        const ObjectHandle fresh = fixture.Make<NotifyHolder>();
        REQUIRE(!fresh.IsNull());
        const ErrorCode expected = reviseEnum ? ErrorCode::TypeMismatch : ErrorCode::None;
        CHECK(ErrorOf(RebindUndoReferences(fixture.registry, fixture.access, fresh, rebound)) ==
              expected);
        UndoReferenceValue* const references[] = {&direct};
        CHECK(ErrorOf(AssignDetachedValues(fixture.registry, fixture.access,
                                           UndoTarget{fresh, {}, {}, fields, references})) ==
              expected);
        CHECK(fixture.Edit(fresh, [&](NotifyHolder& value) noexcept {
            const ObjectHandle* found = value.byKind.Find(NotifyKind::Second);
            CHECK((found != nullptr && *found == model) == !reviseEnum);
            return Result<void>::Success();
        }) == ErrorCode::None);

        CHECK(AssignDetachedValues(fixture.registry, fixture.access,
                                   UndoTarget{old, {}, {}, fields, references}));
    }
}

} // namespace undo_rebind_enum_tests_file

#endif
