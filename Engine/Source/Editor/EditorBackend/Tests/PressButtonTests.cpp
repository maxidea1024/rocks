#include <ReflectionTestFixtures/AssignFixture.generated.h>
#include <ReflectionTestFixtures/EditorButtonFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>

#include <Base/Compiler.h>
#include <Core/Memory/SystemAllocator.h>
#include <EditorBackend/Commands/ButtonPressResult.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Documents/EditDocuments.h>
#include <EditorBackend/RegistryEditing.h>
#include <EditorBackend/Transactions/ObjectCapture.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <Object/EditObjects.h>
#include <Object/EditorScriptScope.h>
#include <Object/EditorWriteObserver.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

#include "PackageTrackerTestSupport.h"

// 에디터 버튼 누르기 명령 시험이다(EditCommands::PressButton — Docs/Design/ScriptRuntime/
// 55-EI13.ko.md 55.4절 EI13b2b): 함수가 바꾼 값의 undo·redo, 함수가 건드린 다른 객체, 바뀌지 않은
// 누르기, 실패의 되돌리기, 고칠 수 없는 패키지, 뜰 수 없는 객체, 함수가 Transaction이나 편집을 열어
// 두거나 닫는 경우, 거부, 할당 실패. Sparks 버튼은 PressSparksButtonTests가 본다.
namespace press_button_tests_file {

using namespace rocks;
using namespace rocks::editor;
using package_tracker_test::TestPackageId;
using package_tracker_test::TestPackageTracker;
using reflection_fixture::AssignHolder;
using reflection_fixture::AssignNestHolder;
using reflection_fixture::AssignTarget;
using reflection_fixture::EditorButtonTarget;

namespace {

// 시작 값이다. 서로 달라 어느 객체의 값인지 드러나고, 0이 아니라 Clear가 늘 바꾼다.
constexpr int32 FirstPresses = 5;
constexpr int32 SecondPresses = 7;
constexpr int32 OutsidePresses = 11;
constexpr int32 HolderCount = 3;
constexpr uint64 ButtonPackage = 1;
constexpr uint64 HolderPackage = 2;
// 할당 실패 시험이 도는 횟수의 상한이다(이 안에 모든 할당 지점을 지난다).
constexpr uint64 MaxAttempts = 600;

template <class T>
ErrorCode ErrorOf(const Result<T>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
}

Guid ButtonId(StringView name) noexcept {
    for (const FunctionSchema& function : GeneratedType<EditorButtonTarget>::Schema().functions) {
        if (StringView(function.name.Data(), function.name.Size()) == name) {
            return function.id;
        }
    }

    return Guid{};
}

// 모두 받아들이는 관찰자다.
class AcceptWrites final : public EditorWriteObserver {
public:
    Result<void> OnBeforeWrite(ObjectHandle, EditorWriteCertainty) noexcept override {
        return Result<void>::Success();
    }
};

// Registry 하나를 편집하는 문서다. excluded는 문서 밖의 객체다.
class PressDocument final : public EditDocument {
public:
    PressDocument(Allocator& allocator, RegistryEditing& editing) noexcept
        : EditDocument(allocator, editing) {
    }

    bool Contains(ObjectHandle object) const noexcept override {
        return object != excluded;
    }

    EditScope TargetScope(ObjectHandle object) const noexcept override {
        (void)object;
        return EditScope::Instance;
    }

    ObjectHandle excluded{};
};

// 버튼 객체 셋(first·second는 한 패키지, outside는 패키지 없음), 참조를 담은 nests, 통째로 뜰 수
// 없는 필드를 가진 holder와 그 문서·명령이다.
struct PressBench {
    using Action = void (*)(PressBench& bench) noexcept;

    explicit PressBench(Allocator& allocator_) noexcept
        : allocator(allocator_), types(allocator_), registration(types, allocator_),
          registry(allocator_, types, {0x50524553, 1}), access(registry.OwnerAccess()),
          editing(allocator_, registry, registry.OwnerAccess()), document(allocator_, editing),
          documents(allocator_), commands(allocator_, documents) {
    }

    ~PressBench() {
        editing.History().SetPackageTracker(nullptr);
        documents.Unregister(document);
        document.Stop();
    }

    bool Start() noexcept {
        if (!generated::ReflectionTestFixtures::RegisterModuleTypes(registration) ||
            !Make(firstRoot, first, FirstPresses) || !Make(secondRoot, second, SecondPresses) ||
            !Make(outsideRoot, outside, OutsidePresses)) {
            return false;
        }

        auto nestMade =
            registry.NewObject<AssignNestHolder>(access, TypeIdOf<AssignNestHolder>(), {}, {});
        auto holderMade =
            registry.NewObject<AssignHolder>(access, TypeIdOf<AssignHolder>(), {}, {});
        auto linkedMade =
            registry.NewObject<AssignTarget>(access, TypeIdOf<AssignTarget>(), {}, {});
        if (!nestMade || !holderMade || !linkedMade) {
            return false;
        }

        nestRoot = Move(nestMade.Value());
        holderRoot = Move(holderMade.Value());
        linkedRoot = Move(linkedMade.Value());
        nest = nestRoot.Handle();
        holder = holderRoot.Handle();
        linked = linkedRoot.Handle();
        SetCount(HolderCount);

        const AssetId buttons = TestPackageId(ButtonPackage);
        const AssetId holders = TestPackageId(HolderPackage);
        auto lease = types.Acquire(TypeIdOf<EditorButtonTarget>());
        if (!lease || !ParsePropertyPath(lease.Value(), StringView("presses"), pressesPath) ||
            !tracker.Open(buttons) || !tracker.Open(holders) || !tracker.Assign(first, buttons) ||
            !tracker.Assign(second, buttons) || !tracker.Assign(nest, holders) ||
            !tracker.Assign(holder, holders) || !editing.Start() || !document.Start() ||
            !documents.Register(document)) {
            return false;
        }

        History().SetPackageTracker(&tracker);
        return true;
    }

    bool Make(RootRef<EditorButtonTarget>& root, ObjectHandle& handle, int32 presses) noexcept {
        auto made = registry.NewObject<EditorButtonTarget>(access, TypeIdOf<EditorButtonTarget>());
        if (!made) {
            return false;
        }

        root = Move(made.Value());
        handle = root.Handle();
        SetPresses(handle, presses);
        return Presses(handle) == presses;
    }

