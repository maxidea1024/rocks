#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <ReflectionTestFixtures/EditorButtonFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
#include <ReflectionTestFixtures/ScriptOverrideFixture.generated.h>
#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/EditorButtons.h>
#include <Object/EditorScriptScope.h>
#include <Object/FieldNotifications.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <SparksVm/VmSession.h>
#include <TestSupport/Test.h>
#include "ScriptRuntimeTestSupport.h"

// `@editorButton` 함수의 등록과 호출(Docs/Design/ScriptRuntime/55-EI13.ko.md 55.4절 EI13b1)
// 시험이다: 클래스 등록이 버튼 정보를 싣고, 상속·재정의한 버튼을 하나로 접으며, CallEditorButton이
// 가장 파생된 구현을 편집 호출 구간 안에서 부르고 실패·fault·부를 수 없는 상태를 갈라 돌려준다.
// reload는 버튼을 더하고 지운다.
using namespace rocks;
using namespace rocks::test::script_runtime;
using reflection_fixture::EditorButtonTarget;
using reflection_fixture::ScriptOverrideBase;
namespace script_editor_button_tests_file {

namespace {

constexpr usize ButtonSchemaBytes = 4096;

constexpr StringView ButtonSchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Error", "id": "53524553000000000000000000000001", "kind": "enum", "cases": [ "NotFound", "InvalidArgument", "LoadFailed", "SpawnFailed", "NotAuthority", "AlreadyTraveling", "ModuleUnloading", "Unsupported", "Busy", "Failed" ] },
{ "name": "Probe", "id": @{ScriptOverrideBase}, "kind": "object", "scriptExtensible": true, "fields": [
  { "name": "LastValue", "id": @{ScriptOverrideBase.lastValue}, "type": "int32", "access": "readWrite" } ] },
{ "name": "Rig", "id": @{EditorButtonTarget}, "kind": "object", "scriptExtensible": true, "functions": [
  { "name": "Rebuild", "id": @{EditorButtonTarget:Rebuild}, "overridable": true } ] }
] })";

constexpr StringView ButtonProgram = R"(open class Panel : Probe {
    var Count: int32 = 0;

    @editorButton fn Reset() {
        Count = 10;
    }

    @editorButton fn Check(): Result<void> {
        if (Count == 0) {
            return Error.Busy;
        }

        return;
    }

    @editorButton open fn Refresh() {
        Count = Count + 1;
    }

    @editorButton fn Divide() {
        Count = Math.Div(10, Count);
    }

    @editorButton fn Mark() {
        LastValue = 5;
    }

    fn Plain() {
        Count = 77;
    }
}

class Board : Panel {
    override fn Refresh() {
        Count = Count + 100;
    }

    @editorButton fn Apply() {
        Count = 7;
    }
}

class Relabel : Panel {
    @editorButton override fn Refresh() {
        Count = Count + 1000;
    }
}
)";

constexpr TypeId PanelType{0, 0x501};
constexpr TypeId BoardType{0, 0x502};
constexpr TypeId RelabelType{0, 0x503};
constexpr Guid CountId{0, 0x511};
constexpr Guid ResetId{0, 0x521};
constexpr Guid CheckId{0, 0x522};
constexpr Guid RefreshId{0, 0x523};
constexpr Guid DivideId{0, 0x524};
constexpr Guid MarkId{0, 0x525};
constexpr Guid ApplyId{0, 0x526};
constexpr Guid RelabelRefreshId{0, 0x527};
constexpr Guid UnknownId{0, 0x5ff};

constexpr StringView ButtonManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Panel", "id": "00000000000000000000000000000501", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Board", "id": "00000000000000000000000000000502", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Relabel", "id": "00000000000000000000000000000503", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Panel.Count", "id": "00000000000000000000000000000511", "aliases": [], "retired": false },
{ "kind": "function", "name": "Game/Main.Panel.Reset", "id": "00000000000000000000000000000521", "aliases": [], "retired": false },
{ "kind": "function", "name": "Game/Main.Panel.Check", "id": "00000000000000000000000000000522", "aliases": [], "retired": false },
{ "kind": "function", "name": "Game/Main.Panel.Refresh", "id": "00000000000000000000000000000523", "aliases": [], "retired": false },
{ "kind": "function", "name": "Game/Main.Panel.Divide", "id": "00000000000000000000000000000524", "aliases": [], "retired": false },
{ "kind": "function", "name": "Game/Main.Panel.Mark", "id": "00000000000000000000000000000525", "aliases": [], "retired": false },
{ "kind": "function", "name": "Game/Main.Board.Apply", "id": "00000000000000000000000000000526", "aliases": [], "retired": false },
{ "kind": "function", "name": "Game/Main.Relabel.Refresh", "id": "00000000000000000000000000000527", "aliases": [], "retired": false },
{ "kind": "function", "name": "Game/Main.Board.Refresh", "id": "00000000000000000000000000000528", "aliases": [], "retired": false }
] })json";

