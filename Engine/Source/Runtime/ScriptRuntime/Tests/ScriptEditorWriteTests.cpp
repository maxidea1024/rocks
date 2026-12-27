#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <ReflectionTestFixtures/FunctionFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
#include <ReflectionTestFixtures/ScriptComputedFixture.generated.h>
#include <ReflectionTestFixtures/ScriptOverrideFixture.generated.h>
#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/EditorButtons.h>
#include <Object/EditorScriptScope.h>
#include <Object/EditorWriteObserver.h>
#include <Object/ObjectRegistry.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <SparksVm/VmSession.h>
#include <TestSupport/Test.h>
#include "ScriptEditorButtonTestSupport.h"

// Sparks 버튼이 바꾸는 객체의 알림(Docs/Design/ScriptRuntime/55-EI13.ko.md 55.4절 EI13b2a)
// 시험이다: 자기 필드·엔진 필드·계산 속성 쓰기와 값을 바꿀 수 있는 엔진 함수 호출은 바꾸기 전에
// 확실한 쓰기로 알리고, 바뀌지 않는 쓰기와 const 함수는 그렇게 알리지 않는다. 뜨지 못한 객체의
// 쓰기는 EditRefused로 끝나고 값이 그대로다.
using namespace rocks;
using namespace rocks::test::script_runtime;
using reflection_fixture::CallTarget;
using reflection_fixture::ComputedTarget;
using reflection_fixture::ScriptOverrideBase;
namespace script_editor_write_tests_file {

namespace {

constexpr StringView WriteSchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Probe", "id": @{ScriptOverrideBase}, "kind": "object", "scriptExtensible": true, "fields": [
  { "name": "LastValue", "id": @{ScriptOverrideBase.lastValue}, "type": "int32", "access": "readWrite" } ], "functions": [
  { "name": "Ping", "id": @{ScriptOverrideBase:Ping}, "overridable": true, "parameters": [ { "name": "value", "type": "int32" } ] },
  { "name": "Peek", "id": @{ScriptOverrideBase:Peek}, "overridable": true, "returns": "int32" } ] },
{ "name": "Gauge", "id": @{ComputedTarget}, "kind": "object", "scriptExtensible": true, "fields": [
  { "name": "Level", "computed": true, "getter": @{ComputedTarget:GetLevel}, "setter": @{ComputedTarget:SetLevel}, "type": "int32", "access": "readWrite" } ] },
{ "name": "Linkable", "id": @{CallTarget}, "kind": "object", "scriptExtensible": true, "functions": [
  { "name": "Remember", "id": @{CallTarget:Remember}, "parameters": [ { "name": "other", "type": "Linkable?" } ] } ] }
] })";

constexpr StringView WriteProgram = R"(class Panel : Probe {
    var Count: int32 = 0;

    @editorButton fn Own() {
        Count = 3;
        Count = 4;
    }

    @editorButton fn Same() {
        Count = Count;
    }

    @editorButton fn Native() {
        LastValue = 5;
    }

    @editorButton fn Call() {
        Ping(8);
    }

    @editorButton fn Look() {
        _ = Peek();
    }
}

class Dial : Gauge {
    @editorButton fn Turn() {
        Level = 6;
    }
}

class Node : Linkable {
    @editorButton fn Link() {
        Remember(this);
    }

    @editorButton fn Unlink() {
        Remember(null);
    }
}
)";

constexpr TypeId WritePanelType{0, 0x541};
constexpr TypeId DialType{0, 0x542};
constexpr TypeId NodeType{0, 0x543};
constexpr Guid OwnId{0, 0x551};
constexpr Guid SameId{0, 0x552};
constexpr Guid NativeId{0, 0x553};
constexpr Guid CallId{0, 0x554};
constexpr Guid LookId{0, 0x555};
constexpr Guid TurnId{0, 0x556};
constexpr Guid LinkId{0, 0x557};
constexpr Guid UnlinkId{0, 0x558};
constexpr Guid WriteCountId{0, 0x561};

constexpr StringView WriteManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Panel", "id": "00000000000000000000000000000541", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Dial", "id": "00000000000000000000000000000542", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Node", "id": "00000000000000000000000000000543", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Panel.Count", "id": "00000000000000000000000000000561", "aliases": [], "retired": false },
{ "kind": "function", "name": "Game/Main.Panel.Own", "id": "00000000000000000000000000000551", "aliases": [], "retired": false },
{ "kind": "function", "name": "Game/Main.Panel.Same", "id": "00000000000000000000000000000552", "aliases": [], "retired": false },
{ "kind": "function", "name": "Game/Main.Panel.Native", "id": "00000000000000000000000000000553", "aliases": [], "retired": false },
{ "kind": "function", "name": "Game/Main.Panel.Call", "id": "00000000000000000000000000000554", "aliases": [], "retired": false },
{ "kind": "function", "name": "Game/Main.Panel.Look", "id": "00000000000000000000000000000555", "aliases": [], "retired": false },
{ "kind": "function", "name": "Game/Main.Dial.Turn", "id": "00000000000000000000000000000556", "aliases": [], "retired": false },
{ "kind": "function", "name": "Game/Main.Node.Link", "id": "00000000000000000000000000000557", "aliases": [], "retired": false },
{ "kind": "function", "name": "Game/Main.Node.Unlink", "id": "00000000000000000000000000000558", "aliases": [], "retired": false }
] })json";