    TransactionHistory& History() noexcept {
        return editing.History();
    }

    // 편집 진입점을 거치지 않고 읽고 쓴다(버튼 함수의 C++ 코드처럼). 빌리지 못하면 -1이나
    // 무동작이다.
    int32 Presses(ObjectHandle object) noexcept {
        auto borrow = registry.Resolve<EditorButtonTarget>(access, object);
        auto target =
            borrow ? borrow.Value().Get() : Result<EditorButtonTarget*>::Failure(borrow.Error());
        return target ? target.Value()->presses : -1;
    }

    void SetPresses(ObjectHandle object, int32 presses) noexcept {
        auto borrow = registry.ResolveForWrite<EditorButtonTarget>(access, object);
        auto target =
            borrow ? borrow.Value().Get() : Result<EditorButtonTarget*>::Failure(borrow.Error());
        if (target) {
            target.Value()->presses = presses;
        }
    }

    int32 Count() noexcept {
        auto borrow = registry.Resolve<AssignHolder>(access, holder);
        auto target =
            borrow ? borrow.Value().Get() : Result<AssignHolder*>::Failure(borrow.Error());
        return target ? target.Value()->count : -1;
    }

    void SetCount(int32 count) noexcept {
        auto borrow = registry.ResolveForWrite<AssignHolder>(access, holder);
        auto target =
            borrow ? borrow.Value().Get() : Result<AssignHolder*>::Failure(borrow.Error());
        if (target) {
            target.Value()->count = count;
        }
    }

    // linked를 가리키는 원소 하나를 더한다.
    bool AddNest() noexcept {
        auto borrow = registry.ResolveForWrite<AssignNestHolder>(access, nest);
        auto target =
            borrow ? borrow.Value().Get() : Result<AssignNestHolder*>::Failure(borrow.Error());
        if (!target) {
            return false;
        }

        auto index = registry.AddElement(access, nest, target.Value()->nests);
        return index &&
               registry
                   .SetElementReference(access, nest, target.Value()->nests, index.Value(),
                                        target.Value()->nests[index.Value()].mixed.link, linked)
                   .IsOk();
    }

    void ClearNests() noexcept {
        auto borrow = registry.ResolveForWrite<AssignNestHolder>(access, nest);
        auto target =
            borrow ? borrow.Value().Get() : Result<AssignNestHolder*>::Failure(borrow.Error());
        if (target) {
            (void)registry.ClearElements(access, nest, target.Value()->nests);
        }
    }

    usize NestCount() noexcept {
        auto borrow = registry.Resolve<AssignNestHolder>(access, nest);
        auto target =
            borrow ? borrow.Value().Get() : Result<AssignNestHolder*>::Failure(borrow.Error());
        return target ? target.Value()->nests.Size() : MaxSize;
    }

    // 편집 진입점으로 presses를 쓴다(기록부가 스스로 기록하는 편집).
    ErrorCode EditPresses(ObjectHandle object, int32 presses) noexcept {
        FieldValue value(allocator);
        value.kind = ValueKind::Int32;
        value.signedInteger = presses;
        const ObjectHandle objects[] = {object};
        return ErrorOf(EditField(registry, access, objects, pressesPath.View(), value,
                                 EditChangeKind::Committed, EditOrigin::Tool));
    }

    // object의 Clear 버튼이 도는 동안 run을 부르게 한다.
    bool OnClear(ObjectHandle object, Action run) noexcept {
        auto borrow = registry.ResolveForWrite<EditorButtonTarget>(access, object);
        auto target =
            borrow ? borrow.Value().Get() : Result<EditorButtonTarget*>::Failure(borrow.Error());
        if (!target) {
            return false;
        }

        action = run;
        target.Value()->hookContext = this;
        target.Value()->hook = [](void* context) noexcept {
            auto& bench = *static_cast<PressBench*>(context);
            bench.action(bench);
        };
        return true;
    }

    CommandHeader Header() noexcept {
        CommandHeader header;
        header.requestId = ++requests;
        header.document = document.Id();
        return header;
    }

    ButtonPressResult Press(StringView button, Span<const ObjectHandle> targets,
                            StringView title = {}) noexcept {
        return commands.PressButton(Header(), targets, ButtonId(button), title);
    }

    ButtonPressResult Press(StringView button, ObjectHandle target) noexcept {
        return Press(button, Span<const ObjectHandle>(&target, 1));
    }

    bool Dirty(uint64 package) const noexcept {
        return tracker.Dirty(TestPackageId(package));
    }

    // 버튼 객체 둘의 값이 시작 때와 같고 열린 Transaction이 없다.
    bool Untouched() noexcept {
        return Presses(first) == FirstPresses && Presses(second) == SecondPresses &&
               History().Depth() == 0;
    }

