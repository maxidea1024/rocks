#include "ShellSparksEditBench.h"

#include <Base/Compiler.h>
#include <Core/Memory/SystemAllocator.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>

// 레벨 편집 Sparks 셸 끝까지 시험이다(Docs/Design/ScriptRuntime/39-EI6f3c.ko.md 32.130절 c3-D3):
// 실제 레벨 세션·디스크 패키지·셸 session으로 배치 → 저장 → 다시 열기, 저장 compile 뒤 R2·R3
// 적용과 기록부 왕복(RocksStrata 15장 RM1 8), 거부된 reload의 다시 열기 적용, 클래스가 없어진
// 레벨의 읽기 전용 열기(LevelPackage 2.5절 LP9), 셸 닫기 순서를 본다.
#if ROCKS_WITH_EDITOR_DATA
namespace shell_sparks_end_to_end_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::shell_sparks_edit_test;
using rocks::test::script_world::Logs;

namespace {

// 저장 필드 둘(@edit)과 저장하지 않는 필드 하나다.
constexpr StringView KeeperProgram = R"(class Keeper : Actor {
    @edit var Seeded: int = 7;
    @edit var Kept: int = 1;
    var Scratch: int = 1;
}
)";

// R2: Seeded의 형만 바꾸고(같은 FieldId) Added를 더한다.
constexpr StringView KeeperChangedProgram = R"(class Keeper : Actor {
    @edit var Seeded: float = 2.5;
    @edit var Kept: int = 1;
    var Scratch: int = 1;
    @edit var Added: int = 5;
}
)";

// 필드만 더한 판이다(형 그대로).
constexpr StringView KeeperAddedProgram = R"(class Keeper : Actor {
    @edit var Seeded: int = 7;
    @edit var Kept: int = 1;
    var Scratch: int = 1;
    @edit var Added: int = 5;
}
)";

// R3: 기반을 새 Sparks 클래스로 바꾼다(필드 그대로).
constexpr StringView KeeperGroundProgram = R"(open class Ground : Actor {
    @edit var Depth: int = 3;
}

class Keeper : Ground {
    @edit var Seeded: int = 7;
    @edit var Kept: int = 1;
    var Scratch: int = 1;
}
)";

// 모듈 뺌 장면의 독립 모듈이다.
constexpr StringView ExtraProgram = R"(class Extra : Actor {
    var Count: int = 0;
}
)";

constexpr StringView KeeperManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Keeper", "id": "00000000000000000000000000000e21", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Keeper.Seeded", "id": "00000000000000000000000000000e31", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Keeper.Kept", "id": "00000000000000000000000000000e32", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Keeper.Scratch", "id": "00000000000000000000000000000e33", "aliases": [], "retired": false }
] })json";

constexpr StringView KeeperChangedManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Keeper", "id": "00000000000000000000000000000e21", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Keeper.Seeded", "id": "00000000000000000000000000000e31", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Keeper.Kept", "id": "00000000000000000000000000000e32", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Keeper.Scratch", "id": "00000000000000000000000000000e33", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Keeper.Added", "id": "00000000000000000000000000000e34", "aliases": [], "retired": false }
] })json";

constexpr StringView KeeperGroundManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Keeper", "id": "00000000000000000000000000000e21", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Ground", "id": "00000000000000000000000000000e22", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Keeper.Seeded", "id": "00000000000000000000000000000e31", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Keeper.Kept", "id": "00000000000000000000000000000e32", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Keeper.Scratch", "id": "00000000000000000000000000000e33", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Ground.Depth", "id": "00000000000000000000000000000e35", "aliases": [], "retired": false }
] })json";

constexpr StringView ExtraManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Extra.Extra", "id": "00000000000000000000000000000e23", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Extra.Extra.Count", "id": "00000000000000000000000000000e36", "aliases": [], "retired": false }
] })json";

constexpr TypeId KeeperType{0, 0xe21};
constexpr TypeId ExtraType{0, 0xe23};
constexpr Guid SeededId{0, 0xe31};
constexpr Guid KeptId{0, 0xe32};
constexpr Guid ScratchId{0, 0xe33};
constexpr Guid AddedId{0, 0xe34};
constexpr Guid DepthId{0, 0xe35};
// 읽지 못한 값의 표지다(시험 값은 모두 0 이상).
constexpr double MissingValue = -1.0;
// 바뀐 판의 Seeded 기본값이다.
constexpr double ChangedSeeded = 2.5;
// 형 바뀐 판으로 다시 열 때의 Warning 수다: 클래스 기본값이 저장 때와 다르다는 WorldBody Warning,
// 형이 바뀐 값 Warning, 읽기 전용 열기 Warning 둘(레벨 세션·셸).
constexpr uint32 RetypedOpenWarnings = 4;

