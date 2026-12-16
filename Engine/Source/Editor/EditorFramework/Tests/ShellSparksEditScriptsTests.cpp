#include "../../../Runtime/ScriptGame/Tests/ScriptProgramFolder.h"
#include "../../../Runtime/ScriptRuntime/Tests/ScriptRuntimeTestSupport.h"
#include "../../../Runtime/ScriptWorld/Tests/ScriptWorldTestSupport.h"
#include "../../EditorBackend/Tests/EditorLevelSessionTestSupport.h"
#include "../Private/Shell/ShellOuterSubsystems.h"
#include "../Private/Shell/ShellSparksEditScripts.h"

#include <EditorFramework/Notifications/EditorNotifications.h>

#include <Base/Compiler.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <EditorBackend/Selection/SelectionSet.h>
#include <EditorBackend/Selection/SelectionTypes.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <LevelAssetsEditor/LevelEditing.h>
#include <LevelAssetsEditor/LevelScriptHooks.h>
#include <LevelAssetsEditor/TryoutLevelCopy.h>
#include <Object/PropertyPath.h>
#include <ScriptLevelHooks/ScriptWorldRegistryBinder.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <ScriptWorld/ScriptSession.h>
#include <ScriptWorld/ScriptWorldModule.h>
#include <ScriptWorld/ScriptWorldSubsystem.h>
#include <TestSupport/Test.h>
#include <UiCore/ManualClock.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Notifications/NotificationItem.h>
#include <UiFramework/Notifications/NotificationList.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>
#include <World/Actor.h>
#include <WorldTestFixtures/NativeEditDataFixture.generated.h>
#include <WorldTestFixtures/SaveFixture.generated.h>

// 레벨 편집 Sparks 소유자 시험이다(Docs/Design/ScriptRuntime/38-EI6f3b.ko.md 32.128절 EI6f3b1):
// 실제 레벨 세션(EditorBackend 시험 장면)에 셸 바깥 subsystem 표와 World 끝 hook을 잇고, 임시
// 폴더의 프로그램 목록으로 session을 세운다. 레벨 World 묶기·풀기, 저장 compile 뒤 reload 적용과
// 기록부·선택 remap, 거래가 열린 동안 미룸, 적용할 수 없는 바뀜의 다시 세우기(레벨 있음·없음),
// 묶기 실패 알림(액션·에셋 리터럴), drain 불완전의 기록부 비우기, reload 실패 알림, 종료 중 다시
// 세우지 않음을 본다.
#if ROCKS_WITH_EDITOR_DATA
namespace shell_sparks_edit_scripts_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor_level_session_test;
using namespace rocks::test::script_runtime;
using rocks::test::script_game::ProgramFolderFiles;
using rocks::test::script_world::Logs;

namespace {

constexpr StringView EditCatalogOwner = "ShellSparksEditScriptsTests";

constexpr StringView EditSchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Actor", "id": @{Actor}, "kind": "object", "scriptExtensible": true },
{ "name": "ScriptPack", "id": @{ScriptPack}, "kind": "asset" }
] })";

constexpr StringView EditProgram = R"(class Marker : Actor {
    var Seeded: int = 7;
}
)";

// 필드를 더한 revision이다(R2 — 제자리 교체).
constexpr StringView EditProgramAdded = R"(class Marker : Actor {
    var Seeded: int = 7;
    var Added: int = 5;
}
)";

// 기반을 새 Sparks 클래스로 바꾼 revision이다(R3 — 재생성).
constexpr StringView EditProgramRebased = R"(open class Base : Actor {
    var Level: int = 3;
}

class Marker : Base {
    var Seeded: int = 7;
    var Added: int = 5;
}
)";

// 입력 액션 리터럴을 쓴다(빈 셸 사전이면 첫 묶기 링크가 거부된다).
constexpr StringView EditProgramAction = R"(class Signal : Actor {
    var Jump: InputAction = Action("Jump");
}
)";

// 에셋 리터럴을 쓴다(셸 AssetManager가 없으면 첫 묶기 링크가 거부된다 — S1).
constexpr StringView EditProgramAsset = R"(class Packed : Actor {
    var Pack: Soft<ScriptPack>? = Asset("/Game/P1");
}
)";

constexpr StringView EditManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Marker", "id": "00000000000000000000000000000e01", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Marker.Seeded", "id": "00000000000000000000000000000e11", "aliases": [], "retired": false }
] })json";

constexpr StringView EditAddedManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Marker", "id": "00000000000000000000000000000e01", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Marker.Seeded", "id": "00000000000000000000000000000e11", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Marker.Added", "id": "00000000000000000000000000000e15", "aliases": [], "retired": false }
] })json";

constexpr StringView EditRebasedManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Marker", "id": "00000000000000000000000000000e01", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Base", "id": "00000000000000000000000000000e02", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Marker.Seeded", "id": "00000000000000000000000000000e11", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Marker.Added", "id": "00000000000000000000000000000e15", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Base.Level", "id": "00000000000000000000000000000e16", "aliases": [], "retired": false }
] })json";

constexpr StringView EditActionManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Signal", "id": "00000000000000000000000000000f01", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Signal.Jump", "id": "00000000000000000000000000000f11", "aliases": [], "retired": false }
] })json";

constexpr StringView EditAssetManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Packed", "id": "00000000000000000000000000000f02", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Packed.Pack", "id": "00000000000000000000000000000f12", "aliases": [], "retired": false }
] })json";

// 모듈 없는 목록이다(지금 session에 적용할 수 없는 바뀜 — Unsupported).
constexpr StringView EditEmptyList = "{\"format\": 1, \"modules\": []}\n";
// 읽을 수 없는 목록이다.
constexpr StringView EditBrokenList = "not a program list";