// 확실한 쓰기를 세고, 그때의 Count 필드 값을 남기며, 정한 오류로 거부하는 관찰자다.
class WriteLog final : public EditorWriteObserver {
public:
    explicit WriteLog(ButtonBench& bench) noexcept : bench_(bench) {
    }

    Result<void> OnBeforeWrite(ObjectHandle object,
                               EditorWriteCertainty certainty) noexcept override {
        if (certainty == EditorWriteCertainty::MayWrite) {
            return refuseBorrow == ErrorCode::None ? Result<void>::Success()
                                                   : Result<void>::Failure(refuseBorrow);
        }

        ++writes;
        last = object;
        countBefore = bench_.ReadInteger(object, WriteCountId);
        return refuse == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(refuse);
    }

    void Reset() noexcept {
        writes = 0;
        last = {};
        countBefore = -1;
    }

    uint32 writes = 0;
    ObjectHandle last{};
    int64 countBefore = -1;
    ErrorCode refuse = ErrorCode::None;
    ErrorCode refuseBorrow = ErrorCode::None;

private:
    ButtonBench& bench_;
};

// 관찰하는 구간을 열고 버튼을 누른다.
EditorButtonOutcome PressObserved(ButtonBench& bench, WriteLog& log, ObjectHandle object,
                                  Guid button) noexcept {
    log.Reset();
    EditorScriptScope scope(bench.registry, log);
    return CallEditorButton(bench.registry, bench.access, object, button);
}

int32 LastValue(ButtonBench& bench, ObjectHandle object) noexcept {
    auto borrow = bench.registry.Resolve<ScriptOverrideBase>(bench.access, object);
    if (!borrow) {
        return -1;
    }

    auto target = borrow.Value().Get();
    return target ? target.Value()->lastValue : -1;
}

int32 LevelOf(ButtonBench& bench, ObjectHandle object) noexcept {
    auto borrow = bench.registry.Resolve<ComputedTarget>(bench.access, object);
    if (!borrow) {
        return -1;
    }

    auto target = borrow.Value().Get();
    return target ? target.Value()->level : -1;
}

} // namespace

// 바꾸는 쓰기마다 대상 객체를 바꾸기 전에 알린다. 같은 값 쓰기와 const 함수는 확실한 쓰기가 아니고,
// 관찰하지 않는 호출은 관찰자를 부르지 않는다.
TEST(ScriptEditorWrite_NotesObjectsBeforeChange) {
    SystemAllocator allocator;
    ButtonStage stage(allocator);
    REQUIRE(
        stage.Prepare(&generated::ReflectionTestFixtures::RegisterModuleTypes, WriteSchemaText));
    ButtonModule program(allocator, stage, WriteProgram, WriteManifest);
    REQUIRE(program.module != nullptr);
    ButtonBench bench(allocator, stage);
    REQUIRE(bench.Start(program));
    RootRef<ScriptOverrideBase> panel;
    REQUIRE(bench.Make(WritePanelType, panel));
    WriteLog log(bench);

    CHECK(PressObserved(bench, log, panel.Handle(), SameId).Succeeded());
    CHECK(log.writes == 0);
    CHECK(PressObserved(bench, log, panel.Handle(), LookId).Succeeded());
    CHECK(log.writes == 0);

    CHECK(PressObserved(bench, log, panel.Handle(), OwnId).Succeeded());
    CHECK(log.writes == 2);
    CHECK(log.last == panel.Handle());
    CHECK(log.countBefore == 3);
    CHECK(bench.ReadInteger(panel.Handle(), WriteCountId) == 4);

    CHECK(PressObserved(bench, log, panel.Handle(), NativeId).Succeeded());
    CHECK(log.writes == 1);
    CHECK(LastValue(bench, panel.Handle()) == 5);
    CHECK(PressObserved(bench, log, panel.Handle(), CallId).Succeeded());
    CHECK(log.writes == 1);
    CHECK(LastValue(bench, panel.Handle()) == 8);

    log.Reset();
    CHECK(bench.Press(panel, NativeId).Succeeded());
    CHECK(log.writes == 0);
    CHECK(LastValue(bench, panel.Handle()) == 5);
}