// C++이 선언한 버튼 Rebuild의 재정의다(표시를 다시 달지 않는다).
constexpr StringView RigProgram = R"(class Broken : Rig {
    var Zero: int32 = 0;

    override fn Rebuild() {
        Zero = Math.Div(10, Zero);
    }
}

class Twice : Rig {
    override fn Rebuild() {
        base.Rebuild();
        base.Rebuild();
    }
}
)";

constexpr TypeId BrokenRigType{0, 0x504};
constexpr TypeId TwiceRigType{0, 0x505};

constexpr StringView RigManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Broken", "id": "00000000000000000000000000000504", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Twice", "id": "00000000000000000000000000000505", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Broken.Zero", "id": "00000000000000000000000000000512", "aliases": [], "retired": false }
] })json";

// reload 시험의 프로그램이다. V2는 본문만, V3은 버튼 하나를 더하고, V4는 Reset의 표시를 지운다.
constexpr StringView ReloadV1 = R"(class Panel : Probe {
    var Count: int32 = 0;

    @editorButton fn Reset() {
        Count = 10;
    }
}
)";

constexpr StringView ReloadV2 = R"(class Panel : Probe {
    var Count: int32 = 0;

    @editorButton fn Reset() {
        Count = 20;
    }
}
)";

constexpr StringView ReloadV3 = R"(class Panel : Probe {
    var Count: int32 = 0;

    @editorButton fn Reset() {
        Count = 30;
    }

    @editorButton fn Mark() {
        Count = 31;
    }
}
)";

constexpr StringView ReloadV4 = R"(class Panel : Probe {
    var Count: int32 = 0;

    fn Reset() {
        Count = 40;
    }

    @editorButton fn Mark() {
        Count = 41;
    }
}
)";

// Reset의 ID가 아직 없는 manifest다.
constexpr StringView PendingManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Panel", "id": "00000000000000000000000000000501", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Panel.Count", "id": "00000000000000000000000000000511", "aliases": [], "retired": false }
] })json";

// 타입 등록과 binding schema다(ButtonBench보다 오래 산다).
struct ButtonStage {
    explicit ButtonStage(Allocator& allocator) noexcept
        : types(allocator), registration(types, allocator), schema(allocator) {
    }

    ~ButtonStage() noexcept {
        static_cast<void>(registration.Unregister());
        static_cast<void>(types.Shutdown());
    }

    ButtonStage(const ButtonStage&) = delete;
    ButtonStage& operator=(const ButtonStage&) = delete;

    bool Prepare() noexcept {
        return generated::ReflectionTestFixtures::RegisterModuleTypes(registration) &&
               ExpandSchema(types, {}, ButtonSchemaText, schema);
    }

    TypeRegistry types;
    ModuleRegistration registration;
    StringBuilder<ButtonSchemaBytes> schema;
};

// 컴파일한 모듈 하나다(ButtonBench보다 오래 산다).
struct ButtonModule {
    ButtonModule(Allocator& allocator, ButtonStage& stage, StringView program,
                 StringView manifest = ButtonManifest) noexcept
        : compiled(allocator),
          module(compiled.Build(stage.schema.View(), program, "Main.spark", manifest)) {
        if (module == nullptr) {
            static_cast<void>(FailWith("compile", compiled.FirstDiagnostic()));
        }
    }

    Compiled compiled;
    const sparks::BytecodeModule* module;
};

// 편집 World 모드의 Registry·runtime 한 벌이다(소멸 때 종료 순서 — 객체 회수, 타입 해제).
struct ButtonBench {
    ButtonBench(Allocator& allocator, ButtonStage& owner) noexcept
        : memory(allocator), stage(owner), registry(allocator, owner.types, {0x5342, 1}),
          access(registry.OwnerAccess()), runtime(allocator, registry, access), reason(allocator) {
    }

    ~ButtonBench() noexcept {
        static_cast<void>(registry.Shutdown(access));
        static_cast<void>(runtime.UnregisterClasses());
    }