constexpr TypeId EditMarkerType{0, 0xe01};
constexpr Guid EditSeededId{0, 0xe11};
constexpr Guid EditAddedId{0, 0xe15};
constexpr Guid EditLevelId{0, 0xe16};
// 레벨 사본 임시 Registry 문맥의 상위 값이다.
constexpr uint64 EditBinderContext = 0x53424e44ull;

// 알림 글이다(원문 — 시험 shaper가 원문을 그대로 쓴다).
constexpr StringView EditLoadFailedText =
    "Sparks scripts failed to load in the level editor — fix the errors and reopen the level";
constexpr StringView EditAssetsText = "Sparks scripts that use assets cannot load in the level "
                                      "editor yet — the level opens read-only";
constexpr StringView EditReopenText = "Reopen the level to apply the Sparks changes";
constexpr StringView EditReloadFailedText =
    "Sparks reload failed in the level editor — previous revision kept";
constexpr StringView EditRebuildBlockedText =
    "Sparks scripts could not be rebuilt — close the objects that use them or restart the editor";

// 알림 글자 폭과 시험 창 크기다(셰이핑 결과는 보지 않는다).
constexpr float EditGlyphAdvance = 8.0f;
constexpr Vec2 EditArea{800, 600};

class EditTestShaper final : public ui::TextShaper {
public:
    explicit EditTestShaper(Allocator& allocator) noexcept : allocator_(allocator) {
    }

    Result<void> Shape(ui::TextLabel& label, const Text& text, float size) noexcept override {
        return ShapePlain(label, text.SourcePattern(), size);
    }

    Result<void> ShapeStyled(ui::TextLabel& label, StringView resolved,
                             const ui::FontStyle& style) noexcept override {
        return ShapePlain(label, resolved, style.size);
    }

private:
    Result<void> ShapePlain(ui::TextLabel& label, StringView source, float size) noexcept {
        auto count = source.TryCountCodePoints();
        if (!count) {
            return Result<void>::Failure(count.Error());
        }

        Array<text::TextCluster> clusters(allocator_);
        for (usize index = 1; index <= count.Value(); ++index) {
            auto offset = source.TryByteOffsetOfCodePoint(index);
            if (!offset) {
                return Result<void>::Failure(offset.Error());
            }

            auto added =
                clusters.TryPushBack({.byteEnd = offset.Value(), .advance = EditGlyphAdvance});
            if (!added) {
                return added;
            }
        }

        return label.SetShapedText(source, clusters.View(), {}, size, false);
    }

    Allocator& allocator_;
};

// 레벨 세션·셸 바깥 표·알림 목록·프로그램 폴더와 소유자 한 벌이다. 소멸: 종료 시작 → 레벨 세션
// (World 끝 hook) → 소유자(binder 등록 해제·host 닫기) → 장면(hook 표) → 폴더·컴파일 결과 → 에셋
// 환경.
struct EditBench {
    explicit EditBench(const char* tag) noexcept
        : catalog(env.allocator), outer(env.allocator), app(env.allocator), schema(env.allocator),
          first(env.allocator), added(env.allocator), rebased(env.allocator),
          special(env.allocator), folder("shell-sparks-edit", tag), scene(env),
          edit(env.allocator, outer, notifications) {
    }

    ~EditBench() noexcept {
        edit.BeginShutdown();
        if (scene.levels) {
            scene.base.session.SetPackageCloser(nullptr);
            scene.levels.Reset();
        }

        if (catalogReady) {
            catalog.Remove(catalogToken);
        }

        notifications.Detach();
        app.SetRoot({});
    }

    EditBench(const EditBench&) = delete;
    EditBench& operator=(const EditBench&) = delete;

    // 레벨 세션·타입·모듈 셋·알림 목록을 준비한다(프로그램은 아직 쓰지 않는다).
    bool Make() noexcept {
        if (!env.Ready() || !folder.made) {
            return FailWith("bench", "environment");
        }

        catalogTypes[0] = ScriptWorldSubsystem::Type();
        auto token = catalog.Add(EditCatalogOwner, Span<const WorldSubsystemType>(catalogTypes));
        if (!token) {
            return FailWith("catalog", ErrorCodeName(token.Error()));
        }

        catalogReady = true;
        catalogToken = token.Value();
        if (!scene.Start(env, &catalog, nullptr, outer.Lookup(), edit.WorldEndHook()) ||
            !RegisterScriptWorldTypes(env.modules)) {
            return FailWith("scene", "level session");
        }

        if (!ExpandSchema(env.types, Span<const NamedTypeId>(), EditSchemaText, schema)) {
            return FailWith("schema", schema.View());
        }

        firstModule = first.Build(schema.View(), EditProgram, "Main.spark", EditManifest);
        addedModule = added.Build(schema.View(), EditProgramAdded, "Main.spark", EditAddedManifest);
        rebasedModule =
            rebased.Build(schema.View(), EditProgramRebased, "Main.spark", EditRebasedManifest);
        if (firstModule == nullptr || addedModule == nullptr || rebasedModule == nullptr) {
            return FailWith("compile", first.FirstDiagnostic());
        }

        return MakeNotifications();
    }

    bool MakeNotifications() noexcept {
        auto madeShaper = SharedPtr<EditTestShaper>::TryMake(env.allocator, env.allocator);
        auto overlay = SharedPtr<ui::Overlay>::TryMake(env.allocator, env.allocator);
        if (!madeShaper || !overlay) {
            return FailWith("notifications", "allocation");
        }

        shaper = madeShaper.Value();
        root = overlay.Value();
        auto madeList = SharedPtr<ui::NotificationList>::TryMake(env.allocator, env.allocator,
                                                                 shaper, ui::Platform{});
        if (!madeList || !root->TryAddSlot(madeList.Value(), 0)) {
            return FailWith("notifications", "list");
        }

        list = madeList.Value();
        app.SetClock(clock.Function());
        app.SetRoot(root);
        app.SetNotificationList(list);
        app.BeginFrame();
        if (!app.UpdatePaintCache(ui::Geometry::Root(EditArea, {}), 1)) {
            return FailWith("notifications", "frame");
        }

        notifications.Attach(list, EditorNotifications::ShowLogAction::CreateLambda(
                                       [this]() noexcept { ++showLogs; }));
        return true;
    }

