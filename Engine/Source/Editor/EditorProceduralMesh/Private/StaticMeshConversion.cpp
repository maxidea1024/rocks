#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "EditorProceduralMeshLog.h"
#include "StaticMeshConversion.h"
#include "StaticMeshConversionDialogs.h"
#include "StaticMeshDraft.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/LogicalPath.h>
#include <AssetRuntime/AssetDiagnostic.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <Localization/Loc.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Object/NativeClass.h>
#include <UiCore/Element.h>
#include <UiFramework/Application/Application.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral PathTitleText =
    Loc("ProceduralMeshEditor.CreateStaticMesh.PathTitle", "Choose New Static Mesh Location");
constexpr TextLiteral NothingToSaveText =
    Loc("ProceduralMeshEditor.CreateStaticMesh.NothingToSave",
        "This procedural mesh has no triangles to save as a static mesh.");
constexpr TextLiteral ReadFailedText =
    Loc("ProceduralMeshEditor.CreateStaticMesh.ReadFailed",
        "This procedural mesh could not be read as a static mesh ({Error}).");
constexpr TextLiteral AskFailedText =
    Loc("ProceduralMeshEditor.CreateStaticMesh.AskFailed",
        "The location of the new static mesh could not be chosen ({Error}).");
constexpr TextLiteral PathTakenText = Loc("ProceduralMeshEditor.CreateStaticMesh.PathTaken",
                                          "The path ''{Path}'' is already in use.");
constexpr TextLiteral NumericNameText =
    Loc("ProceduralMeshEditor.CreateStaticMesh.NumericName",
        "The path ''{Path}'' cannot be used because the asset name has only digits.");
constexpr TextLiteral CreateFailedText =
    Loc("ProceduralMeshEditor.CreateStaticMesh.CreateFailed",
        "The static mesh ''{Path}'' could not be created ({Error}, {Diagnostic}).");

// 처음 폴더와 색인에 그 폴더가 없을 때 쓰는 폴더, 처음 이름이다(UE도 /Game/Meshes와 ProcMesh다).
constexpr StringView DefaultFolder = "/Game/Meshes";
constexpr StringView RootFolder = "/Game";
constexpr StringView DefaultName = "ProcMesh";

// 경로를 묻는 동안 살아 있는 값이다. 경로 대화 상자의 콜백이 쥐고, 취소하면 함께 사라진다.
struct PendingConversion {
    PendingConversion(Allocator& allocatorIn, EditorAssetSession& assetsIn,
                      const SharedPtr<StaticMeshConversionDialogs>& dialogsIn) noexcept
        : allocator(allocatorIn), assets(assetsIn), dialogs(dialogsIn), draft(allocatorIn) {
    }

    Allocator& allocator;
    EditorAssetSession& assets;
    SharedPtr<StaticMeshConversionDialogs> dialogs;
    // 누른 단추가 붙어 있던 창의 루트다. 단추는 Details가 다시 지어지면 사라진다.
    WeakPtr<ui::Element> window;
    StaticMeshDraft draft;
};

void ShowConversionError(StaticMeshConversionDialogs& dialogs, const ui::Element& from,
                         Text&& message) noexcept {
    if (auto shown = dialogs.ShowError(from, Move(message)); !shown) {
        Log::Warning(LogEditorProceduralMesh,
                     "The static mesh error could not be shown in a dialog ({Error})",
                     ErrorCodeName(shown.Error()));
    }
}

void ShowConversionError(const PendingConversion& pending, Text&& message) noexcept {
    const SharedPtr<ui::Element> window = pending.window.Lock();
    if (!window) {
        Log::Warning(LogEditorProceduralMesh,
                     "The static mesh error could not be shown because its window was closed");
        return;
    }

    ShowConversionError(*pending.dialogs, *window, Move(message));
}