// 붙잡은 Warning 이상 수가 expected인지 본다. 다르면 붙잡은 기록을 모두 찍는다(원인 확인용).
bool WarningsAre(Logs& logs, uint32 expected) noexcept {
    if (logs.Warnings() == expected) {
        return true;
    }

    const test::script_world::WarningCapture& captured = test::script_world::CapturedWarnings;
    for (uint32 index = 0; index < captured.count; ++index) {
        static_cast<void>(FailWith("log", captured.messages[index]));
    }

    return FailWith("warnings", "count differs");
}

// 셸 장면과 끝까지 시험 프로그램이다. 컴파일 결과가 장면보다 오래 산다(먼저 선언).
struct EndToEnd {
    explicit EndToEnd(const char* tag) noexcept
        : keeper(allocator), changed(allocator), added(allocator), ground(allocator),
          extra(allocator), bench(tag) {
    }

    bool Make() noexcept {
        if (!bench.Make()) {
            return false;
        }

        const StringView schema = bench.schema.View();
        keeperModule = keeper.Build(schema, KeeperProgram, "Main.spark", KeeperManifest);
        changedModule =
            changed.Build(schema, KeeperChangedProgram, "Main.spark", KeeperChangedManifest);
        addedModule = added.Build(schema, KeeperAddedProgram, "Main.spark", KeeperChangedManifest);
        groundModule =
            ground.Build(schema, KeeperGroundProgram, "Main.spark", KeeperGroundManifest);
        extraModule = extra.Build(schema, ExtraProgram, "Extra.spark", ExtraManifest);
        if (keeperModule == nullptr || changedModule == nullptr || addedModule == nullptr ||
            groundModule == nullptr || extraModule == nullptr) {
            return FailWith("compile", keeper.FirstDiagnostic());
        }

        return true;
    }

    // 처음 판과 독립 모듈 둘의 프로그램을 쓴다.
    bool WriteWithExtra() noexcept {
        const sparks::BytecodeModule* const modules[] = {keeperModule, extraModule};
        return bench.folder.WriteProgram(modules, {});
    }

    // 열린 레벨에 type(기본 Keeper) Actor를 기록과 함께 Spawn한다(실패면 null).
    ObjectHandle Spawn(TypeId type = KeeperType) noexcept {
        SpawnParams params;
        params.level = bench.scene.levels->Level();
        auto spawned =
            bench.scene.levels->StructureCommands().SpawnActor(bench.scene.Header(), type, params);
        return spawned.IsSuccess() ? spawned.created : ObjectHandle{};
    }

    // field의 정수 값을 기록과 함께 쓴다(값 종류는 지금 값에서 읽는다).
    bool Set(ObjectHandle object, Guid field, int64 value) noexcept {
        World& world = bench.LevelWorld();
        const PathStep step{field};
        const PropertyPath path{Span<const PathStep>(&step, 1)};
        FieldValue current(allocator);
        if (!PathRead(world.Objects(), world.Access(), object, path, current)) {
            return false;
        }

        current.signedInteger = value;
        return bench.scene.levels->Commands()
            .SetProperty(bench.scene.Header(), Span<const ObjectHandle>(&object, 1), path, current)
            .IsSuccess();
    }

    // field의 정수 값을 기록 없이 World에 직접 쓴다.
    bool SetDirect(ObjectHandle object, Guid field, int64 value) noexcept {
        World& world = bench.LevelWorld();
        const PathStep step{field};
        const PropertyPath path{Span<const PathStep>(&step, 1)};
        FieldValue current(allocator);
        if (!PathRead(world.Objects(), world.Access(), object, path, current)) {
            return false;
        }

        current.signedInteger = value;
        return static_cast<bool>(PathWrite(world.Objects(), world.Access(), object, path, current));
    }

