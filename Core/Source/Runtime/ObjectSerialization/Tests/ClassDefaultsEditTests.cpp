#include <ReflectionTestFixtures/EditFixture.generated.h>
#include <ReflectionTestFixtures/NotifyFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
#include <Base/Compiler.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/ModuleRegistration.h>
#include <Object/PropertyPath.h>
#include <ObjectSerialization/ClassDefaults.h>
#include <Platform/Fatal.h>
#include <TestSupport/Test.h>

// 클래스 기본값 되돌리기 편집 시험이다(Docs/Design/ChangeNotification.ko.md CN-D29 — CN3c): 다중
// 선택(기반·파생 — 타입마다 계획 한 번)에서 기본값과 다른 객체만 되돌리고(같은 값 제외), 편집
// hook·관찰자가 kind Committed | ResetToDefault·출처를 받는다. 사전 계획 실패(ReadOnly)·CanEdit
// 거부·빈 입력은 아무것도 쓰지 않는다. 계획 기준 같은 값 판정(RevertWouldChange)은 Write·Optional
// <struct> set·unset·InstancedStruct 빈 여부를 지금 값과 비교한다.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;
namespace class_defaults_edit_tests_file {

using reflection_fixture::EditHookLog;
using reflection_fixture::EditHookName;
using reflection_fixture::EditTarget;
using reflection_fixture::EditTargetChild;
using reflection_fixture::NotifyWidget;

namespace {

struct Fixture {
    explicit Fixture(Allocator& allocator_) noexcept
        : allocator(allocator_), types(allocator_), registration(types, allocator_),
          objects(allocator_, types, {0x43444544, 1}), observers(allocator_) {
        REQUIRE(generated::ReflectionTestFixtures::RegisterModuleTypes(registration));
        objects.SetEditObservers(&observers);
    }

    ~Fixture() noexcept {
        objects.SetEditObservers(nullptr);
    }

    PropertyPathBuffer Path(TypeId type, StringView text) noexcept {
        auto lease = types.Acquire(type);
        PropertyPathBuffer path;
        if (!lease || !ParsePropertyPath(lease.Value(), text, path)) {
            platform::Fatal("test path parse failed");
        }

        return path;
    }

    template <class T>
    RootRef<T> Make(int32 level) noexcept {
        auto created = objects.NewObject<T>(access, TypeIdOf<T>(), {}, {});
        if (!created) {
            platform::Fatal("test object creation failed");
        }

        T* target = Get<T>(created.Value().Handle());
        target->log = &log;
        target->level = level;
        return Move(created.Value());
    }

    template <class T>
    T* Get(ObjectHandle handle) noexcept {
        auto borrowed = objects.Resolve<T>(access, handle);
        if (!borrowed) {
            return nullptr;
        }

        auto value = borrowed.Value().Get();
        return value ? value.Value() : nullptr;
    }

    Allocator& allocator;
    TypeRegistry types;
    ModuleRegistration registration;
    ObjectRegistry objects;
    ObjectAccessContext access = objects.OwnerAccess();
    EditObservers observers;
    EditHookLog log;
};

// 관찰자 Before·After 수와 마지막 묶음의 칸이다.
class Counter final : public EditObserver {
public:
    void OnBeforeEdit(const EditBatch& batch) noexcept override {
        ++before;
        Keep(batch);
    }

    void OnAfterEdit(const EditBatch& batch) noexcept override {
        ++after;
        Keep(batch);
    }

    void OnEditCancelled(const EditBatch&) noexcept override {
        ++cancelled;
    }