    // 모듈 하나의 프로그램을 폴더에 쓴다.
    bool Write(const sparks::BytecodeModule* module) noexcept {
        const sparks::BytecodeModule* const modules[] = {module};
        return folder.WriteProgram(modules, {});
    }

    // 특수 프로그램(액션·에셋 리터럴)을 컴파일해 쓴다.
    bool WriteSpecial(StringView program, StringView manifest) noexcept {
        const sparks::BytecodeModule* module =
            special.Build(schema.View(), program, "Main.spark", manifest);
        return module != nullptr ? Write(module) : FailWith("compile", special.FirstDiagnostic());
    }

    // 레벨 사본 binder 재료다(장면 hook 표·시험 타입 — 사전·설정 없음).
    ShellSparksLevelContext Level() noexcept {
        return {.hooks = &scene.base.hooks, .types = &env.types};
    }

    // 폴더의 목록으로 session을 세운다(셸 Start와 같다 — 셸 AssetManager 없음).
    void Start() noexcept {
        edit.StartProgram(folder.listPath.View(), scene.base.session.Layout(), nullptr, Level());
    }

    // 장면 hook 표에서 찾은 레벨 사본 binder다.
    const LevelScriptRegistryBinder* FoundBinder() const noexcept {
        return FindLevelScriptRegistryBinder(&scene.base.hooks);
    }

    // 저장 compile 성공 하나와 셸 Tick 하나다.
    void SaveCompiled() noexcept {
        edit.OnCompileFinished(ProjectRebuildState::Succeeded, scene.levels.Get());
        Tick();
    }

    void Tick() noexcept {
        edit.Tick(scene.levels.Get(), nullptr);
    }

    bool Open(uint64 id = MainLevelId) noexcept {
        return static_cast<bool>(scene.levels->Open(FixedId(id)));
    }

    World& LevelWorld() noexcept {
        return *scene.levels->GetWorld();
    }

    WorldDocument& Document() noexcept {
        return *scene.levels->Document();
    }

    // 열린 레벨에 Marker를 기록과 함께 Spawn한다(실패면 null).
    ObjectHandle SpawnMarker() noexcept {
        SpawnParams params;
        params.level = scene.levels->Level();
        auto spawned =
            scene.levels->StructureCommands().SpawnActor(scene.Header(), EditMarkerType, params);
        return spawned.IsSuccess() ? spawned.created : ObjectHandle{};
    }

    bool Select(ObjectHandle handle) noexcept {
        return static_cast<bool>(Document().Selection().Apply(
            {SelectionMode::Replace, Span<const ObjectHandle>(&handle, 1)}));
    }

    // 레벨 World 객체의 정수 필드다(읽지 못하면 -1).
    int64 Read(ObjectHandle object, Guid field) noexcept {
        FieldValue value(env.allocator);
        const PathStep step{field};
        auto read = PathRead(LevelWorld().Objects(), LevelWorld().Access(), object,
                             PropertyPath{Span<const PathStep>(&step, 1)}, value);
        return read ? value.signedInteger : -1;
    }

    // 사라지는 중이 아닌 알림 수다.
    usize OpenNotices() const noexcept {
        usize count = 0;
        for (usize index = 0; index < list->Count(); ++index) {
            if (!list->Item(index)->IsFadingOut()) {
                ++count;
            }
        }

        return count;
    }

    // 사라지는 중이 아닌 알림 가운데 text인 것이 있는지다.
    bool HasOpenNotice(StringView text) const noexcept {
        for (usize index = 0; index < list->Count(); ++index) {
            const auto& item = list->Item(index);
            if (!item->IsFadingOut() && item->TextElement() != nullptr &&
                item->TextElement()->GetText() == text) {
                return true;
            }
        }

        return false;
    }

    // 마지막 알림이 text이고 상태가 state인지다.
    bool LastNoticeIs(StringView text, ui::NotificationCompletionState state) const noexcept {
        const usize count = list->Count();
        if (count == 0) {
            return false;
        }

        const auto& item = list->Item(count - 1);
        return item->TextElement() != nullptr && item->TextElement()->GetText() == text &&
               item->GetCompletionState() == state;
    }

    asset_test::AssetEnv env;
    WorldSubsystemType catalogTypes[1];
    WorldSubsystemCatalog catalog;
    SubsystemCatalogToken catalogToken{};
    bool catalogReady = false;
    ShellOuterSubsystems outer;
    ui::ManualClock clock;
    ui::Application app;
    SharedPtr<EditTestShaper> shaper;
    SharedPtr<ui::Overlay> root;
    SharedPtr<ui::NotificationList> list;
    EditorNotifications notifications;
    int32 showLogs = 0;
    StringBuilder<1024> schema;
    test::script_runtime::Compiled first;
    test::script_runtime::Compiled added;
    test::script_runtime::Compiled rebased;
    test::script_runtime::Compiled special;
    const sparks::BytecodeModule* firstModule = nullptr;
    const sparks::BytecodeModule* addedModule = nullptr;
    const sparks::BytecodeModule* rebasedModule = nullptr;
    ProgramFolderFiles folder;
    LevelScene scene;
    ShellSparksEditScripts edit;
};

} // namespace

