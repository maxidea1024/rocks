#include "../../../Runtime/ScriptRuntime/Tests/ScriptRuntimeTestSupport.h"
#include "../../../Runtime/ScriptWorld/Tests/ScriptWorldTestSupport.h"

#include <Base/Compiler.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/Commands/ButtonPressResult.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocuments.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <ScriptWorld/ScriptSession.h>
#include <ScriptWorld/ScriptWorldModule.h>
#include <ScriptWorld/ScriptWorldSubsystem.h>
#include <SparksVm/Vm.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/World.h>

// Sparks의 `@editorButton fn`을 편집 명령으로 누르는 끝에서 끝까지의 시험이다(Docs/Design/
// ScriptRuntime/55-EI13.ko.md 55.4절 EI13b2b): 실제 편집 World와 ScriptSession, WorldDocument에서
// 스크립트 필드와 엔진 함수가 바꾼 C++ 필드가 함께 undo·redo되고, fault는 모두 되돌리며, 저장하지
// 않는 필드만 바꾼 누르기는 기록을 남기지 않고, Actor 파괴는 거부된다.
namespace press_sparks_button_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::test::script_runtime;
using namespace rocks::test::script_world;

namespace {

constexpr usize SparksSchemaBytes = 2048;
constexpr double SparksFrame = 1.0 / 60.0;

constexpr StringView SparksSchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Actor", "id": @{Actor}, "kind": "object", "scriptExtensible": true, "functions": [
  { "name": "RequestDestroy", "id": @{Actor:RequestDestroy}, "deferred": true },
  { "name": "SetActorHiddenInGame", "id": @{Actor:SetActorHiddenInGame}, "parameters": [ { "name": "hidden", "type": "bool" } ], "returns": "Result<void>" } ] }
] })";

constexpr StringView SparksProgramText = R"(class Marker : Actor {
    @edit var Level: int32 = 1;
    var Scratch: int32 = 0;

    @editorButton fn Raise() {
        Level += 4;
        Scratch += 1;
        _ = SetActorHiddenInGame(true);
    }

    @editorButton fn Peek() {
        Scratch += 1;
    }

    @editorButton fn Break() {
        let zero = Level - Level;
        Level = 90;
        _ = SetActorHiddenInGame(true);
        Level = Level % zero;
    }

    @editorButton fn Remove() {
        Level = 80;
        RequestDestroy();
    }
}
)";

constexpr TypeId SparksMarkerType{0, 0x1c01};
constexpr Guid SparksLevelId{0, 0x1c11};
constexpr Guid SparksScratchId{0, 0x1c12};
constexpr Guid SparksRaiseId{0, 0x1c21};
constexpr Guid SparksPeekId{0, 0x1c22};
constexpr Guid SparksBreakId{0, 0x1c23};
constexpr Guid SparksRemoveId{0, 0x1c24};

constexpr StringView SparksManifestText = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Marker", "id": "00000000000000000000000000001c01", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Marker.Level", "id": "00000000000000000000000000001c11", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Marker.Scratch", "id": "00000000000000000000000000001c12", "aliases": [], "retired": false },
{ "kind": "function", "name": "Game/Main.Marker.Raise", "id": "00000000000000000000000000001c21", "aliases": [], "retired": false },
{ "kind": "function", "name": "Game/Main.Marker.Peek", "id": "00000000000000000000000000001c22", "aliases": [], "retired": false },
{ "kind": "function", "name": "Game/Main.Marker.Break", "id": "00000000000000000000000000001c23", "aliases": [], "retired": false },
{ "kind": "function", "name": "Game/Main.Marker.Remove", "id": "00000000000000000000000000001c24", "aliases": [], "retired": false }
] })json";

constexpr StringView SparksPackageText = R"({ name: "Game", sparks: 1, profile: "full" })";

const WorldSubsystemType SparksSubsystems[] = {ScriptWorldSubsystem::Type()};

// 컴파일한 프로그램을 묶은 편집 World와 그 문서·명령, Marker Actor 둘이다. 소멸은 문서 → World →
// session → 타입 순이다.
struct SparksBench {
    SparksBench() noexcept
        : types(allocator), modules(types, allocator), schema(allocator), compiled(allocator),
          session(allocator), reason(allocator), documents(allocator),
          commands(allocator, documents) {
    }