    // field의 수 값이다(정수·실수 — 읽지 못하면 MissingValue).
    double Read(ObjectHandle object, Guid field) noexcept {
        World& world = bench.LevelWorld();
        const PathStep step{field};
        FieldValue value(allocator);
        if (!PathRead(world.Objects(), world.Access(), object,
                      PropertyPath{Span<const PathStep>(&step, 1)}, value)) {
            return MissingValue;
        }

        switch (value.kind) {
        case ValueKind::Float32:
            return value.float32;
        case ValueKind::Float64:
            return value.float64;
        case ValueKind::Int32:
        case ValueKind::Int64:
            return static_cast<double>(value.signedInteger);
        default:
            return MissingValue;
        }
    }

    bool SaveAndClose() noexcept {
        return bench.scene.SaveSettled() && static_cast<bool>(bench.scene.levels->Close());
    }

    // 다시 연 레벨에서 entity의 Keeper다(없으면 null).
    ObjectHandle Reopen(Guid entity) noexcept {
        AssetDiagnostic failure;
        if (auto opened = bench.scene.levels->Open(FixedId(MainLevelId), &failure); !opened) {
            static_cast<void>(FailWith("open", ErrorCodeName(opened.Error())));
            static_cast<void>(FailWith("diagnostic", AssetDiagnosticName(failure.code)));
            return {};
        }

        const ObjectHandle found = bench.LevelWorld().FindActorByEntityId(entity);
        if (found.IsNull()) {
            static_cast<void>(FailWith("reopen", "no actor with the entity"));
        }

        return found;
    }

    usize Instances() noexcept {
        ScriptSession* session = bench.edit.Session();
        return session != nullptr && session->Runtime() != nullptr
                   ? session->Runtime()->AttachedInstanceCount()
                   : 0;
    }

    SystemAllocator allocator;
    test::script_runtime::Compiled keeper;
    test::script_runtime::Compiled changed;
    test::script_runtime::Compiled added;
    test::script_runtime::Compiled ground;
    test::script_runtime::Compiled extra;
    const sparks::BytecodeModule* keeperModule = nullptr;
    const sparks::BytecodeModule* changedModule = nullptr;
    const sparks::BytecodeModule* addedModule = nullptr;
    const sparks::BytecodeModule* groundModule = nullptr;
    const sparks::BytecodeModule* extraModule = nullptr;
    EditBench bench;
};

} // namespace

// 배치 → 저장 → 다시 열기(c3-D3 1): @edit 필드만 저장되고 저장하지 않는 필드는 기본값이다.
TEST(ShellSparksEndToEnd_PlaceSaveReopen) {
    Logs logs;
    EndToEnd scene("e2e-place");
    REQUIRE(scene.Make());
    REQUIRE(scene.bench.Write(scene.keeperModule));
    scene.bench.Start();
    REQUIRE(scene.bench.Open());
    const ObjectHandle keeper = scene.Spawn();
    REQUIRE(!keeper.IsNull());
    const Guid entity = scene.bench.LevelWorld().GetEntityId(keeper);
    REQUIRE(scene.Set(keeper, SeededId, 11));
    REQUIRE(scene.Set(keeper, KeptId, 2));
    REQUIRE(scene.SetDirect(keeper, ScratchId, 9));
    CHECK(scene.Read(keeper, ScratchId) == 9);
    REQUIRE(scene.SaveAndClose());
    CHECK(scene.Instances() == 0);

    const ObjectHandle reopened = scene.Reopen(entity);
    REQUIRE(!reopened.IsNull());
    CHECK(scene.Read(reopened, SeededId) == 11);
    CHECK(scene.Read(reopened, KeptId) == 2);
    CHECK(scene.Read(reopened, ScratchId) == 1);
    CHECK(scene.bench.edit.Session()->BoundWorld() == &scene.bench.LevelWorld());
    CHECK(scene.Instances() == 1);
    CHECK(!scene.bench.scene.levels->IsReadOnly());
    CHECK(WarningsAre(logs, 0));
    CHECK(logs.Errors() == 0);
}