// 재료 없음(b-D1): 프로젝트에 Sparks 프로그램이 없으면 session·알림 없이 끝이다. 두 번째 시작은
// Warning 뒤 무시한다.
TEST(ShellSparksEditScripts_NoMaterialNoSession) {
    Logs logs;
    EditBench bench("none");
    REQUIRE(bench.Make());
    bench.edit.Start(ShellTryoutScripts{}, bench.scene.base.session.Layout(), nullptr,
                     bench.Level());
    CHECK(bench.edit.Session() == nullptr);
    CHECK(!bench.edit.RebuildPending());
    CHECK(bench.outer.Lookup().find(bench.outer.Lookup().context,
                                    SubsystemKeyOf<ScriptSession>()) == nullptr);
    CHECK(logs.Warnings() == 0);
    bench.Start();
    CHECK(bench.edit.Session() == nullptr);
    CHECK(logs.Contains("started twice"));
    REQUIRE(bench.Open());
    bench.Tick();
    CHECK(bench.list->Count() == 0);
}

// 목록 없음(b-D1): 빈 프로그램 session을 세워 표에 넣는다(알림 없음 — 첫 저장 compile이 더한다).
TEST(ShellSparksEditScripts_MissingProgramGivesEmptySession) {
    Logs logs;
    EditBench bench("missing");
    REQUIRE(bench.Make());
    bench.Start();
    ScriptSession* session = bench.edit.Session();
    REQUIRE(session != nullptr);
    CHECK(session->ModuleCount() == 0);
    CHECK(bench.outer.Lookup().find(bench.outer.Lookup().context,
                                    SubsystemKeyOf<ScriptSession>()) == session);
    REQUIRE(bench.Open());
    bench.Tick();
    CHECK(bench.list->Count() == 0);
    CHECK(!bench.edit.RebuildPending());
    CHECK(logs.Warnings() == 0);
}

// 깨진 목록(b-D3): 빈 프로그램으로 바꾸지 않는다 — session 없음, 실패 알림 하나(Show Log 링크),
// 다시 세움 표지.
TEST(ShellSparksEditScripts_BrokenProgramNotifies) {
    Logs logs;
    EditBench bench("broken");
    REQUIRE(bench.Make());
    REQUIRE(bench.folder.WriteList(EditBrokenList));
    bench.Start();
    CHECK(bench.edit.Session() == nullptr);
    CHECK(bench.edit.RebuildPending());
    CHECK(bench.list->Count() == 1);
    CHECK(bench.LastNoticeIs(EditLoadFailedText, ui::NotificationCompletionState::Fail));
    CHECK(bench.list->Item(0)->HyperlinkElement() != nullptr);
    CHECK(logs.Contains("could not be read"));
}

// 묶기·풀기(b-D4): 레벨을 열면 그 World가 session에 묶이고 Marker를 놓을 수 있다. 레벨을 닫으면
// World 끝 hook이 묶음을 풀고 Sparks 객체가 남지 않는다.
TEST(ShellSparksEditScripts_BindsLevelWorldAndEndsOnClose) {
    Logs logs;
    EditBench bench("bind");
    REQUIRE(bench.Make());
    REQUIRE(bench.Write(bench.firstModule));
    bench.Start();
    ScriptSession* session = bench.edit.Session();
    REQUIRE(session != nullptr);
    CHECK(session->ModuleCount() == 1);
    REQUIRE(bench.Open());
    CHECK(session->BoundWorld() == &bench.LevelWorld());
    const ObjectHandle marker = bench.SpawnMarker();
    REQUIRE(!marker.IsNull());
    CHECK(bench.Read(marker, EditSeededId) == 7);
    REQUIRE(session->Runtime() != nullptr);
    CHECK(session->Runtime()->AttachedInstanceCount() == 1);
    bench.Tick();
    CHECK(bench.list->Count() == 0);

    REQUIRE(bench.scene.levels->Close(true));
    CHECK(session->BoundWorld() == nullptr);
    CHECK(session->Runtime()->AttachedInstanceCount() == 0);
    CHECK(bench.edit.Session() == session);
    CHECK(logs.Warnings() == 0);
}

// 적용 구간(rm-D1): R2는 제자리 교체라 handle·선택이 그대로이고 새 필드가 초기값이다. R3은 같은
// Entity의 새 Actor로 바꾸며 선택과 기록이 새 handle로 옮겨 간다(undo가 새 Actor를 지운다).
TEST(ShellSparksEditScripts_AppliesReloadAndRemaps) {
    Logs logs;
    EditBench bench("apply");
    REQUIRE(bench.Make());
    REQUIRE(bench.Write(bench.firstModule));
    bench.Start();
    REQUIRE(bench.Open());
    const ObjectHandle marker = bench.SpawnMarker();
    REQUIRE(!marker.IsNull());
    REQUIRE(bench.Select(marker));
    World& world = bench.LevelWorld();
    const Guid entity = world.GetEntityId(marker);
    ScriptSession& session = *bench.edit.Session();

    REQUIRE(bench.Write(bench.addedModule));
    bench.SaveCompiled();
    CHECK(!session.ReloadPending());
    CHECK(session.LastReload().error == ErrorCode::None);
    CHECK(bench.Read(marker, EditAddedId) == 5);
    CHECK(bench.Document().Selection().Contains(marker));

    REQUIRE(bench.Write(bench.rebasedModule));
    bench.SaveCompiled();
    CHECK(session.LastReload().error == ErrorCode::None);
    CHECK(session.LastReload().report.regenerated == 1);
    const ObjectHandle fresh = world.FindActorByEntityId(entity);
    REQUIRE(!fresh.IsNull());
    CHECK(fresh != marker);
    CHECK(bench.Read(fresh, EditLevelId) == 3);
    SelectionSet& selection = bench.Document().Selection();
    CHECK(selection.Count() == 1);
    CHECK(selection.Contains(fresh));
    CHECK(!selection.Contains(marker));
    CHECK(bench.list->Count() == 0);

    TransactionHistory& history = bench.Document().History();
    REQUIRE(history.UndoCount() != 0);
    while (history.UndoCount() != 0) {
        REQUIRE(history.Undo());
    }

    CHECK(world.FindActorByEntityId(entity).IsNull());
    CHECK(logs.Warnings() == 0);
}