    uint32 before = 0;
    uint32 after = 0;
    uint32 cancelled = 0;
    usize objects = 0;
    EditChangeKind kind = EditChangeKind::General;
    EditOrigin origin = EditOrigin::User;

private:
    void Keep(const EditBatch& batch) noexcept {
        objects = batch.objects.Size();
        kind = batch.items.IsEmpty() ? EditChangeKind::General : batch.items[0].kind;
        origin = batch.origin;
    }
};

} // namespace

// 다중 선택(기반 둘·파생 하나): 기본값(0)과 같은 객체는 빼고 나머지를 setter 경유로 되돌린다(Apply
// 한 번). hook·관찰자는 Committed | ResetToDefault와 출처를 받는다. 다시 부르면 모두 같아 아무것도
// 하지 않는다.
TEST(EditRevertToClassDefault_RevertsDifferingObjects) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    Counter counter;
    REQUIRE(fixture.observers.Add(counter));
    auto a = fixture.Make<EditTarget>(5);
    auto b = fixture.Make<EditTarget>(0);
    auto c = fixture.Make<EditTargetChild>(7);
    const ObjectHandle selected[] = {a.Handle(), b.Handle(), c.Handle()};
    const PropertyPathBuffer path = fixture.Path(TypeIdOf<EditTarget>(), "level");
    const uint32 syncs = fixture.Get<EditTarget>(selected[0])->syncs;

    auto reverted = EditRevertToClassDefault(fixture.objects, fixture.access, selected, path,
                                             allocator, EditOrigin::User);
    REQUIRE(reverted);
    CHECK(reverted.Value().written == 2 && reverted.Value().unchanged == 1);
    CHECK(reverted.Value().failed == 0);
    CHECK(fixture.Get<EditTarget>(selected[0])->level == 0);
    CHECK(fixture.Get<EditTarget>(selected[2])->level == 0);
    CHECK(fixture.Get<EditTarget>(selected[0])->syncs == syncs + 1);
    CHECK(counter.before == 1 && counter.after == 1 && counter.objects == 2);
    CHECK(counter.kind == (EditChangeKind::Committed | EditChangeKind::ResetToDefault));
    CHECK(counter.origin == EditOrigin::User);
    REQUIRE(fixture.log.Count(EditHookName::Before) == 2);
    REQUIRE(fixture.log.Count(EditHookName::After) == 2);
    for (usize index = 0; index < fixture.log.count; ++index) {
        const auto& call = fixture.log.calls[index];
        if (call.hook == EditHookName::Before || call.hook == EditHookName::After) {
            CHECK(call.kind == (EditChangeKind::Committed | EditChangeKind::ResetToDefault));
            CHECK(call.object != selected[1]);
        }
    }

    auto again = EditRevertToClassDefault(fixture.objects, fixture.access, selected, path,
                                          allocator, EditOrigin::Tool);
    REQUIRE(again);
    CHECK(again.Value().written == 0 && again.Value().unchanged == 3);
    CHECK(counter.before == 1);
}

// getter 필드(title — getter는 shownTitle)는 getter 값이 기본값("")과 같아도 메모리가 다르면
// 되돌린다(같은 값 판정이 메모리도 본다 — CN-D25).
TEST(EditRevertToClassDefault_GetterFieldComparesMemory) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    auto a = fixture.Make<EditTarget>(0);
    EditTarget* target = fixture.Get<EditTarget>(a.Handle());
    REQUIRE(target->title.TryAssign("changed"));
    const ObjectHandle selected[] = {a.Handle()};
    const PropertyPathBuffer title = fixture.Path(TypeIdOf<EditTarget>(), "title");
    auto reverted = EditRevertToClassDefault(fixture.objects, fixture.access, selected, title,
                                             allocator, EditOrigin::User);
    REQUIRE(reverted);
    CHECK(reverted.Value().written == 1 && reverted.Value().unchanged == 0);
    CHECK(target->title.View().IsEmpty());
}