// R2 왕복(c3-D3 2, RocksStrata RM1 8): 형이 바뀐 필드는 새 기본값이고 그 Transaction은 빠진다.
// 나머지 기록은 같은 handle에서 undo·redo되고 저장·다시 열기가 바뀐 판을 읽는다.
TEST(ShellSparksEndToEnd_ReloadRoundTripR2) {
    Logs logs;
    EndToEnd scene("e2e-r2");
    REQUIRE(scene.Make());
    REQUIRE(scene.bench.Write(scene.keeperModule));
    scene.bench.Start();
    REQUIRE(scene.bench.Open());
    const ObjectHandle keeper = scene.Spawn();
    REQUIRE(!keeper.IsNull());
    World& world = scene.bench.LevelWorld();
    const Guid entity = world.GetEntityId(keeper);
    REQUIRE(scene.Set(keeper, KeptId, 2));
    REQUIRE(scene.Set(keeper, SeededId, 11));
    REQUIRE(scene.SetDirect(keeper, ScratchId, 9));
    TransactionHistory& history = scene.bench.Document().History();
    REQUIRE(history.UndoCount() == 3);

    REQUIRE(scene.bench.Write(scene.changedModule));
    scene.bench.SaveCompiled();
    ScriptSession& session = *scene.bench.edit.Session();
    CHECK(session.LastReload().error == ErrorCode::None);
    CHECK(world.FindActorByEntityId(entity) == keeper);
    CHECK(scene.Read(keeper, AddedId) == 5);
    CHECK(scene.Read(keeper, KeptId) == 2);
    CHECK(scene.Read(keeper, SeededId) == ChangedSeeded);
    // 제자리 교체는 그대로인 VM 필드를 옮긴다(저장하지 않는 필드도 — VM 운명 Moved).
    CHECK(scene.Read(keeper, ScratchId) == 9);
    CHECK(history.UndoCount() == 2);

    REQUIRE(history.Undo());
    CHECK(scene.Read(keeper, KeptId) == 1);
    REQUIRE(history.Undo());
    CHECK(world.FindActorByEntityId(entity).IsNull());
    REQUIRE(history.Redo());
    REQUIRE(history.Redo());
    const ObjectHandle redone = world.FindActorByEntityId(entity);
    REQUIRE(!redone.IsNull());
    CHECK(scene.Read(redone, KeptId) == 2);
    // 배치 기록의 스냅샷도 새 판으로 되살린다(형이 바뀐 필드는 새 기본값, 더한 필드는 초기값).
    CHECK(scene.Read(redone, SeededId) == ChangedSeeded);
    CHECK(scene.Read(redone, AddedId) == 5);

    REQUIRE(scene.SaveAndClose());
    const ObjectHandle reopened = scene.Reopen(entity);
    REQUIRE(!reopened.IsNull());
    CHECK(scene.Read(reopened, SeededId) == ChangedSeeded);
    CHECK(scene.Read(reopened, KeptId) == 2);
    CHECK(scene.Read(reopened, AddedId) == 5);
    CHECK(scene.Read(reopened, ScratchId) == 1);
    CHECK(WarningsAre(logs, 0));
}

// R3 왕복(c3-D3 3, RocksStrata RM1 8): 재생성이 같은 Entity의 새 handle로 바꾸고, 기록이 새
// handle로 옮겨 가 undo·redo되며 저장·다시 열기가 새 기반 필드를 읽는다.
TEST(ShellSparksEndToEnd_ReloadRoundTripR3) {
    Logs logs;
    EndToEnd scene("e2e-r3");
    REQUIRE(scene.Make());
    REQUIRE(scene.bench.Write(scene.keeperModule));
    scene.bench.Start();
    REQUIRE(scene.bench.Open());
    const ObjectHandle keeper = scene.Spawn();
    REQUIRE(!keeper.IsNull());
    World& world = scene.bench.LevelWorld();
    const Guid entity = world.GetEntityId(keeper);
    REQUIRE(scene.Set(keeper, KeptId, 2));
    REQUIRE(scene.SetDirect(keeper, ScratchId, 9));
    REQUIRE(scene.bench.Select(keeper));

    REQUIRE(scene.bench.Write(scene.groundModule));
    scene.bench.SaveCompiled();
    ScriptSession& session = *scene.bench.edit.Session();
    CHECK(session.LastReload().error == ErrorCode::None);
    CHECK(session.LastReload().report.regenerated == 1);
    const ObjectHandle fresh = world.FindActorByEntityId(entity);
    REQUIRE(!fresh.IsNull());
    CHECK(fresh != keeper);
    CHECK(scene.Read(keeper, KeptId) == MissingValue);
    CHECK(scene.Read(fresh, KeptId) == 2);
    CHECK(scene.Read(fresh, DepthId) == 3);
    CHECK(scene.Read(fresh, ScratchId) == 9);
    CHECK(scene.bench.Document().Selection().Contains(fresh));
    CHECK(!scene.bench.Document().Selection().Contains(keeper));

    TransactionHistory& history = scene.bench.Document().History();
    REQUIRE(history.UndoCount() == 2);
    REQUIRE(history.Undo());
    CHECK(scene.Read(fresh, KeptId) == 1);
    REQUIRE(history.Redo());
    CHECK(scene.Read(fresh, KeptId) == 2);

    REQUIRE(scene.SaveAndClose());
    const ObjectHandle reopened = scene.Reopen(entity);
    REQUIRE(!reopened.IsNull());
    CHECK(scene.Read(reopened, KeptId) == 2);
    CHECK(scene.Read(reopened, DepthId) == 3);
    CHECK(WarningsAre(logs, 0));
}