// 거래가 열린 동안(N3): 적용·프레임 끝·정리를 모두 미루고, 닫힌 뒤 첫 Tick이 적용한다.
TEST(ShellSparksEditScripts_SkipsWhileHistoryBusy) {
    Logs logs;
    EditBench bench("busy");
    REQUIRE(bench.Make());
    REQUIRE(bench.Write(bench.firstModule));
    bench.Start();
    REQUIRE(bench.Open());
    const ObjectHandle marker = bench.SpawnMarker();
    REQUIRE(!marker.IsNull());
    ScriptSession& session = *bench.edit.Session();

    auto token = bench.Document().History().BeginToken("Drag");
    REQUIRE(token);
    REQUIRE(bench.Write(bench.addedModule));
    bench.SaveCompiled();
    CHECK(session.ReloadPending());
    CHECK(bench.Read(marker, EditAddedId) == -1);
    bench.Tick();
    CHECK(session.ReloadPending());

    REQUIRE(token.Value().End());
    bench.Tick();
    CHECK(!session.ReloadPending());
    CHECK(session.LastReload().error == ErrorCode::None);
    CHECK(bench.Read(marker, EditAddedId) == 5);
    CHECK(logs.Warnings() == 0);
}

// 적용할 수 없는 바뀜(f3-D9): 모듈 없는 목록은 표지와 "다시 열기" 알림(Pending, 남음)이다. 레벨을
// 닫으면 World 끝 hook이 새 host를 세우고(새 목록 — 모듈 없음) 알림을 닫는다.
TEST(ShellSparksEditScripts_RebuildsAfterUnsupportedReload) {
    Logs logs;
    EditBench bench("unsupported");
    REQUIRE(bench.Make());
    REQUIRE(bench.Write(bench.firstModule));
    bench.Start();
    REQUIRE(bench.Open());
    REQUIRE(!bench.SpawnMarker().IsNull());
    const ScriptSession* before = bench.edit.Session();

    REQUIRE(bench.folder.WriteList(EditEmptyList));
    bench.SaveCompiled();
    CHECK(bench.edit.RebuildPending());
    CHECK(bench.edit.Session() == before);
    CHECK(bench.OpenNotices() == 1);
    CHECK(bench.LastNoticeIs(EditReopenText, ui::NotificationCompletionState::Pending));
    // 같은 원인이 되풀이돼도 열린 알림은 하나다.
    bench.SaveCompiled();
    CHECK(bench.list->Count() == 1);

    REQUIRE(bench.scene.levels->Close(true));
    CHECK(!bench.edit.RebuildPending());
    REQUIRE(bench.edit.Session() != nullptr);
    CHECK(bench.edit.Session()->ModuleCount() == 0);
    CHECK(bench.OpenNotices() == 0);
    // 경고는 모듈 없는 목록의 reload 거부(두 번)뿐이다.
    CHECK(logs.Warnings() == 2);
    CHECK(logs.Contains("has no modules"));
}

// 레벨 없을 때 다시 세우기(S2): 깨진 목록(session 없음·표지) → 고친 목록 → compile 성공에 그
// 자리에서 다시 세우고 실패 알림을 닫는다. 레벨 없이 온 Unsupported도 그 자리에서 다시 세운다
// ("다시 열기" 알림 없음).
TEST(ShellSparksEditScripts_RebuildsWithoutLevel) {
    Logs logs;
    EditBench bench("nolevel");
    REQUIRE(bench.Make());
    REQUIRE(bench.folder.WriteList(EditBrokenList));
    bench.Start();
    CHECK(bench.edit.Session() == nullptr);
    CHECK(bench.OpenNotices() == 1);

    REQUIRE(bench.Write(bench.firstModule));
    bench.SaveCompiled();
    CHECK(!bench.edit.RebuildPending());
    REQUIRE(bench.edit.Session() != nullptr);
    CHECK(bench.edit.Session()->ModuleCount() == 1);
    CHECK(bench.OpenNotices() == 0);

    REQUIRE(bench.folder.WriteList(EditEmptyList));
    bench.SaveCompiled();
    CHECK(!bench.edit.RebuildPending());
    REQUIRE(bench.edit.Session() != nullptr);
    CHECK(bench.edit.Session()->ModuleCount() == 0);
    CHECK(bench.OpenNotices() == 0);

    // 다시 세운 session에 레벨 World가 묶인다.
    REQUIRE(bench.Write(bench.firstModule));
    bench.SaveCompiled();
    REQUIRE(bench.Open());
    CHECK(bench.edit.Session()->BoundWorld() == &bench.LevelWorld());
    CHECK(!bench.SpawnMarker().IsNull());
}