    ButtonBench(const ButtonBench&) = delete;
    ButtonBench& operator=(const ButtonBench&) = delete;

    Result<void> Register(const ButtonModule& program) noexcept {
        auto linked = runtime.AddModule(*program.module, reason);
        if (!linked) {
            return Result<void>::Failure(linked.Error());
        }

        return runtime.RegisterClasses(*linked.Value(), reason);
    }

    // 클래스를 등록하고 편집 World 모드로 바꾼다.
    bool Start(const ButtonModule& program) noexcept {
        if (!Register(program)) {
            return FailWith("register", reason.View());
        }

        runtime.SetEditMode(ScriptEditMode::World);
        return true;
    }

    bool Make(TypeId type, RootRef<ScriptOverrideBase>& root) noexcept {
        auto created = registry.NewObject<ScriptOverrideBase>(access, type);
        if (!created) {
            return FailWith("make", ErrorCodeName(created.Error()));
        }

        root = Move(created.Value());
        return true;
    }

    EditorButtonOutcome Press(const RootRef<ScriptOverrideBase>& root, Guid button) noexcept {
        return CallEditorButton(registry, access, root.Handle(), button);
    }

    // Count 필드의 값이다(읽을 수 없으면 -1).
    int64 Count(const RootRef<ScriptOverrideBase>& root) noexcept {
        FieldValue value(memory);
        const PathStep step{CountId};
        auto read = PathRead(registry, access, root.Handle(),
                             PropertyPath{Span<const PathStep>(&step, 1)}, value);
        return read ? value.signedInteger : -1;
    }

    Result<ScriptReloadReport> Reload(const ButtonModule& program) noexcept {
        reason.Clear();
        const sparks::BytecodeModule* const modules[] = {program.module};
        return runtime.ReloadModules(modules, sparks::VmReloadExecutions::Cancel, reason);
    }

    Allocator& memory;
    ButtonStage& stage;
    ObjectRegistry registry;
    ObjectAccessContext access;
    ScriptRuntime runtime;
    StringBuilder<256> reason;
};

// type의 버튼 이름을 쉼표로 이은 글이다(모으기에 실패하면 "failed").
bool ButtonsAre(TypeRegistry& types, TypeId type, StringView expected) noexcept {
    SystemAllocator allocator;
    Array<EditorButton> buttons(allocator);
    if (auto collected = CollectEditorButtons(types, type, buttons); !collected) {
        return FailWith("collect", ErrorCodeName(collected.Error()));
    }

    StringBuilder<256> names(allocator);
    for (const EditorButton& button : buttons) {
        names.Append(names.View().IsEmpty() ? StringView() : StringView(","))
            .Append(StringView(button.meta->name.Data(), button.meta->name.Size()));
    }

    return names.View() == expected || FailWith("buttons", names.View());
}

// type이 보이는 name 버튼의 함수 ID다(없으면 빈 ID).
Guid ButtonFunction(TypeRegistry& types, TypeId type, StringView name) noexcept {
    SystemAllocator allocator;
    Array<EditorButton> buttons(allocator);
    if (CollectEditorButtons(types, type, buttons)) {
        for (const EditorButton& button : buttons) {
            if (StringView(button.meta->name.Data(), button.meta->name.Size()) == name) {
                return button.meta->function;
            }
        }
    }

    return Guid{};
}

int32 PressesOf(ButtonBench& bench, ObjectHandle rig) noexcept {
    auto borrow = bench.registry.Resolve<EditorButtonTarget>(bench.access, rig);
    if (!borrow) {
        return -1;
    }

    auto target = borrow.Value().Get();
    return target ? target.Value()->presses : -1;
}

bool Finished(const EditorButtonOutcome& outcome, ErrorCode error) noexcept {
    return outcome.finished && outcome.error == error;
}

bool Refused(const EditorButtonOutcome& outcome, ErrorCode error) noexcept {
    return !outcome.finished && outcome.error == error;
}

} // namespace