bool IsIndexedFolder(const AssetIndex& index, const LogicalPath& folder) noexcept {
    for (usize at = 0; at < index.FolderCount(); ++at) {
        if (index.FolderAt(at).key.View() == folder.Key()) {
            return true;
        }
    }

    return false;
}

// 경로 대화 상자의 처음 폴더와 비어 있는 이름이다.
Result<void> FindDefaults(Allocator& allocator, EditorAssetSession& assets, StringView& folder,
                          String& name) noexcept {
    auto meshes = ParseLogicalPath(allocator, DefaultFolder);
    if (!meshes) {
        return Result<void>::Failure(meshes.Error());
    }

    folder = IsIndexedFolder(assets.Service().Index(), meshes.Value()) ? DefaultFolder : RootFolder;
    String candidate(allocator);
    if (!candidate.TryAssign(folder) || !candidate.TryAppend("/") ||
        !candidate.TryAppend(DefaultName)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    String free(allocator);
    AssetOperationReport report(allocator);
    if (auto found = assets.FindFreePath(candidate.View(), {}, free, report); !found) {
        return found;
    }

    auto parsed = ParseLogicalPath(allocator, free.View());
    return parsed ? name.TryAssign(parsed.Value().Name()) : Result<void>::Failure(parsed.Error());
}

// 두 논리 경로가 같은 에셋을 가리키는지다. 읽을 수 없는 경로면 거짓이다.
bool IsSamePath(Allocator& allocator, StringView a, StringView b) noexcept {
    auto first = ParseLogicalPath(allocator, a);
    auto second = ParseLogicalPath(allocator, b);
    return first && second && first.Value().Key() == second.Value().Key();
}

// path 그대로 만들 수 있는지다. 대화 상자는 색인만 보므로 디스크까지 다시 본다. 만들 수 없으면
// 까닭을 알린다. 만들기는 차 있는 경로에 번호를 붙이므로 먼저 거른다.
bool CheckPath(const PendingConversion& pending, StringView path) noexcept {
    AssetOperationReport report(pending.allocator);
    String free(pending.allocator);
    Result<bool> available = pending.assets.IsPathAvailable(path, report);
    Result<void> checked =
        available ? Result<void>::Success() : Result<void>::Failure(available.Error());
    if (checked && available.Value()) {
        checked = pending.assets.FindFreePath(path, {}, free, report);
    }

    if (!checked) {
        Log::Error(LogEditorProceduralMesh,
                   "The static mesh path '{Path}' could not be checked ({Error}, {Diagnostic})",
                   path, ErrorCodeName(checked.Error()),
                   AssetDiagnosticName(report.diagnostic.code));
        ShowConversionError(
            pending,
            Text::Format(
                CreateFailedText,
                {{"Path", Text::FromValue(path)},
                 {"Error", Text::FromValue(ErrorCodeName(checked.Error()))},
                 {"Diagnostic", Text::FromValue(AssetDiagnosticName(report.diagnostic.code))}}));
        return false;
    }

    if (!available.Value()) {
        Log::Warning(LogEditorProceduralMesh, "The static mesh path '{Path}' is already in use",
                     path);
        ShowConversionError(pending,
                            Text::Format(PathTakenText, {{"Path", Text::FromValue(path)}}));
        return false;
    }

    // 비었는데도 다른 경로가 나오는 것은 숫자로만 된 이름뿐이다(복제 이름 규칙).
    if (!IsSamePath(pending.allocator, free.View(), path)) {
        Log::Warning(LogEditorProceduralMesh,
                     "The static mesh path '{Path}' has a name with only digits", path);
        ShowConversionError(pending,
                            Text::Format(NumericNameText, {{"Path", Text::FromValue(path)}}));
        return false;
    }

    return true;
}

// path에 에셋을 만들고, 만드는 동안 연 머티리얼 패키지를 닫는다.
Result<void> CreateFromDraft(const PendingConversion& pending, StringView path,
                             AssetOperationReport& report) noexcept {
    EditorPackageSet& packages = pending.assets.Packages();
    Array<AssetId> before(pending.allocator);
    if (auto collected = packages.CollectOpen(before); !collected) {
        return collected;
    }

    const StaticMeshDraft* draft = &pending.draft;
    const Result<void> created = pending.assets.CreateAsset(
        path, ObjectTypeIdOf<StaticMesh>(),
        AssetCreateInitializer::CreateLambda([draft](const AssetCreateInitArgs& args) noexcept {
            return WriteStaticMeshDraft(*draft, args);
        }),
        report);
    if (auto closed = packages.CloseTemporary(before.View()); !closed) {
        Log::Warning(LogEditorProceduralMesh,
                     "The materials opened for the static mesh '{Path}' could not be closed "
                     "({Error})",
                     path, ErrorCodeName(closed.Error()));
    }

    return created ? Result<void>::Success() : Result<void>::Failure(created.Error());
}

void CreateAtPath(const PendingConversion& pending, StringView path) noexcept {
    if (!CheckPath(pending, path)) {
        return;
    }

    AssetOperationReport report(pending.allocator);
    if (auto created = CreateFromDraft(pending, path, report); !created) {
        Log::Error(LogEditorProceduralMesh,
                   "The static mesh '{Path}' could not be created ({Error}, {Diagnostic})", path,
                   ErrorCodeName(created.Error()), AssetDiagnosticName(report.diagnostic.code));
        ShowConversionError(
            pending,
            Text::Format(
                CreateFailedText,
                {{"Path", Text::FromValue(path)},
                 {"Error", Text::FromValue(ErrorCodeName(created.Error()))},
                 {"Diagnostic", Text::FromValue(AssetDiagnosticName(report.diagnostic.code))}}));
        return;
    }

    Log::Info(LogEditorProceduralMesh, "Created the static mesh '{Path}' from a procedural mesh",
              report.path.View());
}

} // namespace