// 묶기 실패(b-D7): 빈 셸 사전이면 액션 리터럴 링크가 거부되어 레벨 World가 묶이지 않은 채 열린다.
// 실패 알림은 World마다 하나이고 표지가 선다. 에셋 리터럴은 셸 AssetManager가 없다는 글이다(S1).
TEST(ShellSparksEditScripts_BindFailureNotifiesOnce) {
    {
        Logs logs;
        EditBench bench("bindaction");
        REQUIRE(bench.Make());
        REQUIRE(bench.WriteSpecial(EditProgramAction, EditActionManifest));
        bench.Start();
        REQUIRE(bench.edit.Session() != nullptr);
        REQUIRE(bench.Open());
        CHECK(bench.edit.Session()->BoundWorld() == nullptr);
        bench.Tick();
        CHECK(bench.edit.RebuildPending());
        CHECK(bench.list->Count() == 1);
        CHECK(bench.LastNoticeIs(EditLoadFailedText, ui::NotificationCompletionState::Fail));
        bench.Tick();
        bench.Tick();
        CHECK(bench.list->Count() == 1);
    }

    Logs logs;
    EditBench bench("bindasset");
    REQUIRE(bench.Make());
    REQUIRE(bench.WriteSpecial(EditProgramAsset, EditAssetManifest));
    bench.Start();
    REQUIRE(bench.Open());
    CHECK(bench.edit.Session()->BoundWorld() == nullptr);
    bench.Tick();
    CHECK(bench.list->Count() == 1);
    CHECK(bench.LastNoticeIs(EditAssetsText, ui::NotificationCompletionState::Fail));
    CHECK(logs.Errors() == 1);
    // 고칠 수 없는 원인(셸 AssetManager 없음)은 표지를 세우지 않는다 — 다음 저장 compile이 세운다
    // (리뷰 N1).
    CHECK(!bench.edit.RebuildPending());
    bench.SaveCompiled();
    CHECK(bench.edit.RebuildPending());
}

// drain 불완전(rm-D2): drain 전에 적용이 두 번이면(시험이 session에 직접 적용) 기록부가 비고
// 선택이 Reinstanced로 비며 Warning 한 줄이다.
TEST(ShellSparksEditScripts_IncompleteResetsHistory) {
    Logs logs;
    EditBench bench("incomplete");
    REQUIRE(bench.Make());
    REQUIRE(bench.Write(bench.firstModule));
    bench.Start();
    REQUIRE(bench.Open());
    const ObjectHandle marker = bench.SpawnMarker();
    REQUIRE(!marker.IsNull());
    REQUIRE(bench.Select(marker));
    TransactionHistory& history = bench.Document().History();
    CHECK(history.UndoCount() != 0);
    ScriptSession& session = *bench.edit.Session();

    const sparks::BytecodeModule* const addedProgram[] = {bench.addedModule};
    const sparks::BytecodeModule* const firstProgram[] = {bench.firstModule};
    REQUIRE(session.RequestReload(addedProgram, sparks::VmReloadExecutions::Cancel));
    (void)session.ApplyPendingReload();
    REQUIRE(session.RequestReload(firstProgram, sparks::VmReloadExecutions::Cancel));
    (void)session.ApplyPendingReload();
    CHECK(session.LastReload().error == ErrorCode::None);
    const uint32 warnings = logs.Warnings();

    bench.Tick();
    CHECK(history.UndoCount() == 0);
    CHECK(bench.Document().Selection().Count() == 0);
    CHECK(logs.Contains("the undo history was reset"));
    CHECK(logs.Warnings() == warnings + 1);
    // 다음 drain은 깨끗하다.
    bench.Tick();
    CHECK(logs.Warnings() == warnings + 1);
}

// 열린 레벨 없는 적용(b-D6 1·N1): 묶이지 않은 session에 적용하고, 레벨을 열면 새 목록의 형으로
// 묶인다.
TEST(ShellSparksEditScripts_ReloadWithoutLevel) {
    Logs logs;
    EditBench bench("reloadnolevel");
    REQUIRE(bench.Make());
    REQUIRE(bench.Write(bench.firstModule));
    bench.Start();
    ScriptSession& session = *bench.edit.Session();
    REQUIRE(bench.Write(bench.addedModule));
    bench.SaveCompiled();
    CHECK(!session.ReloadPending());
    CHECK(session.LastReload().error == ErrorCode::None);
    CHECK(bench.list->Count() == 0);

    REQUIRE(bench.Open());
    CHECK(session.BoundWorld() == &bench.LevelWorld());
    const ObjectHandle marker = bench.SpawnMarker();
    REQUIRE(!marker.IsNull());
    CHECK(bench.Read(marker, EditAddedId) == 5);
    CHECK(logs.Warnings() == 0);
}

// reload 요청 실패(b-D7): 읽을 수 없는 새 목록은 앞 프로그램을 유지하고 실패 알림이다. 실패가
// 이어져도 열린 실패 알림은 하나다(새 실패가 앞 알림을 바꾼다).
TEST(ShellSparksEditScripts_ReloadFailureNotifiesOnce) {
    Logs logs;
    EditBench bench("reloadfail");
    REQUIRE(bench.Make());
    REQUIRE(bench.Write(bench.firstModule));
    bench.Start();
    const ScriptSession* session = bench.edit.Session();
    REQUIRE(session != nullptr);
    REQUIRE(bench.folder.WriteList(EditBrokenList));
    bench.SaveCompiled();
    CHECK(bench.list->Count() == 1);
    CHECK(bench.LastNoticeIs(EditReloadFailedText, ui::NotificationCompletionState::Fail));
    CHECK(bench.list->Item(0)->SubTextLabel() != nullptr);

    bench.SaveCompiled();
    CHECK(bench.list->Count() == 2);
    CHECK(bench.OpenNotices() == 1);
    CHECK(bench.LastNoticeIs(EditReloadFailedText, ui::NotificationCompletionState::Fail));
    CHECK(bench.edit.Session() == session);
    CHECK(session->ModuleCount() == 1);
    CHECK(!bench.edit.RebuildPending());
}

