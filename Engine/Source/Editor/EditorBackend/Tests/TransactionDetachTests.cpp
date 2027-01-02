#include <ReflectionTestFixtures/AssignFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>

#include <Base/Compiler.h>
#include <Core/Memory/SystemAllocator.h>
#include <EditorBackend/RegistryEditing.h>
#include <EditorBackend/Transactions/StructuralStep.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/Transactions/TransactionToken.h>
#include <Object/EditObjects.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>

// 기록부에서 주인 하나의 단계와 객체의 값 기록을 떼는 시험이다(Docs/Design/MeshModeling 2.4절).
namespace transaction_detach_tests_file {

using namespace rocks;
using namespace rocks::editor;
using reflection_fixture::AssignHolder;

namespace {

template <class T>
ErrorCode ErrorOf(const Result<T>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
}

// 단계의 주인이다. 적용한 횟수를 센다.
struct Owner {
    uint32 applied = 0;
    // 적용하는 동안 부른 DetachSteps의 오류다.
    TransactionHistory* detachDuringApply = nullptr;
    ErrorCode detachError = ErrorCode::None;
};

class OwnedStep final : public StructuralStep {
public:
    explicit OwnedStep(Owner& owner) noexcept : owner_(&owner) {
    }

    Result<void> CheckApply() const noexcept override {
        return Result<void>::Success();
    }
    Result<void> Apply(bool) noexcept override {
        if (owner_ != nullptr) {
            ++owner_->applied;
            if (owner_->detachDuringApply != nullptr) {
                const Owner* owner = owner_;
                owner_->detachError = ErrorOf(owner_->detachDuringApply->DetachSteps(owner));
            }
        }

        return Result<void>::Success();
    }
    usize AppendChanged(Array<ObjectHandle>&, Array<ObjectHandle>&) const noexcept override {
        return owner_ != nullptr ? 1 : 0;
    }
    bool Covers(ObjectHandle) const noexcept override {
        return false;
    }
    bool DetachFrom(const void* owner) noexcept override {
        if (owner_ == nullptr || static_cast<const Owner*>(owner_) != owner) {
            return false;
        }

        owner_ = nullptr;
        return true;
    }
    bool HasEffect() const noexcept override {
        return owner_ != nullptr;
    }
    Result<bool> RemapObjects(const ObjectRemapTable&) noexcept override {
        return Result<bool>::Success(false);
    }
    usize BoxCount() const noexcept override {
        return 1;
    }

private:
    Owner* owner_;
};

struct Fixture {
    Fixture() noexcept
        : types(allocator), registration(types, allocator),
          registry(allocator, types, {0x44455441, 1}),
          editing(allocator, registry, registry.OwnerAccess(), {}) {
    }

    bool Start() noexcept {
        if (!generated::ReflectionTestFixtures::RegisterModuleTypes(registration)) {
            return false;
        }

        for (usize index = 0; index < 2; ++index) {
            auto made = registry.NewObject<AssignHolder>(registry.OwnerAccess(),
                                                         TypeIdOf<AssignHolder>(), {}, {});
            if (!made) {
                return false;
            }

            roots[index] = Move(made.Value());
            holders[index] = roots[index].Handle();
        }

        auto lease = types.Acquire(TypeIdOf<AssignHolder>());
        return lease && ParsePropertyPath(lease.Value(), "count", countPath) && editing.Start();
    }

    TransactionHistory& History() noexcept {
        return editing.History();
    }

    Result<void> Add(Owner& owner) noexcept {
        auto made = UniquePtr<OwnedStep>::TryMake(allocator, owner);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        UniquePtr<StructuralStep> step = Move(made.Value());
        return History().RecordStructural(step);
    }

    Result<void> SetCounts(Span<const ObjectHandle> objects, int32 value) noexcept {
        FieldValue field(allocator);
        field.kind = ValueKind::Int32;
        field.signedInteger = value;
        auto done = EditField(registry, registry.OwnerAccess(), objects, countPath.View(), field,
                              EditChangeKind::Committed, EditOrigin::User);
        return done ? Result<void>::Success() : Result<void>::Failure(done.Error());
    }

    int32 Count(usize index) noexcept {
        auto borrowed = registry.Resolve<AssignHolder>(registry.OwnerAccess(), holders[index]);
        if (!borrowed) {
            return -1;
        }

        auto resolved = borrowed.Value().Get();
        return resolved ? resolved.Value()->count : -1;
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration registration;
    ObjectRegistry registry;
    RootRef<AssignHolder> roots[2];
    ObjectHandle holders[2] = {};
    PropertyPathBuffer countPath;
    RegistryEditing editing;
};

TEST(TransactionDetach_OneOwnerOfTwo) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    TransactionHistory& history = fixture.History();
    Owner first;
    Owner second;
    auto mixed = history.BeginToken("Mixed");
    REQUIRE(mixed);
    REQUIRE(fixture.Add(first));
    REQUIRE(fixture.Add(second));
    REQUIRE(mixed.Value().End());
    auto only = history.BeginToken("Only");
    REQUIRE(only);
    REQUIRE(fixture.Add(first));
    REQUIRE(only.Value().End());
    REQUIRE(history.UndoCount() == 2);