    Allocator& allocator;
    TypeRegistry types;
    ModuleRegistration registration;
    ObjectRegistry registry;
    ObjectAccessContext access;
    TestPackageTracker tracker;
    RootRef<EditorButtonTarget> firstRoot;
    RootRef<EditorButtonTarget> secondRoot;
    RootRef<EditorButtonTarget> outsideRoot;
    RootRef<EditorButtonTarget> madeRoot;
    RootRef<AssignNestHolder> nestRoot;
    RootRef<AssignHolder> holderRoot;
    RootRef<AssignTarget> linkedRoot;
    ObjectHandle first{};
    ObjectHandle second{};
    ObjectHandle outside{};
    ObjectHandle nest{};
    ObjectHandle holder{};
    ObjectHandle linked{};
    PropertyPathBuffer pressesPath;
    Action action = nullptr;
    uint64 requests = 0;
    // 기록부는 Registry·객체 root보다 먼저 부서진다(선언 순서).
    RegistryEditing editing;
    PressDocument document;
    EditDocuments documents;
    EditCommands commands;
    // 부르는 쪽이 넘긴 대상 목록이다(함수가 바꿔 본다).
    ObjectHandle* sharedTargets = nullptr;
    // 버튼이 닫지 않고 남긴 끌기다.
    InteractiveEdit drag;
};

} // namespace

// 여러 객체를 한 번 누르면 실행 취소 한 단계다. undo·redo가 함수가 직접 쓴 값과 패키지 dirty를
// 오가고, 문서 revision이 오른다.
TEST(PressButton_OnePressIsOneUndoStep) {
    SystemAllocator allocator;
    PressBench bench(allocator);
    REQUIRE(bench.Start());
    TransactionHistory& history = bench.History();
    const uint64 revision = bench.document.Revision();
    const ObjectHandle targets[] = {bench.first, bench.second};
    const ButtonPressResult pressed = bench.Press("Rebuild", targets, "Rebuild Preview");
    CHECK(pressed.command.IsSuccess());
    CHECK(pressed.command.requestId == bench.requests);
    CHECK(pressed.finished && pressed.reverted && pressed.changedObjects == 2);
    CHECK(pressed.command.revision == bench.document.Revision());
    CHECK(bench.document.Revision() > revision);
    CHECK(bench.Presses(bench.first) == FirstPresses + 1);
    CHECK(bench.Presses(bench.second) == SecondPresses + 1);
    CHECK(bench.Dirty(ButtonPackage) && !bench.Dirty(HolderPackage));
    CHECK(history.Depth() == 0);
    REQUIRE(history.UndoCount() == 1);
    CHECK(history.NextUndoTitle() == StringView("Rebuild Preview"));

    auto undone = history.Undo();
    REQUIRE(undone);
    CHECK(undone.Value().objects.failed == 0 && undone.Value().skipped == 0);
    CHECK(!undone.Value().incomplete);
    CHECK(bench.Untouched());
    CHECK(!bench.Dirty(ButtonPackage));
    REQUIRE(history.Redo());
    CHECK(bench.Presses(bench.first) == FirstPresses + 1);
    CHECK(bench.Presses(bench.second) == SecondPresses + 1);
    CHECK(bench.Dirty(ButtonPackage));
    REQUIRE(history.Undo());
    CHECK(bench.Untouched());
}

// 제목을 주지 않으면 기본 제목이다. 이미 dirty인 패키지는 undo한 뒤에도 dirty다.
TEST(PressButton_DefaultTitleAndDirtyPackage) {
    SystemAllocator allocator;
    PressBench bench(allocator);
    REQUIRE(bench.Start());
    bench.tracker.SetDirty(TestPackageId(ButtonPackage), true);
    REQUIRE(bench.Press("Rebuild", bench.first).command.IsSuccess());
    CHECK(bench.History().NextUndoTitle() == StringView("Press Button"));
    REQUIRE(bench.History().Undo());
    CHECK(bench.Untouched());
    CHECK(bench.Dirty(ButtonPackage));
}

// 값이 바뀌지 않은 누르기는 기록도 dirty도 남기지 않고, 다시 할 기록을 지우지 않는다.
TEST(PressButton_UnchangedPressLeavesNoRecord) {
    SystemAllocator allocator;
    PressBench bench(allocator);
    REQUIRE(bench.Start());
    REQUIRE(bench.Press("Rebuild", bench.first).command.IsSuccess());
    REQUIRE(bench.History().Undo());
    REQUIRE(bench.History().RedoCount() == 1);
    // 함수가 바꿨다가 되돌려 놓은 것도 바뀌지 않은 것이다.
    REQUIRE(bench.OnClear(
        bench.first, [](PressBench& self) noexcept { self.SetPresses(self.first, FirstPresses); }));
    const char* const buttons[] = {"Validate", "Clear"};
    for (const char* button : buttons) {
        const ButtonPressResult pressed = bench.Press(StringView(button), bench.first);
        CHECK(pressed.command.IsSuccess());
        CHECK(pressed.finished && pressed.changedObjects == 0);
        CHECK(bench.Untouched());
        CHECK(bench.History().UndoCount() == 0);
        CHECK(bench.History().RedoCount() == 1);
        CHECK(!bench.Dirty(ButtonPackage));
    }
}

// 함수가 빌려 고친 다른 객체도 같은 단계에 든다. 읽기만 한 객체의 패키지는 깨끗하다.
TEST(PressButton_RecordsOtherObjects) {
    SystemAllocator allocator;
    PressBench bench(allocator);
    REQUIRE(bench.Start());
    REQUIRE(bench.OnClear(bench.first, [](PressBench& self) noexcept {
        self.SetPresses(self.second, 70);
        (void)self.NestCount();
    }));
    const ButtonPressResult pressed = bench.Press("Clear", bench.first);
    CHECK(pressed.command.IsSuccess() && pressed.changedObjects == 2);
    CHECK(bench.Presses(bench.first) == 0 && bench.Presses(bench.second) == 70);
    CHECK(!bench.Dirty(HolderPackage));
    REQUIRE(bench.History().UndoCount() == 1);
    REQUIRE(bench.History().Undo());
    CHECK(bench.Untouched());
    REQUIRE(bench.History().Redo());
    CHECK(bench.Presses(bench.first) == 0 && bench.Presses(bench.second) == 70);
}

// 함수 안의 편집 진입점이 스스로 남긴 기록과 뜬 값이 섞여도 undo는 누르기 전, redo는 누른 뒤다.
// 패키지의 앞 상태는 먼저 남은 기록의 것이다.
TEST(PressButton_InnerEditsKeepTheOrder) {
    SystemAllocator allocator;
    PressBench bench(allocator);
    REQUIRE(bench.Start());
    REQUIRE(bench.OnClear(bench.first, [](PressBench& self) noexcept {
        self.SetPresses(self.first, 20);
        CHECK(self.EditPresses(self.first, 30) == ErrorCode::None);
        // 패키지가 이미 dirty인 때 처음 뜨는 객체다.
        CHECK(self.EditPresses(self.second, 40) == ErrorCode::None);
        self.SetPresses(self.second, 50);
        self.SetPresses(self.first, 60);
    }));
    const ButtonPressResult pressed = bench.Press("Clear", bench.first);
    CHECK(pressed.command.IsSuccess() && pressed.changedObjects == 2);
    CHECK(bench.Presses(bench.first) == 60 && bench.Presses(bench.second) == 50);
    REQUIRE(bench.History().UndoCount() == 1);
    for (int32 round = 0; round < 2; ++round) {
        REQUIRE(bench.History().Undo());
        CHECK(bench.Untouched());
        CHECK(!bench.Dirty(ButtonPackage));
        REQUIRE(bench.History().Redo());
        CHECK(bench.Presses(bench.first) == 60 && bench.Presses(bench.second) == 50);
        CHECK(bench.Dirty(ButtonPackage));
    }
}

// 함수가 끝에 값을 되돌려 놓아도 안의 편집 기록에는 중간 값이 있다. undo와 실패의 되돌리기는 그
// 중간 값이 아니라 누르기 전 값으로 끝난다.
TEST(PressButton_InnerEditWithTheSameFinalValue) {
    const PressBench::Action actions[] = {
        [](PressBench& self) noexcept {
            self.SetPresses(self.second, 20);
            CHECK(self.EditPresses(self.second, 30) == ErrorCode::None);
            self.SetPresses(self.second, SecondPresses);
        },
        [](PressBench& self) noexcept {
            self.SetPresses(self.second, 20);
            CHECK(self.EditPresses(self.second, 30) == ErrorCode::None);
            self.SetPresses(self.second, SecondPresses);
            (void)EditorScriptScope::RefuseChange(self.registry, ErrorCode::Unsupported);
        },
    };
    const bool cases[] = {false, true};
    for (const bool fails : cases) {
        SystemAllocator allocator;
        PressBench bench(allocator);
        REQUIRE(bench.Start());
        REQUIRE(bench.OnClear(bench.first, actions[fails ? 1 : 0]));
        const ButtonPressResult pressed = bench.Press("Clear", bench.first);
        CHECK(pressed.command.IsSuccess() == !fails);
        CHECK(pressed.reverted);
        if (!fails) {
            CHECK(bench.Presses(bench.second) == SecondPresses);
            REQUIRE(bench.History().UndoCount() == 1);
            REQUIRE(bench.History().Undo());
            CHECK(bench.Untouched());
            REQUIRE(bench.History().Redo());
            CHECK(bench.Presses(bench.first) == 0);
            CHECK(bench.Presses(bench.second) == SecondPresses);
            REQUIRE(bench.History().Undo());
        }

        CHECK(bench.Untouched());
        CHECK(bench.History().UndoCount() == 0);
        CHECK(!bench.Dirty(ButtonPackage));
    }
}

// 실패한 누르기의 패키지는 누르기 전 상태로 돌아간다. 그 상태를 아는 것이 읽기만 해 버려지는
// 사본이든, 기록된 편집뿐이든 같다. 누르기 전에 dirty였으면 dirty로 남는다.
TEST(PressButton_FirstPackageStateIsKept) {
    // 새로 만든(뜨지 않는) 객체의 편집이 패키지를 dirty로 만든 뒤 second를 처음 빌린다.
    static constexpr auto EditThenBorrow = [](PressBench& self) noexcept {
        auto made = self.registry.NewObject<EditorButtonTarget>(self.access,
                                                                TypeIdOf<EditorButtonTarget>());
        if (made) {
            self.madeRoot = Move(made.Value());
            CHECK(self.tracker.Assign(self.madeRoot.Handle(), TestPackageId(ButtonPackage)));
            CHECK(self.EditPresses(self.madeRoot.Handle(), 9) == ErrorCode::None);
        }

        CHECK(self.Dirty(ButtonPackage));
        self.SetPresses(self.second, 40);
        (void)EditorScriptScope::RefuseChange(self.registry, ErrorCode::Unsupported);
    };
    const PressBench::Action actions[] = {
        [](PressBench& self) noexcept {
            (void)self.NestCount();
            EditThenBorrow(self);
        },
        [](PressBench& self) noexcept { EditThenBorrow(self); },
    };
    const bool states[] = {false, true};
    for (const PressBench::Action action : actions) {
        for (const bool dirty : states) {
            SystemAllocator allocator;
            PressBench bench(allocator);
            REQUIRE(bench.Start());
            REQUIRE(bench.tracker.Assign(bench.nest, TestPackageId(ButtonPackage)));
            bench.tracker.SetDirty(TestPackageId(ButtonPackage), dirty);
            REQUIRE(bench.OnClear(bench.outside, action));
            const ButtonPressResult pressed = bench.Press("Clear", bench.outside);
            CHECK(pressed.command.error == ErrorCode::Unsupported && pressed.reverted);
            CHECK(bench.Untouched());
            CHECK(bench.Dirty(ButtonPackage) == dirty);
        }
    }
}

// 함수가 부른 쪽의 대상 목록을 바꿔도 처음 받은 객체를 누른다(선택 목록을 그대로 넘기는 경우).
TEST(PressButton_TargetsAreCopied) {
    SystemAllocator allocator;
    PressBench bench(allocator);
    REQUIRE(bench.Start());
    ObjectHandle targets[] = {bench.first, bench.second};
    bench.sharedTargets = targets;
    REQUIRE(bench.OnClear(
        bench.first, [](PressBench& self) noexcept { self.sharedTargets[1] = ObjectHandle{}; }));
    const ButtonPressResult pressed = bench.Press("Clear", targets);
    CHECK(pressed.command.IsSuccess() && pressed.changedObjects == 2);
    CHECK(bench.Presses(bench.first) == 0 && bench.Presses(bench.second) == 0);
}

// 함수가 놓은 참조의 대상은 기록이 붙잡는다: 다른 소유자가 없고 GC가 돌아도 undo가 되돌린다.
TEST(PressButton_RecordKeepsReferencedObjects) {
    SystemAllocator allocator;
    PressBench bench(allocator);
    REQUIRE(bench.Start());
    REQUIRE(bench.AddNest());
    REQUIRE(bench.OnClear(bench.first, [](PressBench& self) noexcept { self.ClearNests(); }));
    const ButtonPressResult pressed = bench.Press("Clear", bench.first);
    CHECK(pressed.command.IsSuccess() && pressed.changedObjects == 2);
    CHECK(bench.NestCount() == 0);
    CHECK(bench.Dirty(HolderPackage));
    bench.linkedRoot = RootRef<AssignTarget>{};
    for (int32 round = 0; round < 2; ++round) {
        REQUIRE(bench.registry.Collect(bench.access));
        REQUIRE(bench.History().Undo());
        CHECK(bench.NestCount() == 1);
        CHECK(bench.registry.Resolve<AssignTarget>(bench.access, bench.linked).IsOk());
        REQUIRE(bench.registry.Collect(bench.access));
        REQUIRE(bench.History().Redo());
        CHECK(bench.NestCount() == 0);
    }
}

// 함수가 만든 객체는 앞 값이 없어 기록하지 않는다. undo는 그 객체를 건드리지 않는다.
TEST(PressButton_CreatedObjectsAreNotRecorded) {
    SystemAllocator allocator;
    PressBench bench(allocator);
    REQUIRE(bench.Start());
    REQUIRE(bench.OnClear(bench.first, [](PressBench& self) noexcept {
        auto made = self.registry.NewObject<EditorButtonTarget>(self.access,
                                                                TypeIdOf<EditorButtonTarget>());
        if (made) {
            self.madeRoot = Move(made.Value());
            CHECK(self.tracker.Assign(self.madeRoot.Handle(), TestPackageId(HolderPackage)));
            self.SetPresses(self.madeRoot.Handle(), 9);
        }
    }));
    const ButtonPressResult pressed = bench.Press("Clear", bench.first);
    CHECK(pressed.command.IsSuccess() && pressed.changedObjects == 1);
    CHECK(bench.Presses(bench.madeRoot.Handle()) == 9);
    CHECK(!bench.Dirty(HolderPackage));
    REQUIRE(bench.History().Undo());
    CHECK(bench.Untouched());
    CHECK(bench.Presses(bench.madeRoot.Handle()) == 9);
}

// 함수가 없앤 객체의 기록은 뜬 필드를 모두 남긴다. 되살리지는 못하므로 undo가 그 객체의 실패로
// 알리고, 다른 객체는 되돌린다.
TEST(PressButton_DestroyedObjectKeepsItsFields) {
    SystemAllocator allocator;
    PressBench bench(allocator);
    REQUIRE(bench.Start());
    REQUIRE(bench.OnClear(bench.first, [](PressBench& self) noexcept {
        self.SetPresses(self.second, 70);
        CHECK(self.registry.RequestDestroy(self.access, self.second).IsOk());
    }));
    const ButtonPressResult pressed = bench.Press("Clear", bench.first);
    CHECK(pressed.command.IsSuccess() && pressed.changedObjects == 2);
    auto undone = bench.History().Undo();
    REQUIRE(undone);
    CHECK(undone.Value().objects.failed + undone.Value().skipped == 1);
    CHECK(bench.Presses(bench.first) == FirstPresses);
}

// 뒤 객체에서 실패하면 앞 객체의 값까지 모두 되돌리고 기록을 남기지 않는다. 함수가 돌려준 오류는
// 끝까지 돈 호출의 실패다.
TEST(PressButton_FailureRevertsEveryObject) {
    SystemAllocator allocator;
    PressBench bench(allocator);
    REQUIRE(bench.Start());
    REQUIRE(bench.OnClear(bench.second, [](PressBench& self) noexcept {
        CHECK(self.EditPresses(self.first, 33) == ErrorCode::None);
        self.SetPresses(self.second, 44);
        (void)EditorScriptScope::RefuseChange(self.registry, ErrorCode::Unsupported);
    }));
    const ObjectHandle targets[] = {bench.first, bench.second};
    const ButtonPressResult refused = bench.Press("Clear", targets);
    CHECK(refused.command.status == CommandStatus::Failed);
    CHECK(refused.command.error == ErrorCode::Unsupported);
    CHECK(refused.command.targetIndex == 1);
    CHECK(!refused.finished && refused.reverted);
    CHECK(refused.failure == ButtonPressFailure::Stopped);
    CHECK(bench.Untouched());
    CHECK(bench.History().UndoCount() == 0 && bench.History().RedoCount() == 0);
    CHECK(!bench.Dirty(ButtonPackage));

    bench.SetPresses(bench.first, 0);
    const ButtonPressResult failed = bench.Press("Validate", bench.first);
    CHECK(failed.command.status == CommandStatus::Failed);
    CHECK(failed.command.error == ErrorCode::InvalidArgument);
    CHECK(failed.command.targetIndex == 0);
    CHECK(failed.finished && failed.reverted && failed.changedObjects == 0);
    CHECK(failed.failure == ButtonPressFailure::Returned);
    CHECK(bench.History().UndoCount() == 0);
}

// 고칠 수 없는 패키지: 대상이면 함수를 부르지 않고, 함수가 다른 객체를 고쳤으면 되돌린다. 읽기만
// 하는 것은 된다.
TEST(PressButton_ReadOnlyPackage) {
    SystemAllocator allocator;
    PressBench bench(allocator);
    REQUIRE(bench.Start());
    bench.tracker.SetReadOnly(TestPackageId(ButtonPackage), true);
    const ButtonPressResult direct = bench.Press("Rebuild", bench.first);
    CHECK(direct.command.status == CommandStatus::Failed);
    CHECK(direct.command.error == ErrorCode::PermissionDenied);
    CHECK(!direct.finished && direct.reverted && direct.changedObjects == 0);
    CHECK(direct.failure == ButtonPressFailure::Stopped);
    CHECK(bench.Untouched());

    bench.tracker.SetReadOnly(TestPackageId(ButtonPackage), false);
    bench.tracker.SetReadOnly(TestPackageId(HolderPackage), true);
    REQUIRE(bench.AddNest());
    REQUIRE(bench.OnClear(bench.first, [](PressBench& self) noexcept { self.ClearNests(); }));
    const ButtonPressResult indirect = bench.Press("Clear", bench.first);
    CHECK(indirect.command.status == CommandStatus::Failed);
    CHECK(indirect.command.error == ErrorCode::PermissionDenied);
    CHECK(indirect.finished && indirect.reverted);
    CHECK(indirect.failure == ButtonPressFailure::Record);
    CHECK(bench.Untouched());
    CHECK(bench.NestCount() == 1);
    CHECK(!bench.Dirty(HolderPackage));

    REQUIRE(bench.OnClear(bench.first, [](PressBench& self) noexcept { (void)self.NestCount(); }));
    CHECK(bench.Press("Clear", bench.first).command.IsSuccess());
    CHECK(bench.Presses(bench.first) == 0);
}

// 어느 패키지에도 없는 객체는 저장되지 않으므로 기록하지 않는다. 누르기는 성공이고 값은 남는다.
TEST(PressButton_ObjectOutsidePackagesIsNotRecorded) {
    SystemAllocator allocator;
    PressBench bench(allocator);
    REQUIRE(bench.Start());
    const ButtonPressResult pressed = bench.Press("Rebuild", bench.outside);
    CHECK(pressed.command.IsSuccess() && pressed.changedObjects == 0);
    CHECK(bench.Presses(bench.outside) == OutsidePresses + 1);
    CHECK(bench.History().UndoCount() == 0);

    // 추적기가 없으면 패키지를 알 수 없으므로 모두 기록한다.
    bench.History().SetPackageTracker(nullptr);
    CHECK(bench.Press("Rebuild", bench.outside).changedObjects == 1);
    REQUIRE(bench.History().UndoCount() == 1);
    REQUIRE(bench.History().Undo());
    CHECK(bench.Presses(bench.outside) == OutsidePresses + 1);
}

// 통째로 뜰 수 없는 객체는 읽기만 하면 막지 않는다. 바꿨으면 실패이고, 그 객체의 값은 되돌릴 수
// 없으므로 온전히 되돌렸다고 하지 않는다. 뜬 객체는 되돌린다.
TEST(PressButton_UncapturableObject) {
    SystemAllocator allocator;
    PressBench bench(allocator);
    REQUIRE(bench.Start());
    REQUIRE(bench.OnClear(bench.first, [](PressBench& self) noexcept { (void)self.Count(); }));
    const ButtonPressResult read = bench.Press("Clear", bench.first);
    CHECK(read.command.IsSuccess() && read.changedObjects == 1);
    REQUIRE(bench.History().Undo());
    CHECK(bench.Untouched());

    REQUIRE(bench.OnClear(bench.first, [](PressBench& self) noexcept { self.SetCount(8); }));
    const ButtonPressResult changed = bench.Press("Clear", bench.first);
    CHECK(changed.command.status == CommandStatus::Failed);
    CHECK(changed.command.error == ErrorCode::Unsupported);
    CHECK(changed.finished && !changed.reverted);
    CHECK(changed.failure == ButtonPressFailure::Record);
    CHECK(bench.Untouched());
    CHECK(bench.Count() == 8);
    CHECK(bench.Dirty(HolderPackage));

    // 바꾸기 전에 알리는 함수는 바꾸기 전에 멈춘다.
    bench.SetCount(HolderCount);
    REQUIRE(bench.OnClear(bench.first, [](PressBench& self) noexcept {
        if (EditorScriptScope::NoteWrite(self.registry, self.holder)) {
            self.SetCount(8);
        }
    }));
    const ButtonPressResult stopped = bench.Press("Clear", bench.first);
    CHECK(stopped.command.error == ErrorCode::Unsupported);
    CHECK(!stopped.finished && stopped.reverted);
    CHECK(bench.Untouched());
    CHECK(bench.Count() == HolderCount);
}

// 함수가 누르기의 Transaction을 스스로 닫거나 취소하려 하면 거절하고 누르기를 실패로 되돌린다.
TEST(PressButton_FunctionClosesTheTransaction) {
    const PressBench::Action closers[] = {
        [](PressBench& self) noexcept {
            self.SetPresses(self.second, 70);
            CHECK(ErrorOf(self.History().End(self.History().OpenId())) == ErrorCode::Busy);
        },
        // 기록된 편집이 있어도 누르기 도중의 값이 실행 취소 항목으로 남지 않는다.
        [](PressBench& self) noexcept {
            self.SetPresses(self.second, 70);
            CHECK(self.EditPresses(self.second, 80) == ErrorCode::None);
            CHECK(ErrorOf(self.History().End(self.History().OpenId())) == ErrorCode::Busy);
            // 여전히 열려 있으므로 누르기와 실행 취소를 겹쳐 부를 수 없다.
            const ButtonPressResult nested = self.Press("Rebuild", self.second);
            CHECK(nested.command.issue == CommandIssue::Busy);
            CHECK(ErrorOf(self.History().Undo()) == ErrorCode::Busy);
        },
        [](PressBench& self) noexcept {
            self.SetPresses(self.second, 70);
            CHECK(ErrorOf(self.History().Cancel(self.History().OpenId())) == ErrorCode::Busy);
        },
        // 겹쳐 연 범위의 취소도 누르기의 Transaction을 없애는 것이라 거절한다. 범위는 닫힌다.
        [](PressBench& self) noexcept {
            TransactionScope scope(self.History(), "Inner");
            CHECK(self.EditPresses(self.second, 70) == ErrorCode::None);
            CHECK(ErrorOf(scope.Cancel()) == ErrorCode::Busy);
        },
        // 닫지 못한 채 새로 연 것은 겹친 범위다.
        [](PressBench& self) noexcept {
            CHECK(ErrorOf(self.History().End(self.History().OpenId())) == ErrorCode::Busy);
            CHECK(self.History().Begin("Another").IsOk());
            CHECK(self.EditPresses(self.second, 70) == ErrorCode::None);
        },
    };
    for (const PressBench::Action closer : closers) {
        SystemAllocator allocator;
        PressBench bench(allocator);
        REQUIRE(bench.Start());
        REQUIRE(bench.OnClear(bench.first, closer));
        const ButtonPressResult pressed = bench.Press("Clear", bench.first);
        CHECK(pressed.command.status == CommandStatus::Failed);
        CHECK(pressed.command.error == ErrorCode::Busy);
        CHECK(pressed.failure == ButtonPressFailure::OpenEdit);
        CHECK(pressed.finished && pressed.reverted);
        CHECK(bench.Untouched());
        CHECK(!bench.Dirty(ButtonPackage));
        CHECK(bench.History().UndoCount() == 0);
        // 기록부는 그대로 쓸 수 있다.
        CHECK(bench.Press("Rebuild", bench.first).command.IsSuccess());
        CHECK(bench.History().UndoCount() == 1);
    }
}

// 함수가 겹쳐 연 범위를 닫지 않으면 실패이고 모두 닫고 되돌린다.
TEST(PressButton_LeakedScopeIsClosed) {
    SystemAllocator allocator;
    PressBench bench(allocator);
    REQUIRE(bench.Start());
    REQUIRE(bench.OnClear(bench.first, [](PressBench& self) noexcept {
        CHECK(self.History().Begin("Inner").IsOk());
        CHECK(self.EditPresses(self.second, 70) == ErrorCode::None);
    }));
    const ButtonPressResult pressed = bench.Press("Clear", bench.first);
    CHECK(pressed.command.error == ErrorCode::Busy);
    CHECK(pressed.failure == ButtonPressFailure::OpenEdit);
    CHECK(pressed.reverted);
    CHECK(bench.Untouched());
    CHECK(!bench.Dirty(ButtonPackage));
    CHECK(bench.History().UndoCount() == 0);
}

// 함수가 끌기를 열어 두면 되돌릴 수 없다: 실패이고 되돌리지 못했다고 알리며, Transaction은 열어
// 두지 않는다. 끌기를 닫은 뒤에는 다시 누를 수 있다.
TEST(PressButton_LeakedInteractiveEditIsReported) {
    SystemAllocator allocator;
    PressBench bench(allocator);
    REQUIRE(bench.Start());
    REQUIRE(bench.OnClear(bench.first, [](PressBench& self) noexcept {
        const ObjectHandle objects[] = {self.second};
        const EditItem items[] = {{self.pressesPath.View()}};
        auto begun =
            InteractiveEdit::Begin(self.registry, self.access, {objects, items, EditOrigin::Tool});
        CHECK(begun.IsOk());
        if (begun) {
            self.drag = Move(begun.Value());
        }
    }));
    const ButtonPressResult pressed = bench.Press("Clear", bench.first);
    CHECK(pressed.command.status == CommandStatus::Failed);
    CHECK(pressed.command.error == ErrorCode::Busy);
    CHECK(pressed.failure == ButtonPressFailure::OpenEdit);
    CHECK(!pressed.reverted);
    CHECK(bench.History().Depth() == 0);
    // 되돌리지 못한 값이 말없이 사라지지 않게 dirty로 남는다.
    CHECK(bench.Presses(bench.first) == 0);
    CHECK(bench.Dirty(ButtonPackage));

    REQUIRE(bench.drag.IsActive());
    CHECK(bench.drag.Cancel().IsOk());
    const int32 before = bench.Presses(bench.first);
    CHECK(bench.Press("Rebuild", bench.first).command.IsSuccess());
    CHECK(bench.Presses(bench.first) == before + 1);
}

// 거부는 함수를 부르지 않는다: 모르는 문서, 읽기 전용 문서, 대상 없음, 문서 밖 대상, 열린
// Transaction, 다른 revision. 버튼이 아닌 함수는 NotFound 실패다.
TEST(PressButton_Rejects) {
    SystemAllocator allocator;
    PressBench bench(allocator);
    REQUIRE(bench.Start());
    const ObjectHandle targets[] = {bench.first};
    const Guid rebuild = ButtonId("Rebuild");
    const auto issueOf = [&](const CommandHeader& header,
                             Span<const ObjectHandle> objects) noexcept {
        const ButtonPressResult pressed = bench.commands.PressButton(header, objects, rebuild);
        CHECK(pressed.command.status == CommandStatus::Rejected);
        CHECK(pressed.reverted && pressed.changedObjects == 0);
        return pressed.command.issue;
    };
    CommandHeader unknown = bench.Header();
    unknown.document = DocumentId{};
    CHECK(issueOf(unknown, targets) == CommandIssue::UnknownDocument);
    CHECK(issueOf(bench.Header(), {}) == CommandIssue::NoTargets);
    bench.document.excluded = bench.first;
    CHECK(issueOf(bench.Header(), targets) == CommandIssue::NotInDocument);
    bench.document.excluded = ObjectHandle{};
    bench.document.SetReadOnly(true);
    CHECK(issueOf(bench.Header(), targets) == CommandIssue::ReadOnly);
    bench.document.SetReadOnly(false);
    {
        TransactionScope scope(bench.History(), "Outer");
        CHECK(issueOf(bench.Header(), targets) == CommandIssue::Busy);
        CHECK(bench.History().Depth() == 1);
    }

    {
        // 같은 Registry의 다른 버튼이 도는 중이다.
        AcceptWrites observer;
        EditorScriptScope running(bench.registry, observer);
        CHECK(issueOf(bench.Header(), targets) == CommandIssue::Busy);
    }

    CommandHeader late = bench.Header();
    late.expectedRevision = bench.document.Revision() + 1;
    CHECK(bench.commands.PressButton(late, targets, rebuild).command.status ==
          CommandStatus::Conflict);
    CHECK(bench.Untouched());

    const Guid missingButtons[] = {ButtonId("Plain"), Guid{}};
    for (const Guid& function : missingButtons) {
        const ButtonPressResult missing =
            bench.commands.PressButton(bench.Header(), targets, function);
        CHECK(missing.command.status == CommandStatus::Failed);
        CHECK(missing.command.error == ErrorCode::NotFound);
        CHECK(!missing.finished && missing.reverted);
    }

    CHECK(bench.Untouched());
    CHECK(bench.History().UndoCount() == 0);
}

// 할당이 어디서 실패해도 함수의 값과 기록이 어긋나지 않는다: 성공이면 undo가 되돌리고, 실패면 앞
// 값이다. 되돌리지 못했다고 알리는 것은 함수가 알리지 않고 고친 다른 객체를 뜨지 못한 때뿐이다.
TEST(PressButton_AllocationFailureKeepsValuesAndRecordsTogether) {
    const bool cases[] = {false, true};
    for (const bool touchesOther : cases) {
        SystemAllocator backing;
        test::NFailAllocator allocator(backing);
        PressBench bench(allocator);
        REQUIRE(bench.Start());
        if (touchesOther) {
            REQUIRE(bench.OnClear(
                bench.first, [](PressBench& self) noexcept { self.SetPresses(self.second, 70); }));
        }

        bool finished = false;
        uint32 failures = 0;
        for (uint64 attempt = 1; attempt <= MaxAttempts && !finished; ++attempt) {
            allocator.FailOnAttempt(attempt);
            const ButtonPressResult pressed = bench.Press("Clear", bench.first);
            finished = allocator.Attempts() < attempt;
            allocator.DisableFailure();
            CHECK(bench.History().Depth() == 0);
            if (pressed.command.IsSuccess()) {
                CHECK(pressed.changedObjects == (touchesOther ? 2u : 1u));
                REQUIRE(bench.History().UndoCount() == 1);
                REQUIRE(bench.History().Undo());
            } else {
                ++failures;
                CHECK(pressed.command.error == ErrorCode::OutOfMemory);
                CHECK(pressed.reverted || touchesOther);
                CHECK(bench.History().UndoCount() == 0);
                CHECK(bench.Presses(bench.first) == FirstPresses);
                if (!pressed.reverted) {
                    CHECK(bench.Dirty(ButtonPackage));
                    bench.SetPresses(bench.second, SecondPresses);
                    bench.tracker.SetDirty(TestPackageId(ButtonPackage), false);
                }
            }

            REQUIRE(bench.Untouched());
            CHECK(!bench.Dirty(ButtonPackage));
        }

        CHECK(finished);
        CHECK(failures > 0);
    }
}

// 뒤늦은 기록의 진입 검사: 열린 Transaction이 없거나 번호가 다르거나 확보한 구조 단계가 남았으면
// 뜬 값이 그대로 남는다.
TEST(RecordCaptured_RefusalsKeepTheCaptures) {
    SystemAllocator allocator;
    PressBench bench(allocator);
    REQUIRE(bench.Start());
    TransactionHistory& history = bench.History();
    ObjectCapture captures[2];
    REQUIRE(history.CaptureForRecord(bench.first, captures[0]));
    REQUIRE(!captures[0].IsEmpty());
    CHECK(ErrorOf(history.RecordCaptured(1, captures)) != ErrorCode::None);

    auto opened = history.Begin("Late");
    REQUIRE(opened);
    CHECK(ErrorOf(history.RecordCaptured(opened.Value() + 1, captures)) ==
          ErrorCode::InvalidArgument);
    REQUIRE(history.ReserveStructural());
    CHECK(ErrorOf(history.RecordCaptured(opened.Value(), captures)) == ErrorCode::Busy);
    history.CancelReservation(1);
    CHECK(captures[0].Object() == bench.first);
    CHECK(history.BoxCount() == 0 && !bench.Dirty(ButtonPackage));

    // 빈 것이 섞여 있어도 된다. 넣은 것은 빈다.
    bench.SetPresses(bench.first, 9);
    REQUIRE(history.RecordCaptured(opened.Value(), captures));
    CHECK(captures[0].IsEmpty());
    CHECK(bench.Dirty(ButtonPackage));
    REQUIRE(history.End(opened.Value()));
    REQUIRE(history.UndoCount() == 1);
    REQUIRE(history.Undo());
    CHECK(bench.Untouched());
}

// 붙잡은 Transaction은 놓을 때까지 끝나지 않는다. 겹친 범위는 열고 닫을 수 있다.
TEST(HoldOpen_RefusesClosingUntilReleased) {
    SystemAllocator allocator;
    PressBench bench(allocator);
    REQUIRE(bench.Start());
    TransactionHistory& history = bench.History();
    CHECK(ErrorOf(history.HoldOpen(1)) == ErrorCode::InvalidArgument);
    auto opened = history.Begin("Held");
    REQUIRE(opened);
    const uint64 id = opened.Value();
    CHECK(ErrorOf(history.HoldOpen(id + 1)) == ErrorCode::InvalidArgument);
    REQUIRE(history.HoldOpen(id));
    CHECK(ErrorOf(history.HoldOpen(id)) == ErrorCode::Busy);
    CHECK(!history.HoldRefused());
    {
        TransactionScope inner(history, "Inner");
        CHECK(ErrorOf(history.HoldOpen(id)) == ErrorCode::InvalidArgument);
    }

    CHECK(!history.HoldRefused());
    CHECK(history.Depth() == 1);
    CHECK(ErrorOf(history.End(id)) == ErrorCode::Busy);
    CHECK(history.HoldRefused());
    CHECK(ErrorOf(history.Cancel(id)) == ErrorCode::Busy);
    CHECK(history.OpenId() == id);
    history.ReleaseHold();
    CHECK(history.HoldRefused());
    CHECK(history.Cancel(id).IsOk());

    // 다음 붙잡기는 새로 센다.
    auto next = history.Begin("Next");
    REQUIRE(next);
    REQUIRE(history.HoldOpen(next.Value()));
    CHECK(!history.HoldRefused());
    history.ReleaseHold();
    REQUIRE(history.End(next.Value()));
}

// 뜬 값의 직접 되쓰기: 기록을 남기지 않고 앞 값과 앞 dirty로 돌아간다. 막히면 뜬 값이 남아 다시 할
// 수 있다.
TEST(RevertCaptured_WritesBackWithoutARecord) {
    SystemAllocator allocator;
    PressBench bench(allocator);
    REQUIRE(bench.Start());
    TransactionHistory& history = bench.History();
    ObjectCapture captures[3];
    REQUIRE(history.CaptureForRecord(bench.first, captures[0]));
    REQUIRE(history.CaptureForRecord(bench.second, captures[2]));
    bench.SetPresses(bench.first, 20);
    bench.SetPresses(bench.second, 30);
    {
        const ObjectHandle objects[] = {bench.outside};
        const EditItem items[] = {{bench.pressesPath.View()}};
        auto drag = InteractiveEdit::Begin(bench.registry, bench.access,
                                           {objects, items, EditOrigin::Tool});
        REQUIRE(drag);
        CHECK(ErrorOf(history.RevertCaptured(captures, "Blocked")) == ErrorCode::Busy);
        CHECK(!captures[0].IsEmpty() && !captures[2].IsEmpty());
        CHECK(drag.Value().Cancel().IsOk());
    }

    auto reverted = history.RevertCaptured(captures, "Reverted");
    REQUIRE(reverted);
    CHECK(reverted.Value().objects.failed == 0 && reverted.Value().skipped == 0);
    CHECK(captures[0].IsEmpty() && captures[2].IsEmpty());
    CHECK(bench.Untouched());
    CHECK(history.UndoCount() == 0 && history.RedoCount() == 0);
    CHECK(!bench.Dirty(ButtonPackage));
}

} // namespace press_button_tests_file
