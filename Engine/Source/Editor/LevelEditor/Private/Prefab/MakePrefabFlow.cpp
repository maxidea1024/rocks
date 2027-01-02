#include "MakePrefabFlow.h"

#include "../LevelEditorLog.h"
#include "../Outliner/OutlinerLevelTarget.h"
#include "../Outliner/OutlinerView.h"
#include "MakePrefabDialog.h"
#include "MakePrefabNotice.h"
#include "MakePrefabPreferences.h"

#include <Base/Compiler.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <EditorBackend/WorldEditing/WorldCommands.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <EditorFramework/Menus/LevelEditorMenuContext.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>
#include <Localization/Loc.h>
#include <Platform/File.h>
#include <ToolElements/Dialogs/MessageDialog.h>

namespace rocks::editor {

namespace make_prefab_flow_file {

namespace {

constexpr TextLiteral PathTitleText = Loc("LevelEditor.MakePrefab.PathTitle", "Save Prefab As");
constexpr TextLiteral FailureTitleText =
    Loc("LevelEditor.MakePrefab.FailureTitle", "Create from selection failed");
constexpr StringView DefaultFolder = "/Game";
constexpr StringView DefaultName = "NewPrefab";

} // namespace

} // namespace make_prefab_flow_file

using namespace make_prefab_flow_file;

MakePrefabFlow::MakePrefabFlow(Allocator& allocator) noexcept
    : allocator_(allocator), actors_(allocator) {
}

MakePrefabFlow::~MakePrefabFlow() noexcept = default;

void MakePrefabFlow::Cancel() noexcept {
    options_.Reset();
    path_.Reset();
}

bool MakePrefabFlow::CanStart(EditorWorldSource& source,
                              const LevelEditorMenuContext& context) const noexcept {
#if ROCKS_WITH_EDITOR_DATA
    return context.assets != nullptr && context.browsing != nullptr &&
           context.browsing->CanOpenPathDialog() &&
           MakeOutlinerLevelTarget(allocator_, source).AllowsStructure();
#else
    (void)source;
    (void)context;
    return false;
#endif
}

void MakePrefabFlow::Start(const ui::Element& owner, EditorWorldSource& source,
                           const LevelEditorMenuContext& context,
                           Span<const ObjectHandle> actors) noexcept {
    Cancel();
    if (actors.IsEmpty() || !CanStart(source, context)) {
        return;
    }

    actors_.Clear();
    Result<void> started = actors_.TryAppend(actors);
    if (started) {
        owner_ = &owner;
        source_ = &source;
        context_ = &context;
        chosen_ = ReadMakePrefabOptions(context.settings);
        // UE처럼 고른 첫 Actor가 처음 기준이다.
        chosen_.pivotActor = actors_[0];
        if (!chosen_.alwaysShowDialog) {
            AskPath();
            return;
        }

        started = AskOptions(chosen_);
    }

    if (!started) {
        options_.Reset();
        Log::Warning(LogLevelEditor, "The create prefab dialog could not be opened ({Error})",
                     ErrorCodeName(started.Error()));
    }
}

Result<void> MakePrefabFlow::AskOptions(const MakePrefabOptions& initial) noexcept {
    auto dialog = UniquePtr<MakePrefabDialog>::TryMake(allocator_, allocator_);
    if (!dialog) {
        return Result<void>::Failure(dialog.Error());
    }

    options_ = Move(dialog.Value());
    return options_->Show(
        {.from = *owner_,
         .source = *source_,
         .types = context_->types,
         .shaper = context_->shaper,
         .options = initial,
         .reply = MakePrefabDialog::Reply::CreateRaw(this, &MakePrefabFlow::HandleOptions)});
}

void MakePrefabFlow::HandleOptions(bool confirmed, const MakePrefabOptions& chosen) noexcept {
    // 값을 먼저 옮긴다. 창을 놓으면 chosen을 쥔 쪽이 사라질 수 있다.
    chosen_ = chosen;
    options_.Reset();
    if (!confirmed) {
        return;
    }

    WriteMakePrefabOptions(context_->settings, platform::PhysicalFileSystem(), chosen_);
    AskPath();
}

void MakePrefabFlow::AskPath() noexcept {
    auto token = SharedPtr<PathToken>::TryMake(allocator_);
    Result<void> opened = token ? Result<void>::Success() : Result<void>::Failure(token.Error());
    if (opened) {
        path_ = Move(token.Value());
        opened = context_->browsing->OpenPathDialog(
            *owner_,
            {.title = Text(PathTitleText),
             .mode = PathPickerMode::AssetName,
             .defaultFolder = DefaultFolder,
             .defaultName = DefaultName},
            PathDialogCallback::CreateWeakLambda(path_,
                                                 [this](StringView path) noexcept { Make(path); }));
    }

    if (!opened) {
        path_.Reset();
        Log::Warning(LogLevelEditor, "The path of the new prefab could not be asked ({Error})",
                     ErrorCodeName(opened.Error()));
    }
}

void MakePrefabFlow::Make(StringView path) noexcept {
#if ROCKS_WITH_EDITOR_DATA
    // 묻는 동안 레벨이 닫혔거나 게임이 시작됐을 수 있다.
    const OutlinerEditTarget target = MakeOutlinerLevelTarget(allocator_, *source_);
    if (!target.AllowsStructure()) {
        Log::Warning(LogLevelEditor,
                     "The prefab was not created: the level can no longer be edited");
        return;
    }

    CommandHeader header;
    header.document = target.document->Id();
    header.expectedRevision = target.document->Revision();
    MakePrefabRequest request;
    request.actors = actors_.View();
    request.path = path;
    request.pivot = chosen_.pivot;
    request.pivotActor = chosen_.pivotActor;
    MakePrefabFailure failure;
    const CommandResult made =
        target.structure->MakePrefab(header, *context_->assets, request, &failure);
    actors_.Clear();
    if (made.IsSuccess()) {
        return;
    }

    Log::Warning(
        LogLevelEditor, "The prefab {Path} could not be created ({Status}, {Issue}, {Error})", path,
        CommandStatusName(made.status), CommandIssueName(made.issue), ErrorCodeName(made.error));
    ShowFailure(MakePrefabFailureText(allocator_, *target.world, made, failure));
#else
    (void)path;
#endif
}

void MakePrefabFlow::ShowFailure(Text&& message) noexcept {
    auto dialog = SharedPtr<ui::MessageDialog>::TryMake(allocator_, allocator_, context_->shaper,
                                                        OutlinerView::ClipboardPlatform());
    Result<void> shown =
        dialog ? dialog.Value()->Initialize({.category = ui::AppMessageCategory::Error,
                                             .type = ui::AppMessageType::Ok,
                                             .message = Move(message),
                                             .title = Text(FailureTitleText)})
               : Result<void>::Failure(dialog.Error());
    if (shown) {
        // 열린 동안은 창이 대화상자를 쥔다.
        shown = dialog.Value()->Show(*owner_, {});
    }

    if (!shown) {
        Log::Warning(LogLevelEditor, "The create prefab failure could not be shown ({Error})",
                     ErrorCodeName(shown.Error()));
    }
}

} // namespace rocks::editor