// 계산 속성은 setter를 부르기 전에 알린다. 객체를 받는 엔진 함수는 대상만 확실한 쓰기로 알린다(null
// 인자도 된다).
TEST(ScriptEditorWrite_NotesSettersAndCallTargets) {
    SystemAllocator allocator;
    ButtonStage stage(allocator);
    REQUIRE(
        stage.Prepare(&generated::ReflectionTestFixtures::RegisterModuleTypes, WriteSchemaText));
    ButtonModule program(allocator, stage, WriteProgram, WriteManifest);
    REQUIRE(program.module != nullptr);
    ButtonBench bench(allocator, stage);
    REQUIRE(bench.Start(program));
    RootRef<ComputedTarget> dial;
    RootRef<CallTarget> node;
    REQUIRE(bench.Make(DialType, dial) && bench.Make(NodeType, node));
    WriteLog log(bench);

    CHECK(PressObserved(bench, log, dial.Handle(), TurnId).Succeeded());
    CHECK(log.writes == 1);
    CHECK(log.last == dial.Handle());
    CHECK(LevelOf(bench, dial.Handle()) == 6);

    CHECK(PressObserved(bench, log, node.Handle(), LinkId).Succeeded());
    CHECK(log.writes == 1);
    CHECK(log.last == node.Handle());
    CHECK(PressObserved(bench, log, node.Handle(), UnlinkId).Succeeded());
    CHECK(log.writes == 1);
}

// 빌리는 객체를 뜨지 못하면 호출은 그 오류로 실패다. 다음 호출은 다시 된다.
TEST(ScriptEditorWrite_FailedBorrowNoteFailsTheButton) {
    SystemAllocator allocator;
    ButtonStage stage(allocator);
    REQUIRE(
        stage.Prepare(&generated::ReflectionTestFixtures::RegisterModuleTypes, WriteSchemaText));
    ButtonModule program(allocator, stage, WriteProgram, WriteManifest);
    REQUIRE(program.module != nullptr);
    ButtonBench bench(allocator, stage);
    REQUIRE(bench.Start(program));
    RootRef<ScriptOverrideBase> panel;
    REQUIRE(bench.Make(WritePanelType, panel));
    WriteLog log(bench);
    log.refuseBorrow = ErrorCode::OutOfMemory;
    const Guid buttons[] = {NativeId, CallId};
    for (const Guid& button : buttons) {
        const EditorButtonOutcome pressed = PressObserved(bench, log, panel.Handle(), button);
        CHECK(!pressed.finished && pressed.error == ErrorCode::OutOfMemory);
    }

    log.refuseBorrow = ErrorCode::None;
    CHECK(PressObserved(bench, log, panel.Handle(), CallId).Succeeded());
    CHECK(LastValue(bench, panel.Handle()) == 8);
}

// 뜨지 못한 객체의 쓰기는 값을 바꾸지 않고 EditRefused fault로 끝나며, 버튼의 결과는 관찰자의
// 오류다. 엔진 함수와 setter는 불리지 않는다. 다음 호출은 다시 된다.
TEST(ScriptEditorWrite_RefusedWritesKeepValues) {
    SystemAllocator allocator;
    ButtonStage stage(allocator);
    REQUIRE(
        stage.Prepare(&generated::ReflectionTestFixtures::RegisterModuleTypes, WriteSchemaText));
    ButtonModule program(allocator, stage, WriteProgram, WriteManifest);
    REQUIRE(program.module != nullptr);
    ButtonBench bench(allocator, stage);
    REQUIRE(bench.Start(program));
    RootRef<ScriptOverrideBase> panel;
    RootRef<ComputedTarget> dial;
    REQUIRE(bench.Make(WritePanelType, panel) && bench.Make(DialType, dial));
    WriteLog log(bench);
    log.refuse = ErrorCode::PermissionDenied;

    struct Case {
        ObjectHandle object;
        Guid button;
    };
    const Case cases[] = {{panel.Handle(), OwnId},
                          {panel.Handle(), NativeId},
                          {panel.Handle(), CallId},
                          {dial.Handle(), TurnId}};
    for (const Case& test : cases) {
        const EditorButtonOutcome pressed = PressObserved(bench, log, test.object, test.button);
        CHECK(!pressed.finished && pressed.error == ErrorCode::PermissionDenied);
        CHECK(log.writes == 1);
    }

    CHECK(bench.ReadInteger(panel.Handle(), WriteCountId) == 0);
    CHECK(LastValue(bench, panel.Handle()) == 0);
    CHECK(LevelOf(bench, dial.Handle()) == 1);
    const auto faults = bench.runtime.Session().Faults();
    REQUIRE(faults.Size() == 4);
    for (const auto& fault : faults) {
        CHECK(fault.kind == sparks::VmFaultKind::EditRefused);
    }

    log.refuse = ErrorCode::None;
    CHECK(PressObserved(bench, log, panel.Handle(), OwnId).Succeeded());
    CHECK(bench.ReadInteger(panel.Handle(), WriteCountId) == 4);
}

} // namespace script_editor_write_tests_file
#endif