// 막힌 다시 세우기(S3·리뷰 S1·S2): 옛 클래스 해제가 Busy(시험이 그 형 lease를 쥔다)면 옛 host를
// 닫는 중으로 쥐고 표에서 뺀다 — "다시 열기" 알림을 닫고 막힘 알림 하나를 띄우며 표지는 남는다.
// lease를 놓은 뒤 다음 기회(레벨 없는 저장 compile)가 옛 host를 닫고 새 host를 세운다(같은 TypeId
// 다시 등록).
TEST(ShellSparksEditScripts_BlockedRebuildRetries) {
    Logs logs;
    EditBench bench("blocked");
    REQUIRE(bench.Make());
    REQUIRE(bench.Write(bench.firstModule));
    bench.Start();
    REQUIRE(bench.Open());
    REQUIRE(!bench.SpawnMarker().IsNull());
    REQUIRE(bench.folder.WriteList(EditEmptyList));
    bench.SaveCompiled();
    REQUIRE(bench.edit.RebuildPending());
    CHECK(bench.HasOpenNotice(EditReopenText));

    {
        auto lease = bench.env.types.Acquire(EditMarkerType);
        REQUIRE(lease);
        REQUIRE(bench.scene.levels->Close(true));
        CHECK(bench.edit.RebuildPending());
        CHECK(bench.edit.Session() == nullptr);
        CHECK(bench.outer.Lookup().find(bench.outer.Lookup().context,
                                        SubsystemKeyOf<ScriptSession>()) == nullptr);
        CHECK(bench.OpenNotices() == 1);
        CHECK(bench.HasOpenNotice(EditRebuildBlockedText));
        CHECK(!bench.HasOpenNotice(EditReopenText));
        CHECK(logs.Contains("could not be rebuilt"));
        // 막힌 동안 다시 해 봐도 알림은 하나다.
        bench.SaveCompiled();
        CHECK(bench.OpenNotices() == 1);
        CHECK(bench.edit.Session() == nullptr);
    }

    REQUIRE(bench.Write(bench.firstModule));
    bench.SaveCompiled();
    CHECK(!bench.edit.RebuildPending());
    REQUIRE(bench.edit.Session() != nullptr);
    CHECK(bench.edit.Session()->ModuleCount() == 1);
    CHECK(bench.OpenNotices() == 0);
    REQUIRE(bench.Open());
    CHECK(bench.edit.Session()->BoundWorld() == &bench.LevelWorld());
    CHECK(!bench.SpawnMarker().IsNull());
}

// 종료(f3-D9): 셸이 닫히기 시작한 뒤의 World 끝은 표지가 있어도 다시 세우지 않는다.
TEST(ShellSparksEditScripts_ShutdownDoesNotRebuild) {
    Logs logs;
    EditBench bench("shutdown");
    REQUIRE(bench.Make());
    REQUIRE(bench.Write(bench.firstModule));
    bench.Start();
    REQUIRE(bench.Open());
    const ScriptSession* before = bench.edit.Session();
    REQUIRE(bench.folder.WriteList(EditEmptyList));
    bench.SaveCompiled();
    REQUIRE(bench.edit.RebuildPending());

    bench.edit.BeginShutdown();
    REQUIRE(bench.scene.levels->Close(true));
    CHECK(bench.edit.RebuildPending());
    CHECK(bench.edit.Session() == before);
    CHECK(before->BoundWorld() == nullptr);
}

// 레벨 사본 binder(32.129절 c-D2·c-D3·R4·R5): Start가 장면 hook 표에 binder를 건다(목록이 깨져
// host가 없어도 — 묶지 않은 성공이라 Marker는 모르는 형). 다시 세우면 binder가 새 host를 쓴다.
// 레벨 World가 묶여 있으면 합류만 한다(등록 수 그대로). binder가 묶인 동안 Tick은 적용 구간을
// 건너뛰고(대기 reload 그대로), 레벨 없이 다시 세우기는 막힌다. 풀면 둘 다 진행한다.
TEST(ShellSparksEditScripts_RegistersLevelBinder) {
    Logs logs;
    EditBench bench("binder");
    REQUIRE(bench.Make());
    REQUIRE(bench.folder.WriteList(EditBrokenList));
    bench.Start();
    REQUIRE(bench.edit.LevelBinder() != nullptr);
    const LevelScriptRegistryBinder* binder = bench.FoundBinder();
    REQUIRE(binder != nullptr);
    CHECK(binder == static_cast<const LevelScriptRegistryBinder*>(bench.edit.LevelBinder()));
    uint64 round = 1;
    {
        ObjectRegistry registry(bench.env.allocator, bench.env.types, {EditBinderContext, round++});
        REQUIRE(binder->Bind(registry));
        CHECK(bench.edit.LevelBinder()->IsBound());
        CHECK(!registry.NewObject<Actor>(registry.OwnerAccess(), EditMarkerType));
        REQUIRE(registry.Shutdown(registry.OwnerAccess()));
        binder->Release(registry);
    }

    // 다시 세운 host를 binder가 쓴다(레벨 없음 — 합류 host가 직접 등록한다).
    REQUIRE(bench.Write(bench.firstModule));
    bench.SaveCompiled();
    REQUIRE(bench.edit.Session() != nullptr);
    CHECK(bench.FoundBinder() == binder);
    {
        ObjectRegistry registry(bench.env.allocator, bench.env.types, {EditBinderContext, round++});
        REQUIRE(binder->Bind(registry));
        CHECK(bench.edit.LevelBinder()->IsBound());
        {
            auto marker = registry.NewObject<Actor>(registry.OwnerAccess(), EditMarkerType);
            REQUIRE(marker);
        }

        REQUIRE(registry.Shutdown(registry.OwnerAccess()));
        binder->Release(registry);
        CHECK(!bench.edit.LevelBinder()->IsBound());
    }

    // 레벨 World가 묶이면 합류만 한다. 묶인 동안 Tick은 대기 reload를 적용하지 않는다(R4).
    REQUIRE(bench.Open());
    ScriptSession* session = bench.edit.Session();
    REQUIRE(session->BoundWorld() == &bench.LevelWorld());
    {
        const uint32 registered = bench.env.types.Stats().registeredTypes;
        ObjectRegistry registry(bench.env.allocator, bench.env.types, {EditBinderContext, round++});
        REQUIRE(binder->Bind(registry));
        CHECK(bench.env.types.Stats().registeredTypes == registered);
        {
            auto marker = registry.NewObject<Actor>(registry.OwnerAccess(), EditMarkerType);
            REQUIRE(marker);
        }

        REQUIRE(bench.Write(bench.addedModule));
        bench.edit.OnCompileFinished(ProjectRebuildState::Succeeded, bench.scene.levels.Get());
        CHECK(session->ReloadPending());
        bench.Tick();
        CHECK(session->ReloadPending());
        REQUIRE(registry.Shutdown(registry.OwnerAccess()));
        binder->Release(registry);
    }

    bench.Tick();
    CHECK(!session->ReloadPending());
    REQUIRE(bench.scene.levels->Close(true));

    // 묶인 동안 레벨 없는 다시 세우기는 막힌다(R5 — 옛 host를 닫지 않는다). 풀면 다시 세운다.
    {
        ObjectRegistry registry(bench.env.allocator, bench.env.types, {EditBinderContext, round++});
        REQUIRE(binder->Bind(registry));
        REQUIRE(bench.folder.WriteList(EditEmptyList));
        bench.SaveCompiled();
        CHECK(bench.edit.RebuildPending());
        CHECK(bench.edit.Session() == session);
        CHECK(bench.HasOpenNotice(EditRebuildBlockedText));
        CHECK(logs.Contains("a temporary registry is still bound"));
        REQUIRE(registry.Shutdown(registry.OwnerAccess()));
        binder->Release(registry);
    }

    bench.SaveCompiled();
    CHECK(!bench.edit.RebuildPending());
    REQUIRE(bench.edit.Session() != nullptr);
    CHECK(bench.edit.Session()->ModuleCount() == 0);
    CHECK(bench.FoundBinder() == binder);
}