    ~SparksBench() {
        if (document) {
            documents.Unregister(*document);
        }

        document.Reset();
        if (world) {
            CHECK(world->Shutdown().IsOk());
            if (session.BoundWorld() == world.Get()) {
                CHECK(session.EndWorld(*world, ScriptWorldEnd::Travel).IsOk());
            }

            world.Reset();
        }

        CHECK(session.Close().IsOk());
        CHECK(modules.Unregister().IsOk());
    }

    bool Start() noexcept {
        if (!RegisterWorldTypes(modules) || !RegisterScriptWorldTypes(modules)) {
            return FailWith("register", "types");
        }

        if (!ExpandSchema(types, Span<const NamedTypeId>(), SparksSchemaText, schema)) {
            return FailWith("schema", schema.View());
        }

        const sparks::BytecodeModule* const module = compiled.Build(
            schema.View(), SparksProgramText, "Main.spark", SparksManifestText, SparksPackageText);
        if (module == nullptr) {
            return FailWith("compile", compiled.FirstDiagnostic());
        }

        if (!session.AddModule(*module, reason)) {
            return FailWith("module", reason.View());
        }

        WorldDesc desc;
        desc.name = "PressSparksButton";
        desc.context = {0x50535042ull, 1};
        desc.kind = WorldKind::Editor;
        desc.timeStep = {SparksFrame, 0.25, 8};
        desc.subsystems = SparksSubsystems;
        desc.outerSubsystems = {&FindSession, &session};
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (!created) {
            return FailWith("world", ErrorCodeName(created.Error()));
        }

        world = Move(created.Value());
        if (auto initialized = world->Initialize(); !initialized) {
            return FailWith("initialize", ErrorCodeName(initialized.Error()));
        }

        if (session.BoundWorld() != world.Get()) {
            return FailWith("bind", "the session is not bound to the World");
        }

        auto made = UniquePtr<WorldDocument>::TryMake(allocator, allocator, *world);
        if (!made) {
            return FailWith("document", ErrorCodeName(made.Error()));
        }

        document = Move(made.Value());
        auto one = world->SpawnActor(SparksMarkerType);
        auto two = world->SpawnActor(SparksMarkerType);
        if (!one || !two || !document->Start() || !documents.Register(*document)) {
            return FailWith("document", "start");
        }

        first = one.Value();
        second = two.Value();
        return true;
    }

    ButtonPressResult Press(Guid button, Span<const ObjectHandle> targets) noexcept {
        CommandHeader header;
        header.document = document->Id();
        return commands.PressButton(header, targets, button);
    }

    int64 Field(ObjectHandle marker, Guid field) noexcept {
        FieldValue value(allocator);
        const PathStep step{field};
        auto read = PathRead(world->Objects(), world->Access(), marker,
                             PropertyPath{Span<const PathStep>(&step, 1)}, value);
        return read ? value.signedInteger : -1;
    }

    bool Hidden(ObjectHandle marker) noexcept {
        auto borrow = world->Objects().Resolve<Actor>(world->Access(), marker);
        auto actor = borrow ? borrow.Value().Get() : Result<Actor*>::Failure(borrow.Error());
        return actor && actor.Value()->IsHidden();
    }

    // 저장되는 값이 모두 level·hidden이다.
    bool Is(ObjectHandle marker, int64 level, bool hidden) noexcept {
        return Field(marker, SparksLevelId) == level && Hidden(marker) == hidden;
    }

    TransactionHistory& History() noexcept {
        return document->History();
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    StringBuilder<SparksSchemaBytes> schema;
    Compiled compiled;
    ScriptSession session;
    StringBuilder<256> reason;
    UniquePtr<World> world;
    UniquePtr<WorldDocument> document;
    EditDocuments documents;
    EditCommands commands;
    ObjectHandle first{};
    ObjectHandle second{};
};

} // namespace