// 사전 계획 실패(ReadOnly locked)·CanEdit 거부(locked 참)·빈 입력은 hook·관찰자 없이 아무것도 쓰지
// 않는다.
TEST(EditRevertToClassDefault_RejectsWithoutWriting) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    Counter counter;
    REQUIRE(fixture.observers.Add(counter));
    auto a = fixture.Make<EditTarget>(5);
    const ObjectHandle selected[] = {a.Handle()};
    const PropertyPathBuffer level = fixture.Path(TypeIdOf<EditTarget>(), "level");
    const PropertyPathBuffer locked = fixture.Path(TypeIdOf<EditTarget>(), "locked");

    auto readOnly = EditRevertToClassDefault(fixture.objects, fixture.access, selected, locked,
                                             allocator, EditOrigin::User);
    CHECK(!readOnly && readOnly.Error() == ErrorCode::Unsupported);

    fixture.Get<EditTarget>(selected[0])->locked = true;
    auto refused = EditRevertToClassDefault(fixture.objects, fixture.access, selected, level,
                                            allocator, EditOrigin::User);
    CHECK(!refused && refused.Error() == ErrorCode::Unsupported);
    CHECK(fixture.Get<EditTarget>(selected[0])->level == 5);

    auto empty = EditRevertToClassDefault(fixture.objects, fixture.access, {}, level, allocator,
                                          EditOrigin::User);
    CHECK(!empty && empty.Error() == ErrorCode::InvalidArgument);
    CHECK(counter.before == 0 && counter.after == 0);
    CHECK(fixture.log.Count(EditHookName::Before) == 0);
}

// 계획 기준 같은 값 판정: Write(scale — 생성자 기본 2.0)·Optional<struct>(maybeSpan — 기본 set)·
// InstancedStruct(payload — 기본 비어 있음)를 지금 값과 비교한다.
TEST(EditRevertToClassDefault_PlanBasedSameValue) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    auto created =
        fixture.objects.NewObject<NotifyWidget>(fixture.access, TypeIdOf<NotifyWidget>(), {}, {});
    REQUIRE(created);
    const ObjectHandle widget = created.Value().Handle();
    const TypeId type = TypeIdOf<NotifyWidget>();
    const auto plan = [&](StringView text, RevertPlan& out) noexcept {
        const PropertyPathBuffer path = fixture.Path(type, text);
        return PlanRevert(fixture.objects, fixture.access, widget, path, allocator, out);
    };

    RevertPlan scale(allocator);
    RevertPlan maybeSpan(allocator);
    RevertPlan payload(allocator);
    REQUIRE(plan("scale", scale));
    REQUIRE(plan("maybeSpan", maybeSpan));
    REQUIRE(plan("payload", payload));
    CHECK(!detail::RevertWouldChange(fixture.objects, fixture.access, widget, scale));
    CHECK(!detail::RevertWouldChange(fixture.objects, fixture.access, widget, maybeSpan));
    CHECK(!detail::RevertWouldChange(fixture.objects, fixture.access, widget, payload));

    NotifyWidget* value = fixture.Get<NotifyWidget>(widget);
    REQUIRE(value);
    value->scale = 3.0f;
    CHECK(detail::RevertWouldChange(fixture.objects, fixture.access, widget, scale));
    value->maybeSpan.Value().high = 9;
    CHECK(detail::RevertWouldChange(fixture.objects, fixture.access, widget, maybeSpan));
    value->maybeSpan.Reset();
    CHECK(detail::RevertWouldChange(fixture.objects, fixture.access, widget, maybeSpan));
    REQUIRE(value->payload.Emplace<reflection_fixture::ValidRange>(fixture.types, allocator));
    CHECK(detail::RevertWouldChange(fixture.objects, fixture.access, widget, payload));

    // 재생하면 다시 같다.
    REQUIRE(ApplyRevert(fixture.objects, fixture.access, widget, scale));
    REQUIRE(ApplyRevert(fixture.objects, fixture.access, widget, maybeSpan));
    REQUIRE(ApplyRevert(fixture.objects, fixture.access, widget, payload));
    CHECK(!detail::RevertWouldChange(fixture.objects, fixture.access, widget, scale));
    CHECK(!detail::RevertWouldChange(fixture.objects, fixture.access, widget, maybeSpan));
    CHECK(!detail::RevertWouldChange(fixture.objects, fixture.access, widget, payload));
}

} // namespace class_defaults_edit_tests_file

#endif