// 등록이 표시한 함수만 버튼으로 싣고, 파생 클래스는 물려받은 버튼을 이름 순으로 함께 보인다. 표시를
// 다시 단 재정의는 파생의 ID 하나로 접힌다. 엔진 기반만의 타입은 버튼이 없다.
TEST(ScriptEditorButton_RegistersAndCollects) {
    SystemAllocator allocator;
    ButtonStage stage(allocator);
    REQUIRE(stage.Prepare());
    ButtonModule program(allocator, stage, ButtonProgram);
    REQUIRE(program.module != nullptr);
    ButtonBench bench(allocator, stage);
    REQUIRE(bench.Start(program));
    CHECK(ButtonsAre(stage.types, PanelType, "Check,Divide,Mark,Refresh,Reset"));
    CHECK(ButtonsAre(stage.types, BoardType, "Apply,Check,Divide,Mark,Refresh,Reset"));
    CHECK(ButtonsAre(stage.types, RelabelType, "Check,Divide,Mark,Refresh,Reset"));
    CHECK(ButtonsAre(stage.types, TypeIdOf<ScriptOverrideBase>(), ""));
    CHECK(ButtonFunction(stage.types, PanelType, "Reset") == ResetId);
    CHECK(ButtonFunction(stage.types, BoardType, "Refresh") == RefreshId);
    CHECK(ButtonFunction(stage.types, RelabelType, "Refresh") == RelabelRefreshId);

    Array<EditorButton> buttons(allocator);
    REQUIRE(CollectEditorButtons(stage.types, PanelType, buttons));
    for (const EditorButton& button : buttons) {
        CHECK(button.meta->displayName.Size() == 0);
        CHECK(StringView(button.meta->category.Data(), button.meta->category.Size()) == "Default");
        CHECK(button.owner.Id() == PanelType);
    }

    CHECK(CollectEditorButtons(stage.types, TypeId{0, 0x5fe}, buttons).Error() ==
          ErrorCode::NotFound);
    CHECK(buttons.IsEmpty());
}

// 편집 World에서 버튼만 스크립트를 돌린다: 물려받은 함수, 재정의(어느 클래스의 ID로 눌러도 가장
// 파생된 구현), 엔진 필드 쓰기. 구간은 호출이 끝나면 닫힌다.
TEST(ScriptEditorButton_CallsMostDerived) {
    SystemAllocator allocator;
    ButtonStage stage(allocator);
    REQUIRE(stage.Prepare());
    ButtonModule program(allocator, stage, ButtonProgram);
    REQUIRE(program.module != nullptr);
    ButtonBench bench(allocator, stage);
    REQUIRE(bench.Start(program));
    RootRef<ScriptOverrideBase> panel;
    RootRef<ScriptOverrideBase> board;
    RootRef<ScriptOverrideBase> relabel;
    REQUIRE(bench.Make(PanelType, panel) && bench.Make(BoardType, board) &&
            bench.Make(RelabelType, relabel));

    CHECK(bench.Press(panel, ResetId).Succeeded());
    CHECK(bench.Count(panel) == 10);
    CHECK(bench.Press(panel, RefreshId).Succeeded());
    CHECK(bench.Count(panel) == 11);
    CHECK(!bench.registry.InEditorScriptScope());

    CHECK(bench.Press(board, ApplyId).Succeeded());
    CHECK(bench.Count(board) == 7);
    CHECK(bench.Press(board, RefreshId).Succeeded());
    CHECK(bench.Count(board) == 107);
    CHECK(bench.Press(board, ResetId).Succeeded());
    CHECK(bench.Count(board) == 10);

    CHECK(bench.Press(relabel, RelabelRefreshId).Succeeded());
    CHECK(bench.Press(relabel, RefreshId).Succeeded());
    CHECK(bench.Count(relabel) == 2000);

    CHECK(bench.Press(panel, MarkId).Succeeded());
    auto borrow = bench.registry.Resolve<ScriptOverrideBase>(bench.access, panel.Handle());
    REQUIRE(borrow);
    auto target = borrow.Value().Get();
    REQUIRE(target);
    CHECK(target.Value()->lastValue == 5);
}

// 함수의 실패는 끝난 호출의 오류이고, fault는 끝나지 못한 호출이다. 버튼이 아닌 함수와 다른
// 클래스의 버튼은 찾지 못한다.
TEST(ScriptEditorButton_SeparatesFailures) {
    SystemAllocator allocator;
    ButtonStage stage(allocator);
    REQUIRE(stage.Prepare());
    ButtonModule program(allocator, stage, ButtonProgram);
    REQUIRE(program.module != nullptr);
    ButtonBench bench(allocator, stage);
    REQUIRE(bench.Start(program));
    RootRef<ScriptOverrideBase> panel;
    REQUIRE(bench.Make(PanelType, panel));

    CHECK(Finished(bench.Press(panel, CheckId), ErrorCode::Busy));
    CHECK(Refused(bench.Press(panel, DivideId), ErrorCode::DependencyFailed));
    REQUIRE(bench.runtime.Session().Faults().Size() == 1);
    CHECK(bench.Press(panel, ResetId).Succeeded());
    CHECK(Finished(bench.Press(panel, CheckId), ErrorCode::None));
    CHECK(bench.Press(panel, DivideId).Succeeded());
    CHECK(bench.Count(panel) == 1);

    CHECK(Refused(bench.Press(panel, ApplyId), ErrorCode::NotFound));
    CHECK(Refused(bench.Press(panel, UnknownId), ErrorCode::NotFound));
    CHECK(Refused(bench.Press(panel, Guid{}), ErrorCode::NotFound));
    CHECK(bench.Count(panel) == 1);
    const ObjectHandle dead{};
    CHECK(!CallEditorButton(bench.registry, bench.access, dead, ResetId).finished);
}

