#include <ReflectionTestFixtures/NotifyFixture.generated.h>
#include <ReflectionTestFixtures/ValidateFixture.generated.h>
#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/EditObjects.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>

// 편집기가 정하는 거부(EditGuard) 시험이다(Docs/Design/ChangeNotification.ko.md CN-D19,
// Docs/Design/ Prefab/38-Pf10Stages.ko.md 16.45.16절): canEdit hook이 없는 타입도 막고, 모든
// 진입점이 같은 거부를 내며, 전파와 undo에는 묻지 않는다.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;
using reflection_fixture::NotifyCached;
using reflection_fixture::NotifyStyle;
using reflection_fixture::NotifyWidget;
using reflection_fixture::ValidRange;

namespace edit_guard_tests_file {

namespace {

// closed 하나만 막고 물은 수를 센다.
class OneObjectGuard final : public EditGuard {
public:
    bool AllowsEdit(ObjectHandle object, const EditQuery& query) const noexcept override {
        ++asked;
        lastOrigin = query.origin;
        lastField = query.memberField;
        return object != closed;
    }

    ObjectHandle closed{};
    mutable uint32 asked = 0;
    mutable EditOrigin lastOrigin = EditOrigin::Undo;
    mutable Guid lastField{};
};

struct CountWrite {
    ObjectRegistry& registry;
    const ObjectAccessContext& access;
    PropertyPath path;
    FieldValue value;
};

EditWrite WriteCount(void* user, ObjectHandle object, uint32) noexcept {
    auto& write = *static_cast<CountWrite*>(user);
    auto written = PathWrite(write.registry, write.access, object, write.path, write.value);
    return written ? EditWrite{EditWriteState::Written, true, ErrorCode::None}
                   : EditWrite{EditWriteState::NotWritten, false, written.Error()};
}

} // namespace

TEST(EditGuard_RefusesEveryEntryPoint) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    REQUIRE(GeneratedType<ValidRange>::Register(types));
    REQUIRE(GeneratedType<NotifyStyle>::Register(types));
    REQUIRE(GeneratedType<NotifyCached>::Register(types));
    REQUIRE(GeneratedType<NotifyWidget>::Register(types));
    ObjectRegistry registry(allocator, types, {0x47554152, 1});
    const ObjectAccessContext access = registry.OwnerAccess();
    EditObservers observers(allocator);
    registry.SetEditObservers(&observers);
    PropertyPathBuffer path;
    {
        auto lease = types.Acquire(TypeIdOf<NotifyWidget>());
        REQUIRE(lease);
        CHECK(!lease.Value().Ops().editHooks.canEdit);
        REQUIRE(ParsePropertyPath(lease.Value(), StringView("count"), path));
    }

    {
        auto open = registry.NewObject<NotifyWidget>(access, TypeIdOf<NotifyWidget>(), {}, {});
        auto closed = registry.NewObject<NotifyWidget>(access, TypeIdOf<NotifyWidget>(), {}, {});
        REQUIRE(open && closed);
        const ObjectHandle objects[] = {open.Value().Handle(), closed.Value().Handle()};
        const auto countOf = [&](ObjectHandle object) noexcept {
            FieldValue value(allocator);
            return PathRead(registry, access, object, path.View(), value) ? value.signedInteger
                                                                          : int64{-1};
        };
        OneObjectGuard guard;
        guard.closed = objects[1];
        observers.SetGuard(&guard);
        CHECK(observers.Guard() == &guard);

        const EditItem items[] = {{path.View(), EditChangeKind::Committed}};
        CountWrite write{registry, access, path.View(), FieldValue(allocator)};
        write.value.kind = ValueKind::Int32;
        write.value.signedInteger = 7;
        for (const EditOrigin origin : {EditOrigin::User, EditOrigin::Tool}) {
            auto edited =
                EditObjects(registry, access, {objects, items, origin}, &WriteCount, &write);
            CHECK(!edited && edited.Error() == ErrorCode::Unsupported);
            CHECK(guard.lastOrigin == origin && guard.lastField == path.View().steps[0].fieldId);
            auto field = EditField(registry, access, objects, path.View(), write.value,
                                   EditChangeKind::Committed, origin);
            CHECK(!field && field.Error() == ErrorCode::Unsupported);
            auto begun = InteractiveEdit::Begin(registry, access, {objects, items, origin});
            CHECK(!begun && begun.Error() == ErrorCode::Unsupported);
            auto refused = CanEditTargets(registry, access, objects, path.View(), origin);
            REQUIRE(refused);
            CHECK(refused.Value() == 1);
        }

        // 하나라도 막히면 아무것도 쓰지 않는다.
        CHECK(countOf(objects[0]) == 0 && countOf(objects[1]) == 0);

        // 막지 않는 객체만 있으면 그대로 된다.
        REQUIRE(EditObjects(registry, access,
                            {Span<const ObjectHandle>(objects, 1), items, EditOrigin::User},
                            &WriteCount, &write));
        CHECK(countOf(objects[0]) == 7);

        // 전파와 undo에는 묻지 않는다.
        const uint32 asked = guard.asked;
        REQUIRE(EditObjects(registry, access, {objects, items, EditOrigin::Propagation},
                            &WriteCount, &write));
        auto undone = CanEditTargets(registry, access, objects, path.View(), EditOrigin::Undo);
        REQUIRE(undone);
        CHECK(undone.Value() == NoTargetIndex && guard.asked == asked);
        CHECK(countOf(objects[1]) == 7);

        observers.SetGuard(nullptr);
        write.value.signedInteger = 8;
        REQUIRE(
            EditObjects(registry, access, {objects, items, EditOrigin::User}, &WriteCount, &write));
        CHECK(countOf(objects[1]) == 8);
    }

    registry.SetEditObservers(nullptr);
    CHECK(registry.Shutdown(access));
}

} // namespace edit_guard_tests_file

#endif