// 모듈 집합 바뀜(c3-D3 4): 독립 모듈을 빼고 필드를 더한 판은 열린 레벨에 제자리로 적용된다(다시
// 세움·알림 없음). 저장하지 않고 닫아도 다시 연 레벨은 저장 값과 새 필드 기본값을 읽고, 저장 뒤
// 클래스 기본값이 바뀌었다는 Warning 하나를 낸다.
TEST(ShellSparksEndToEnd_ModuleSetChangeAppliesInPlace) {
    Logs logs;
    EndToEnd scene("e2e-modules");
    REQUIRE(scene.Make());
    REQUIRE(scene.WriteWithExtra());
    scene.bench.Start();
    REQUIRE(scene.bench.edit.Session() != nullptr);
    CHECK(scene.bench.edit.Session()->ModuleCount() == 2);
    REQUIRE(scene.bench.Open());
    const ObjectHandle keeper = scene.Spawn();
    REQUIRE(!keeper.IsNull());
    const Guid entity = scene.bench.LevelWorld().GetEntityId(keeper);
    REQUIRE(scene.Set(keeper, SeededId, 11));
    REQUIRE(scene.Set(keeper, KeptId, 2));
    REQUIRE(scene.bench.scene.SaveSettled());

    REQUIRE(scene.bench.Write(scene.addedModule));
    scene.bench.SaveCompiled();
    CHECK(scene.bench.edit.Session()->LastReload().error == ErrorCode::None);
    CHECK(!scene.bench.edit.RebuildPending());
    CHECK(scene.bench.OpenNotices() == 0);
    CHECK(scene.bench.edit.Session()->ModuleCount() == 1);
    CHECK(scene.bench.LevelWorld().FindActorByEntityId(entity) == keeper);
    CHECK(scene.Read(keeper, SeededId) == 11);
    CHECK(scene.Read(keeper, AddedId) == 5);

    REQUIRE(scene.bench.scene.levels->Close(true));
    const ObjectHandle reopened = scene.Reopen(entity);
    REQUIRE(!reopened.IsNull());
    CHECK(scene.Read(reopened, SeededId) == 11);
    CHECK(scene.Read(reopened, KeptId) == 2);
    CHECK(scene.Read(reopened, AddedId) == 5);
    CHECK(scene.bench.edit.Session()->BoundWorld() == &scene.bench.LevelWorld());
    CHECK(WarningsAre(logs, 1));
    CHECK(logs.Contains("different class defaults"));
}