// C++이 선언한 버튼을 스크립트가 재정의하면 표시를 다시 달지 않아도 버튼이 남고 재정의가 돈다.
// 재정의의 fault는 끝나지 못한 호출이며 C++ 구현이 대신 돌지 않는다. 임시 Registry면
// WrongContext다.
TEST(ScriptEditorButton_OverridesNativeButton) {
    SystemAllocator allocator;
    ButtonStage stage(allocator);
    REQUIRE(stage.Prepare());
    ButtonModule program(allocator, stage, RigProgram, RigManifest);
    REQUIRE(program.module != nullptr);
    ButtonBench bench(allocator, stage);
    REQUIRE(bench.Start(program));
    const Guid rebuild = ButtonFunction(stage.types, TypeIdOf<EditorButtonTarget>(), "Rebuild");
    REQUIRE(rebuild != Guid{});
    CHECK(ButtonFunction(stage.types, TwiceRigType, "Rebuild") == rebuild);
    auto twice = bench.registry.NewObject<EditorButtonTarget>(bench.access, TwiceRigType);
    auto broken = bench.registry.NewObject<EditorButtonTarget>(bench.access, BrokenRigType);
    REQUIRE(twice && broken);
    const ObjectHandle first = twice.Value().Handle();
    const ObjectHandle second = broken.Value().Handle();

    CHECK(CallEditorButton(bench.registry, bench.access, first, rebuild).Succeeded());
    CHECK(PressesOf(bench, first) == 2);
    CHECK(Refused(CallEditorButton(bench.registry, bench.access, second, rebuild),
                  ErrorCode::DependencyFailed));
    CHECK(PressesOf(bench, second) == 0);
    CHECK(bench.runtime.Session().Faults().Size() == 1);

    bench.runtime.SetEditMode(ScriptEditMode::Detached);
    CHECK(Refused(CallEditorButton(bench.registry, bench.access, first, rebuild),
                  ErrorCode::WrongContext));
    CHECK(PressesOf(bench, first) == 2);
}

// 스크립트가 도는 중(필드 통지 안)에 누르면 Busy, 임시 Registry면 WrongContext, 수명이 끝난
// 객체(instance 없음)면 NotReady다. 게임 모드에서는 그대로 돈다.
TEST(ScriptEditorButton_RefusesWrongStates) {
    SystemAllocator allocator;
    ButtonStage stage(allocator);
    REQUIRE(stage.Prepare());
    ButtonModule program(allocator, stage, ButtonProgram);
    REQUIRE(program.module != nullptr);
    ButtonBench bench(allocator, stage);
    REQUIRE(bench.Start(program));
    RootRef<ScriptOverrideBase> panel;
    REQUIRE(bench.Make(PanelType, panel));
    Guid lastValueId{};
    {
        auto lease = stage.types.Acquire(TypeIdOf<ScriptOverrideBase>());
        REQUIRE(lease);
        for (const FieldSchema& field : lease.Value().Schema().fields) {
            if (StringView(field.name.Data(), field.name.Size()) == "lastValue") {
                lastValueId = field.id;
            }
        }
    }

    REQUIRE(lastValueId != Guid{});
    uint32 inside = 0;
    EditorButtonOutcome nested{};
    auto subscribed = bench.registry.TrySubscribe(
        bench.access, panel.Handle(), NotifyTarget{lastValueId},
        FieldChangeDelegate::CreateLambda([&](ObjectHandle, Guid) noexcept {
            if (bench.runtime.Session().Running()) {
                ++inside;
                nested = CallEditorButton(bench.registry, bench.access, panel.Handle(), ResetId);
            }
        }));
    REQUIRE(subscribed);
    CHECK(bench.Press(panel, MarkId).Succeeded());
    CHECK(inside == 1);
    CHECK(Refused(nested, ErrorCode::Busy));
    CHECK(bench.Count(panel) == 0);

    bench.runtime.SetEditMode(ScriptEditMode::Detached);
    CHECK(Refused(bench.Press(panel, ResetId), ErrorCode::WrongContext));
    CHECK(bench.Count(panel) == 0);
    bench.runtime.SetEditMode(ScriptEditMode::None);
    CHECK(bench.Press(panel, ResetId).Succeeded());
    CHECK(bench.Count(panel) == 10);

    bench.runtime.SetEditMode(ScriptEditMode::World);
    {
        auto lease = stage.types.Acquire(PanelType);
        REQUIRE(lease);
        const RuntimeExternalInstanceOps& ops = lease.Value().Ops().externalInstance;
        REQUIRE(ops.lifecycle != nullptr);
        ExternalLifecycleCall call;
        call.hook = ExternalLifecycleHook::Destroy;
        REQUIRE(ops.lifecycle(ops, panel.Handle(), call));
    }

    CHECK(Refused(bench.Press(panel, ResetId), ErrorCode::NotReady));
}