// 셸 hook 표 binder의 레벨 사본(Docs/Design/LevelPackage/03-SaveLoad.ko.md 3.7절 LP8b2, 32.129절
// c-D4): session이 레벨 World에 묶인 채 Marker와 native payload Actor를 둔 레벨을 저장하면, 셸 에셋
// 세션 복제(복제 hook 임시 Registry)가 셸 binder로 묶여 성공한다. ShellTryout과 같은 Encode(셸 hook
// 표에서 찾은 binder)는 성공하고 native 노드가 하나이며 binder가 풀려 있다. binder가 없으면 native
// 노드 확인 다시 쓰기가 Marker를 만들지 못해 WrongContext다.
TEST(ShellSparksEditScripts_LevelCopiesUseShellBinder) {
    Logs logs;
    EditBench bench("level-copies");
    REQUIRE(bench.Make());
    REQUIRE(bench.Write(bench.firstModule));
    bench.Start();
    REQUIRE(bench.edit.Session() != nullptr);
    REQUIRE(bench.Open());
    World& world = bench.LevelWorld();
    REQUIRE(bench.edit.Session()->BoundWorld() == &world);
    REQUIRE(!bench.SpawnMarker().IsNull());

    SpawnParams params;
    params.level = bench.scene.levels->Level();
    auto holder = world.SpawnActorDeferred<world_fixture::SaveActor>(params);
    REQUIRE(holder);
    auto payload = world.AddComponent<world_fixture::NativePayloadComponent>(holder.Value());
    REQUIRE(payload);
    const uint8 bytes[] = {0x53, 0x42};
    REQUIRE(world.With<world_fixture::NativePayloadComponent>(
        payload.Value(), [&](world_fixture::NativePayloadComponent& value) noexcept {
            return value.payload.TryAppend(Span<const uint8>(bytes, sizeof(bytes))).IsOk();
        }));
    REQUIRE(world.FinishSpawning(holder.Value()));
    REQUIRE(bench.scene.SaveSettled());

    const LevelScriptRegistryBinder* binder = bench.FoundBinder();
    REQUIRE(binder != nullptr);
    AssetOperationReport report(bench.env.allocator);
    REQUIRE(bench.scene.base.session.Duplicate(MainLevelPath, report));
    CHECK(!report.path.IsEmpty());
    CHECK(!bench.edit.LevelBinder()->IsBound());
    // 합류 host가 임시 Registry를 묶고 풀어도 레벨 World 묶음은 그대로다.
    CHECK(bench.edit.Session()->BoundWorld() == &world);

    REQUIRE(SyncLevelsForTryout(world));
    TryoutLevelBody body(bench.env.allocator);
    REQUIRE(EncodeLevelForTryout(bench.env.allocator, world, bench.scene.levels->Level(), binder,
                                 body));
    CHECK(body.nativeNodes.Size() == 1);
    CHECK(!bench.edit.LevelBinder()->IsBound());
    CHECK(bench.edit.Session()->BoundWorld() == &world);
    CHECK(logs.Warnings() == 0);

    TryoutLevelBody refused(bench.env.allocator);
    CHECK(EncodeLevelForTryout(bench.env.allocator, world, bench.scene.levels->Level(), nullptr,
                               refused)
              .Error() == ErrorCode::WrongContext);
    CHECK(refused.bytes.IsEmpty());
    CHECK(logs.Contains("can only be made in the World its script session is bound to"));
    // Warning: Sparks 객체 거절 하나. Error: native 노드 확인·native 복사 실패.
    CHECK(logs.Warnings() == 3);
    CHECK(logs.Errors() == 2);
}

} // namespace shell_sparks_edit_scripts_tests_file
#endif