// 클래스가 없어진 레벨(c3-D3 5, LevelPackage 2.5절 LP9): 원천을 지운 프로그램으로 다시 열면 그
// Actor를 건너뛰고 읽기 전용이다(저장이 조용히 지우지 않는다). 프로그램을 되돌리고 다시 열면
// 저장 값 그대로 돌아온다.
TEST(ShellSparksEndToEnd_MissingClassOpensReadOnly) {
    Logs logs;
    EndToEnd scene("e2e-missing");
    REQUIRE(scene.Make());
    REQUIRE(scene.bench.Write(scene.keeperModule));
    scene.bench.Start();
    REQUIRE(scene.bench.Open());
    const ObjectHandle keeper = scene.Spawn();
    REQUIRE(!keeper.IsNull());
    const Guid entity = scene.bench.LevelWorld().GetEntityId(keeper);
    REQUIRE(scene.Set(keeper, SeededId, 11));
    REQUIRE(scene.bench.scene.SaveSettled());

    REQUIRE(scene.bench.folder.WriteList(EditEmptyList));
    scene.bench.SaveCompiled();
    CHECK(scene.bench.edit.RebuildPending());
    REQUIRE(scene.bench.scene.levels->Close());
    REQUIRE(scene.bench.edit.Session() != nullptr);
    CHECK(scene.bench.edit.Session()->ModuleCount() == 0);
    REQUIRE(scene.bench.Open());
    CHECK(scene.bench.LevelWorld().FindActorByEntityId(entity).IsNull());
    CHECK(scene.bench.scene.levels->IsReadOnly());
    CHECK(!scene.bench.scene.SaveSettled());
    CHECK(logs.Warnings() != 0);
    CHECK(logs.Contains("opened read-only"));

    REQUIRE(scene.bench.Write(scene.keeperModule));
    scene.bench.SaveCompiled();
    CHECK(!scene.bench.edit.RebuildPending());
    CHECK(scene.bench.edit.Session()->ModuleCount() == 1);
    REQUIRE(scene.bench.scene.levels->Close());
    const ObjectHandle reopened = scene.Reopen(entity);
    REQUIRE(!reopened.IsNull());
    CHECK(scene.Read(reopened, SeededId) == 11);
    CHECK(!scene.bench.scene.levels->IsReadOnly());
    // 빈 목록 reload 거부 하나와 LP9 열기 Warning 넷(등록 없음·건너뜀·읽기 전용 둘)이다.
    CHECK(WarningsAre(logs, 5));
}

// 인스턴스가 있는 클래스의 모듈 뺌(c3-D3 7·c3-D9 — 리뷰 반영): 열린 레벨에 Extra Actor를 둔 채
// Extra 모듈을 뺀 판은 제자리로 적용할 수 없어(Unsupported — 다시 만들 instance) 앞 판을 유지하고
// "다시 열기" 알림을 낸다(Actor는 그대로). 레벨을 닫기만 하면 다시 세움이 모듈 하나로 적용되고,
// 저장해 둔 Extra Actor는 다시 열 때 LP9로 건너뛰어 읽기 전용이다.
TEST(ShellSparksEndToEnd_RemovedModuleWithInstances) {
    Logs logs;
    EndToEnd scene("e2e-removed");
    REQUIRE(scene.Make());
    REQUIRE(scene.WriteWithExtra());
    scene.bench.Start();
    REQUIRE(scene.bench.Open());
    const ObjectHandle extra = scene.Spawn(ExtraType);
    REQUIRE(!extra.IsNull());
    const Guid entity = scene.bench.LevelWorld().GetEntityId(extra);
    REQUIRE(scene.bench.scene.SaveSettled());

    REQUIRE(scene.bench.Write(scene.keeperModule));
    scene.bench.SaveCompiled();
    CHECK(scene.bench.edit.RebuildPending());
    CHECK(scene.bench.OpenNotices() == 1);
    CHECK(scene.bench.LastNoticeIs(EditReopenText, ui::NotificationCompletionState::Pending));
    REQUIRE(scene.bench.edit.Session() != nullptr);
    CHECK(scene.bench.edit.Session()->ModuleCount() == 2);
    CHECK(scene.bench.LevelWorld().FindActorByEntityId(entity) == extra);

    REQUIRE(scene.bench.scene.levels->Close());
    CHECK(!scene.bench.edit.RebuildPending());
    REQUIRE(scene.bench.edit.Session() != nullptr);
    CHECK(scene.bench.edit.Session()->ModuleCount() == 1);
    CHECK(scene.bench.OpenNotices() == 0);
    REQUIRE(scene.bench.Open());
    CHECK(scene.bench.LevelWorld().FindActorByEntityId(entity).IsNull());
    CHECK(scene.bench.scene.levels->IsReadOnly());
    CHECK(logs.Contains("opened read-only"));
    // Warning 이상은 session의 reload 거부 Error 하나(다시 세움으로 받는다)와 LP9 열기 Warning
    // 넷이다.
    CHECK(logs.Errors() == 1);
    CHECK(WarningsAre(logs, 5));
}

