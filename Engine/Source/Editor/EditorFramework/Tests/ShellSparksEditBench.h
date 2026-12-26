#pragma once

#include "../../../Runtime/ScriptGame/Tests/ScriptProgramFolder.h"
#include "../../../Runtime/ScriptRuntime/Tests/ScriptRuntimeTestSupport.h"
#include "../../../Runtime/ScriptWorld/Tests/ScriptWorldTestSupport.h"
#include "../../EditorBackend/Tests/EditorLevelSessionTestSupport.h"
#include "../Private/Shell/ShellOuterSubsystems.h"
#include "../Private/Shell/ShellSparksEditScripts.h"

#include <EditorFramework/Notifications/EditorNotifications.h>

#include <AssetTestFixtures/ScriptSoftAssets.generated.h>
#include <AssetTestFixtures/ScriptSoftAssets.h>
#include <Base/Compiler.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/Selection/SelectionSet.h>
#include <EditorBackend/Selection/SelectionTypes.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <LevelAssetsEditor/LevelScriptHooks.h>
#include <Object/PropertyPath.h>
#include <Projects/ProjectPluginSet.h>
#include <ScriptLevelHooks/ScriptAssetIndexLookup.h>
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

// 레벨 편집 Sparks 소유자 시험 장면이다(Docs/Design/ScriptRuntime/38-EI6f3b.ko.md 32.128절,
// 39-EI6f3c.ko.md 32.130절 c3-D1): 실제 레벨 세션(EditorBackend 시험 장면)에 셸 바깥 subsystem 표와
// World 끝 hook을 잇고, 임시 폴더의 프로그램 목록으로 session을 세운다. ShellSparksEditScripts·
// ShellSparksEndToEnd 시험이 같이 쓴다.
#if ROCKS_WITH_EDITOR_DATA
namespace rocks::shell_sparks_edit_test {

using namespace rocks::editor;
using namespace rocks::editor_level_session_test;
using namespace rocks::test::script_runtime;
using rocks::test::script_game::ProgramFolderFiles;

inline constexpr StringView EditCatalogOwner = "ShellSparksEditScriptsTests";

inline constexpr StringView EditSchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Actor", "id": @{Actor}, "kind": "object", "scriptExtensible": true },
{ "name": "ScriptPack", "id": @{ScriptPack}, "kind": "asset" }
] })";

inline constexpr StringView EditProgram = R"(class Marker : Actor {
    var Seeded: int = 7;
}
)";

// 필드를 더한 revision이다(R2 — 제자리 교체).
inline constexpr StringView EditProgramAdded = R"(class Marker : Actor {
    var Seeded: int = 7;
    var Added: int = 5;
}
)";

// 기반을 새 Sparks 클래스로 바꾼 revision이다(R3 — 재생성).
inline constexpr StringView EditProgramRebased = R"(open class Base : Actor {
    var Level: int = 3;
}

class Marker : Base {
    var Seeded: int = 7;
    var Added: int = 5;
}
)";

// 입력 액션 리터럴을 쓴다(빈 셸 사전이면 첫 묶기 링크가 거부된다).
inline constexpr StringView EditProgramAction = R"(class Signal : Actor {
    var Jump: InputAction = Action("Jump");
}
)";

// 에셋 리터럴 기본값과 저장하는 하드 에셋 필드를 쓴다(색인에 `/Game/P1`이 없으면 첫 묶기 링크가
// 거부된다 — 51장 ea-D5).
inline constexpr StringView EditProgramAsset = R"(class Packed : Actor {
    var Pack: Soft<ScriptPack>? = Asset("/Game/P1");
    @edit var Held: ScriptPack? = null;
}
)";

inline constexpr StringView EditManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Marker", "id": "00000000000000000000000000000e01", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Marker.Seeded", "id": "00000000000000000000000000000e11", "aliases": [], "retired": false }
] })json";

inline constexpr StringView EditAddedManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Marker", "id": "00000000000000000000000000000e01", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Marker.Seeded", "id": "00000000000000000000000000000e11", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Marker.Added", "id": "00000000000000000000000000000e15", "aliases": [], "retired": false }
] })json";

inline constexpr StringView EditRebasedManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Marker", "id": "00000000000000000000000000000e01", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Base", "id": "00000000000000000000000000000e02", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Marker.Seeded", "id": "00000000000000000000000000000e11", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Marker.Added", "id": "00000000000000000000000000000e15", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Base.Level", "id": "00000000000000000000000000000e16", "aliases": [], "retired": false }
] })json";

inline constexpr StringView EditActionManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Signal", "id": "00000000000000000000000000000f01", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Signal.Jump", "id": "00000000000000000000000000000f11", "aliases": [], "retired": false }
] })json";

inline constexpr StringView EditAssetManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Packed", "id": "00000000000000000000000000000f02", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Packed.Pack", "id": "00000000000000000000000000000f12", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Packed.Held", "id": "00000000000000000000000000000f13", "aliases": [], "retired": false }
] })json";