    // null은 아무것도 떼지 않는다.
    REQUIRE(history.DetachSteps(nullptr));
    CHECK(history.UndoCount() == 2);

    const Owner* owner = &first;
    REQUIRE(history.DetachSteps(owner));
    REQUIRE(history.UndoCount() == 1);
    CHECK(history.NextUndoTitle() == "Mixed");
    REQUIRE(history.Undo());
    CHECK(first.applied == 0);
    CHECK(second.applied == 1);

    // 다시 하기 쪽도 뗀다.
    REQUIRE(history.RedoCount() == 1);
    owner = &second;
    REQUIRE(history.DetachSteps(owner));
    CHECK(history.RedoCount() == 0);
}

TEST(TransactionDetach_ValuesOfOneObject) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    TransactionHistory& history = fixture.History();
    REQUIRE(fixture.SetCounts(fixture.holders, 5));
    REQUIRE(fixture.SetCounts(Span<const ObjectHandle>(&fixture.holders[0], 1), 6));
    REQUIRE(history.UndoCount() == 2);

    REQUIRE(history.DetachSteps(nullptr, Span<const ObjectHandle>(&fixture.holders[0], 1)));
    REQUIRE(history.UndoCount() == 1);
    REQUIRE(history.Undo());
    CHECK(fixture.Count(0) == 6);
    CHECK(fixture.Count(1) == 0);
    REQUIRE(history.Redo());
    CHECK(fixture.Count(0) == 6);
    CHECK(fixture.Count(1) == 5);
}

TEST(TransactionDetach_InsideAnOpenTransaction) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    TransactionHistory& history = fixture.History();
    Owner owner;
    const Owner* key = &owner;
    auto open = history.BeginToken("Open");
    REQUIRE(open);
    REQUIRE(fixture.Add(owner));
    REQUIRE(fixture.SetCounts(Span<const ObjectHandle>(&fixture.holders[1], 1), 3));
    REQUIRE(history.DetachSteps(key));
    REQUIRE(open.Value().End());

    // 남은 값 기록은 그대로 되돌려진다.
    REQUIRE(history.UndoCount() == 1);
    REQUIRE(history.Undo());
    CHECK(owner.applied == 0);
    CHECK(fixture.Count(1) == 0);
}

TEST(TransactionDetach_BusyWhileApplying) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    TransactionHistory& history = fixture.History();
    Owner owner;
    auto open = history.BeginToken("Step");
    REQUIRE(open);
    REQUIRE(fixture.Add(owner));
    REQUIRE(open.Value().End());
    owner.detachDuringApply = &history;
    REQUIRE(history.Undo());
    CHECK(owner.applied == 1);
    CHECK(owner.detachError == ErrorCode::Busy);

    owner.detachDuringApply = nullptr;
    const Owner* key = &owner;
    REQUIRE(history.DetachSteps(key));
    CHECK(history.RedoCount() == 0);
}

TEST(TransactionDetach_KeepsTheBarrier) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    TransactionHistory& history = fixture.History();
    Owner owner;
    const Owner* key = &owner;
    auto before = history.BeginToken("Before");
    REQUIRE(before);
    REQUIRE(fixture.Add(owner));
    REQUIRE(before.Value().End());
    REQUIRE(fixture.SetCounts(Span<const ObjectHandle>(&fixture.holders[0], 1), 1));
    REQUIRE(history.PushUndoBarrier());
    REQUIRE(fixture.SetCounts(Span<const ObjectHandle>(&fixture.holders[0], 1), 2));

    // 장벽 아래의 항목이 빠져도 장벽은 같은 자리를 지킨다.
    REQUIRE(history.DetachSteps(key));
    REQUIRE(history.Undo());
    CHECK(fixture.Count(0) == 1);
    (void)history.Undo();
    CHECK(fixture.Count(0) == 1);
    REQUIRE(history.PopUndoBarrier());
    REQUIRE(history.Undo());
    CHECK(fixture.Count(0) == 0);
    CHECK(history.UndoCount() == 0);
}

// 값을 끄는 동안(열린 편집)에는 값 기록을 뺄 수 없다. 단계만 떼는 것은 된다.
TEST(TransactionDetach_BusyWhileAnEditIsOpen) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    TransactionHistory& history = fixture.History();
    REQUIRE(fixture.SetCounts(fixture.holders, 5));
    const EditItem items[] = {{fixture.countPath.View(), EditChangeKind::Interactive}};
    {
        auto begun = InteractiveEdit::Begin(fixture.registry, fixture.registry.OwnerAccess(),
                                            {fixture.holders, items, EditOrigin::User});
        REQUIRE(begun);
        CHECK(ErrorOf(history.DetachSteps(nullptr, fixture.holders)) == ErrorCode::Busy);
        REQUIRE(history.DetachSteps(nullptr));
        REQUIRE(begun.Value().Cancel());
    }

    CHECK(history.UndoCount() == 1);
    REQUIRE(history.DetachSteps(nullptr, fixture.holders));
    CHECK(history.UndoCount() == 0);
}

} // namespace

} // namespace transaction_detach_tests_file