// 스크립트 필드와 엔진 함수가 바꾼 필드가 실행 취소 한 단계다. 저장하지 않는 필드는 함께 되돌리지
// 않는다.
TEST(PressSparksButton_UndoRestoresScriptAndEngineFields) {
    Logs logs;
    SparksBench bench;
    REQUIRE(bench.Start());
    const ObjectHandle targets[] = {bench.first, bench.second};
    const ButtonPressResult pressed = bench.Press(SparksRaiseId, targets);
    CHECK(pressed.command.IsSuccess());
    CHECK(pressed.finished && pressed.reverted && pressed.changedObjects == 2);
    CHECK(bench.Is(bench.first, 5, true) && bench.Is(bench.second, 5, true));
    REQUIRE(bench.History().UndoCount() == 1);

    auto undone = bench.History().Undo();
    REQUIRE(undone);
    CHECK(undone.Value().objects.failed == 0 && !undone.Value().incomplete);
    CHECK(bench.Is(bench.first, 1, false) && bench.Is(bench.second, 1, false));
    CHECK(bench.Field(bench.first, SparksScratchId) == 1);
    REQUIRE(bench.History().Redo());
    CHECK(bench.Is(bench.first, 5, true) && bench.Is(bench.second, 5, true));
    CHECK(bench.session.Runtime()->Session().Faults().IsEmpty());
    CHECK(logs.Warnings() == 0);
}

// 저장하지 않는 필드만 바꾼 누르기는 성공이고 기록을 남기지 않는다.
TEST(PressSparksButton_UnsavedFieldsLeaveNoRecord) {
    Logs logs;
    SparksBench bench;
    REQUIRE(bench.Start());
    const ButtonPressResult pressed =
        bench.Press(SparksPeekId, Span<const ObjectHandle>(&bench.first, 1));
    CHECK(pressed.command.IsSuccess() && pressed.changedObjects == 0);
    CHECK(bench.Field(bench.first, SparksScratchId) == 1);
    CHECK(bench.History().UndoCount() == 0);
    CHECK(logs.Warnings() == 0);
}

// 함수가 fault로 끝나면 그때까지 바꾼 스크립트 필드와 C++ 필드를 모두 되돌린다. 객체는 다시 누를 수
// 있다.
TEST(PressSparksButton_FaultRevertsEverything) {
    Logs logs;
    SparksBench bench;
    REQUIRE(bench.Start());
    const ObjectHandle targets[] = {bench.first, bench.second};
    const ButtonPressResult pressed = bench.Press(SparksBreakId, targets);
    CHECK(pressed.command.status == CommandStatus::Failed);
    CHECK(pressed.command.error == ErrorCode::DependencyFailed);
    CHECK(pressed.command.targetIndex == 0);
    CHECK(!pressed.finished && pressed.reverted);
    CHECK(bench.Is(bench.first, 1, false) && bench.Is(bench.second, 1, false));
    CHECK(bench.History().Depth() == 0 && bench.History().UndoCount() == 0);
    const auto faults = bench.session.Runtime()->Session().Faults();
    REQUIRE(faults.Size() == 1);
    CHECK(faults[0].kind == sparks::VmFaultKind::DivideByZero);

    CHECK(bench.Press(SparksRaiseId, targets).command.IsSuccess());
    CHECK(bench.Is(bench.first, 5, true));
}

// 버튼은 자기 Actor를 지울 수 없다: 거부되고 앞서 바꾼 값도 되돌린다.
TEST(PressSparksButton_DestroyIsRefusedAndReverted) {
    Logs logs;
    SparksBench bench;
    REQUIRE(bench.Start());
    const ButtonPressResult pressed =
        bench.Press(SparksRemoveId, Span<const ObjectHandle>(&bench.first, 1));
    CHECK(pressed.command.status == CommandStatus::Failed);
    CHECK(pressed.command.error == ErrorCode::Unsupported);
    CHECK(!pressed.finished && pressed.reverted);
    CHECK(bench.world->HasActor(bench.first));
    CHECK(bench.Is(bench.first, 1, false));
    CHECK(bench.History().UndoCount() == 0);
    CHECK(logs.Contains("Destroying an actor was refused"));
}

} // namespace press_sparks_button_tests_file