// 형이 바뀐 저장 필드(32.131절 c2-D4·D6): int로 저장한 Seeded를 float 판으로 다시 열면 그 필드를
// 건너뛰어 클래스 기본값으로 읽고(나머지는 저장 값) 읽기 전용이며 Warning이 까닭을 말한다.
TEST(ShellSparksEndToEnd_RetypedFieldOpensReadOnly) {
    Logs logs;
    EndToEnd scene("e2e-retyped");
    REQUIRE(scene.Make());
    REQUIRE(scene.bench.Write(scene.keeperModule));
    scene.bench.Start();
    REQUIRE(scene.bench.Open());
    const ObjectHandle keeper = scene.Spawn();
    REQUIRE(!keeper.IsNull());
    const Guid entity = scene.bench.LevelWorld().GetEntityId(keeper);
    REQUIRE(scene.Set(keeper, SeededId, 11));
    REQUIRE(scene.Set(keeper, KeptId, 2));
    String levelPath(scene.allocator);
    REQUIRE(scene.bench.scene.levels->LevelPath(levelPath));
    REQUIRE(scene.SaveAndClose());

    REQUIRE(scene.bench.Write(scene.changedModule));
    scene.bench.SaveCompiled();
    CHECK(!scene.bench.edit.RebuildPending());
    const ObjectHandle reopened = scene.Reopen(entity);
    REQUIRE(!reopened.IsNull());
    CHECK(scene.bench.scene.levels->IsReadOnly());
    CHECK(scene.Read(reopened, SeededId) == ChangedSeeded);
    CHECK(scene.Read(reopened, KeptId) == 2);
    CHECK(scene.Read(reopened, AddedId) == 5);
    CHECK(scene.bench.scene.levels->OpenResult().retypedFields == 1);
    CHECK(logs.Contains("stored field values changed type"));
    // 안내는 할 수 있는 동작까지다(c2-D11 b — 읽기 전용 풀기 명령은 아직 없다).
    CHECK(logs.Contains("reset to the class defaults; restore the old field types to keep them"));
    CHECK(!logs.Contains("clear read-only"));
    CHECK(!scene.bench.scene.SaveSettled());
    CHECK(logs.Errors() == 0);
    CHECK(WarningsAre(logs, RetypedOpenWarnings));

    // 읽기 전용으로 연 패키지는 사본을 만들지 않는다(EditorPackageCopy — NewerVersion·Unsupported
    // — 형이 바뀐 값을 잃은 사본이 생기지 않는다).
    AssetOperationReport report(scene.allocator);
    CHECK(scene.bench.scene.base.session.Duplicate(levelPath.View(), report).Error() ==
          ErrorCode::Unsupported);

    // 탈출로(리뷰 S4): 옛 형 판으로 되돌려 다시 열면 저장 값이 돌아오고 읽기 전용이 아니다.
    REQUIRE(scene.bench.scene.levels->Close());
    REQUIRE(scene.bench.Write(scene.keeperModule));
    scene.bench.SaveCompiled();
    CHECK(!scene.bench.edit.RebuildPending());
    const ObjectHandle restored = scene.Reopen(entity);
    REQUIRE(!restored.IsNull());
    CHECK(!scene.bench.scene.levels->IsReadOnly());
    CHECK(scene.bench.scene.levels->OpenResult().retypedFields == 0);
    CHECK(scene.Read(restored, SeededId) == 11);
    CHECK(scene.Read(restored, KeptId) == 2);
    CHECK(logs.Errors() == 0);
}

// 셸 닫기 순서(c3-D3 6): 레벨·Keeper·기록·적용 대기 reload가 있는 채 셸 순서(종료 시작 → 레벨
// 세션 → 소유자 → 바깥 표 — EditBench 소멸)로 부숴도 오류·경고가 없고 다시 세우지 않는다.
TEST(ShellSparksEndToEnd_ShellCloseOrder) {
    Logs logs;
    {
        EndToEnd scene("e2e-close");
        REQUIRE(scene.Make());
        REQUIRE(scene.bench.Write(scene.keeperModule));
        scene.bench.Start();
        REQUIRE(scene.bench.Open());
        const ObjectHandle keeper = scene.Spawn();
        REQUIRE(!keeper.IsNull());
        REQUIRE(scene.Set(keeper, KeptId, 2));
        REQUIRE(scene.bench.Write(scene.changedModule));
        scene.bench.edit.OnCompileFinished(ProjectRebuildState::Succeeded,
                                           scene.bench.scene.levels.Get());
        CHECK(scene.bench.edit.Session()->ReloadPending());
    }

    // 저장하지 않은 편집(배치·Kept)을 버린다는 레벨 세션 Warning 하나뿐이다.
    CHECK(WarningsAre(logs, 1));
    CHECK(logs.Contains("unsaved changes"));
    CHECK(logs.Errors() == 0);
}

} // namespace shell_sparks_end_to_end_tests_file
#endif