// 본문만 바뀐 reload는 타입을 그대로 두고 새 본문을 부른다. 버튼을 더하거나 표시를 지우면 새 타입
// revision이고 같은 객체의 버튼 목록과 호출이 따라간다.
TEST(ScriptEditorButton_ReloadAddsAndRemoves) {
    SystemAllocator allocator;
    ButtonStage stage(allocator);
    REQUIRE(stage.Prepare());
    ButtonModule first(allocator, stage, ReloadV1);
    ButtonModule body(allocator, stage, ReloadV2);
    ButtonModule grown(allocator, stage, ReloadV3);
    ButtonModule shrunk(allocator, stage, ReloadV4);
    REQUIRE(first.module != nullptr && body.module != nullptr && grown.module != nullptr &&
            shrunk.module != nullptr);
    ButtonBench bench(allocator, stage);
    REQUIRE(bench.Start(first));
    RootRef<ScriptOverrideBase> panel;
    REQUIRE(bench.Make(PanelType, panel));
    CHECK(bench.Press(panel, ResetId).Succeeded());
    CHECK(bench.Count(panel) == 10);

    auto report = bench.Reload(body);
    REQUIRE(report || FailWith("reload", bench.reason.View()));
    CHECK(report.Value().typeRevisions == 0);
    CHECK(bench.Press(panel, ResetId).Succeeded());
    CHECK(bench.Count(panel) == 20);
    CHECK(Refused(bench.Press(panel, MarkId), ErrorCode::NotFound));

    report = bench.Reload(grown);
    REQUIRE(report || FailWith("reload", bench.reason.View()));
    CHECK(report.Value().typeRevisions == 1);
    CHECK(ButtonsAre(stage.types, PanelType, "Mark,Reset"));
    CHECK(bench.Press(panel, MarkId).Succeeded());
    CHECK(bench.Count(panel) == 31);

    report = bench.Reload(shrunk);
    REQUIRE(report || FailWith("reload", bench.reason.View()));
    CHECK(report.Value().typeRevisions == 1);
    CHECK(ButtonsAre(stage.types, PanelType, "Mark"));
    CHECK(Refused(bench.Press(panel, ResetId), ErrorCode::NotFound));
    CHECK(bench.Press(panel, MarkId).Succeeded());
    CHECK(bench.Count(panel) == 41);
}

// 안정 ID를 아직 발급하지 않은 버튼이 있는 클래스는 사유와 함께 등록을 거부한다.
TEST(ScriptEditorButton_PendingIdRefused) {
    SystemAllocator allocator;
    ButtonStage stage(allocator);
    REQUIRE(stage.Prepare());
    ButtonModule program(allocator, stage, ReloadV1, PendingManifest);
    REQUIRE(program.module != nullptr);
    ButtonBench bench(allocator, stage);
    const auto registered = bench.Register(program);
    REQUIRE(!registered);
    CHECK(registered.Error() == ErrorCode::InvalidArgument);
    CHECK(bench.reason.View().Contains("editor button 'Reset' has no stable ID yet",
                                       StringComparison::CaseSensitive));
    CHECK(bench.runtime.ClassCount() == 0);
    CHECK(!stage.types.Acquire(PanelType));
}

} // namespace script_editor_button_tests_file
#endif