// 모듈 없는 목록이다(지금 session에 적용할 수 없는 바뀜 — Unsupported).
inline constexpr StringView EditEmptyList = "{\"format\": 1, \"modules\": []}\n";
// 읽을 수 없는 목록이다.
inline constexpr StringView EditBrokenList = "not a program list";

inline constexpr TypeId EditMarkerType{0, 0xe01};
inline constexpr TypeId EditPackedType{0, 0xf02};
inline constexpr Guid EditPackId{0, 0xf12};
inline constexpr Guid EditHeldId{0, 0xf13};
inline constexpr Guid EditSeededId{0, 0xe11};
inline constexpr Guid EditAddedId{0, 0xe15};
inline constexpr Guid EditLevelId{0, 0xe16};
// 레벨 사본 임시 Registry 문맥의 상위 값이다.
inline constexpr uint64 EditBinderContext = 0x53424e44ull;

// 알림 글이다(원문 — 시험 shaper가 원문을 그대로 쓴다).
inline constexpr StringView EditLoadFailedText =
    "Sparks scripts failed to load in the level editor — fix the errors and reopen the level";
inline constexpr StringView EditReopenText = "Reopen the level to apply the Sparks changes";
inline constexpr StringView EditReloadFailedText =
    "Sparks reload failed in the level editor — previous revision kept";
inline constexpr StringView EditRebuildBlockedText =
    "Sparks scripts could not be rebuilt — close the objects that use them or restart the editor";

// 알림 글자 폭과 시험 창 크기다(셰이핑 결과는 보지 않는다).
inline constexpr float EditGlyphAdvance = 8.0f;
inline constexpr Vec2 EditArea{800, 600};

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

        auto madeLookup = UniquePtr<ScriptAssetIndexLookup>::TryMake(
            env.allocator, env.allocator, scene.base.session.Service().Index());
        if (!madeLookup) {
            return FailWith("scene", "asset lookup");
        }

        lookup = Move(madeLookup.Value());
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

    // 편집 bridge의 에셋 재료다(프로젝트 색인 — 셸 viewport 장면이 서지 않은 것처럼 AssetManager는
    // 없다).
    ShellSparksEditAssets Assets() const noexcept {
        return {.lookup = lookup.Get()};
    }

    // 폴더의 목록으로 session을 세운다(셸 Start와 같다).
    void Start() noexcept {
        edit.StartProgram(folder.listPath.View(), scene.base.session.Layout(), plugins, Assets(),
                          Level());
    }

    // 프로젝트에 ScriptPack 에셋을 만들어 저장하고 닫는다.
    bool CreatePack(StringView text, uint64 id) noexcept {
        auto path = ParseLogicalPath(env.allocator, text);
        auto scope = scene.base.session.BeginWrite();
        EditorPackageSet& packages = scene.base.session.Packages();
        return path && scope &&
               packages.Create(path.Value(), GeneratedType<asset_fixture::ScriptPack>::Id(),
                               FixedId(id)) &&
               packages.Save(FixedId(id), scope.Value().Lock(), EditorSaveOptions{}) &&
               packages.Close(FixedId(id));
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
        return SpawnType(EditMarkerType);
    }

    // 열린 레벨에 type Actor를 기록과 함께 Spawn한다(실패면 null).
    ObjectHandle SpawnType(TypeId type) noexcept {
        SpawnParams params;
        params.level = scene.levels->Level();
        auto spawned = scene.levels->StructureCommands().SpawnActor(scene.Header(), type, params);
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

    // 레벨 World 객체의 에셋 필드가 id 에셋(0이면 빈 참조)인지다.
    bool AssetIs(ObjectHandle object, Guid field, uint64 id) noexcept {
        FieldValue value(env.allocator);
        const PathStep step{field};
        auto read = PathRead(LevelWorld().Objects(), LevelWorld().Access(), object,
                             PropertyPath{Span<const PathStep>(&step, 1)}, value);
        if (!read) {
            return FailWith("asset", ErrorCodeName(read.Error()));
        }

        return value.kind == ValueKind::SoftObjectReference &&
               value.guid == (id == 0 ? Guid{} : FixedId(id).value);
    }

    // 레벨 World 객체의 에셋 필드에 id 에셋을 쓴다(Details의 에셋 고르기와 같은 엔진 쓰기).
    Result<void> WriteAsset(ObjectHandle object, Guid field, uint64 id) noexcept {
        FieldValue value(env.allocator);
        value.kind = ValueKind::SoftObjectReference;
        value.guid = FixedId(id).value;
        const PathStep step{field};
        return PathWrite(LevelWorld().Objects(), LevelWorld().Access(), object,
                         PropertyPath{Span<const PathStep>(&step, 1)}, value);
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
    // 편집 bridge가 빌린다(edit보다 나중에 없앤다).
    UniquePtr<ScriptAssetIndexLookup> lookup;
    // 켜진 플러그인이 없는 목록이다.
    ProjectPluginSet plugins;
    ShellSparksEditScripts edit;
};

} // namespace rocks::shell_sparks_edit_test
#endif