void StartStaticMeshConversion(Allocator& allocator, const ProceduralMeshComponent& component,
                               const ui::Element& from, EditorAssetSession& assets,
                               const SharedPtr<StaticMeshConversionDialogs>& dialogs) noexcept {
    const auto fail = [&](const TextLiteral& text, ErrorCode error) noexcept {
        Log::Error(LogEditorProceduralMesh,
                   "The procedural mesh could not be saved as a static mesh ({Error})",
                   ErrorCodeName(error));
        ShowConversionError(*dialogs, from,
                            Text::Format(text, {{"Error", Text::FromValue(ErrorCodeName(error))}}));
    };

    auto made = SharedPtr<PendingConversion>::TryMake(allocator, allocator, assets, dialogs);
    if (!made) {
        fail(ReadFailedText, made.Error());
        return;
    }

    const SharedPtr<PendingConversion>& pending = made.Value();
    if (auto read = ReadStaticMeshDraft(component, pending->draft); !read) {
        if (read.Error() == ErrorCode::NotFound) {
            Log::Warning(LogEditorProceduralMesh,
                         "The procedural mesh has no triangles to save as a static mesh");
            ShowConversionError(*dialogs, from, Text(NothingToSaveText));
        } else {
            fail(ReadFailedText, read.Error());
        }

        return;
    }

    if (ui::Application* application = ui::Application::Find(from)) {
        pending->window = application->GetRoot();
    }

    StringView folder;
    String name(allocator);
    Result<void> asked = FindDefaults(allocator, assets, folder, name);
    if (asked) {
        asked =
            dialogs->AskPath(from,
                             {.title = Text(PathTitleText),
                              .mode = PathPickerMode::AssetName,
                              .defaultFolder = folder,
                              .defaultName = name.View()},
                             PathDialogCallback::CreateLambda([pending](StringView path) noexcept {
                                 CreateAtPath(*pending, path);
                             }));
    }

    if (!asked) {
        fail(AskFailedText, asked.Error());
    }
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
