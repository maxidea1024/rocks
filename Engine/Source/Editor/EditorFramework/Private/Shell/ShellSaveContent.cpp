#include "ShellSaveContent.h"

#include "SaveContentList.h"
#include "ShellAssetEditing.h"
#include "ShellMissingReferences.h"

#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/LogicalPath.h>
#include <Core/Diagnostics/Log.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <Localization/Loc.h>
#include <PlatformWindow/Clipboard.h>
#include <ToolElements/Dialogs/CustomDialog.h>
#include <ToolElements/Dialogs/MessageDialog.h>
#include <UiFramework/Text/CommonText.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace {

// Save Content 물음 글자다(Docs/Design/RocksStrata 33.10절 10 — UE PackagesDialogModule 문구).
constexpr TextLiteral SaveContentTitleText = Loc("Shell.SaveContent.Title", "Save Content");
constexpr TextLiteral SaveContentSaveText = Loc("Shell.SaveContent.SaveSelected", "Save Selected");
constexpr TextLiteral SaveContentSaveToolTip =
    Loc("Shell.SaveContent.SaveSelectedToolTip", "Attempt to save the selected content");
constexpr TextLiteral SaveContentDontSaveText = Loc("Shell.SaveContent.DontSave", "Don''t Save");
constexpr TextLiteral SaveContentDontSaveToolTip =
    Loc("Shell.SaveContent.DontSaveToolTip", "Do not save any content");
constexpr TextLiteral SaveContentCancelToolTip = Loc(
    "Shell.SaveContent.CancelToolTip", "Do not save any content and cancel the current operation");
constexpr TextLiteral SaveContentFailedTitleText =
    Loc("Shell.SaveContent.FailedTitle", "Packages Failed To Save");
constexpr TextLiteral SaveContentFailedText =
    Loc("Shell.SaveContent.Failed", "{Name} could not be saved ({Error}, {Diagnostic}).");
constexpr TextLiteral SaveContentFirstFailedText =
    Loc("Shell.SaveContent.FirstFailed",
        "{Name} could not be saved. {Other} must be saved first, but it could not be saved "
        "({Error}, {Diagnostic}).");

// 창 크기와 여백이다(UE FPackagesDialogModule::DEFAULT_WINDOW_SIZE, SPackagesDialog). 단추는 저마다
// 좌우 5라 사이는 10이고 오른쪽 끝에도 5가 남는다.
constexpr Vec2 SaveContentWindowSize{640.0f, 492.0f};
constexpr Vec4 SaveContentPadding{16.0f, 16.0f, 16.0f, 16.0f};
constexpr Vec4 SaveContentButtonArea{0.0f, 16.0f, 5.0f, 0.0f};
constexpr float SaveContentButtonGap = 10.0f;

bool ContainsAsset(Span<const AssetId> ids, AssetId id) noexcept {
    for (const AssetId each : ids) {
        if (each == id) {
            return true;
        }
    }

    return false;
}

} // namespace

ShellSaveContent::ShellSaveContent(Allocator& allocator, ShellAssetEditing& editing,
                                   SharedPtr<ui::TextShaper> shaper) noexcept
    : allocator_(allocator), editing_(editing), shaper_(Move(shaper)), unchecked_(allocator) {
}

ShellSaveContent::~ShellSaveContent() noexcept {
    DetachWindow();
}

void ShellSaveContent::AttachWindow(const SharedPtr<ui::Element>& anchor) noexcept {
    anchor_ = anchor;
}

void ShellSaveContent::DetachWindow() noexcept {
    if (prompt_ && prompt_->IsOpen()) {
        (void)prompt_->Close();
    }

    if (failureDialog_ && failureDialog_->IsOpen()) {
        (void)failureDialog_->Close();
    }

    prompt_.Reset();
    failureDialog_.Reset();
    list_.Reset();
    pending_ = {};
    pendingMissing_ = {};
    anchor_.Reset();
}

bool ShellSaveContent::HasDirty() const noexcept {
    Array<AssetId> dirty(allocator_);
    if (auto collected = editing_.DirtyPackages(dirty); !collected) {
        Log::Warning(LogEditorFramework,
                     "The dirty asset packages could not be listed ({Error}); the exit asks anyway",
                     ErrorCodeName(collected.Error()));
        return true;
    }

    return !dirty.IsEmpty();
}

bool ShellSaveContent::OffersLevel() const noexcept {
    const EditorLevelSession& level = editing_.Levels();
    return saveLevel_.IsBound() && level.IsOpen() && level.IsDirty() && !level.IsReadOnly();
}

Result<void> ShellSaveContent::CollectRows(Array<SaveContentRow>& out,
                                           SaveContentScope scope) const noexcept {
    if (scope != SaveContentScope::Assets && OffersLevel()) {
        if (auto added = AppendRow(editing_.Levels().LevelId(), out); !added) {
            return added;
        }
    }

    if (scope == SaveContentScope::Level) {
        return Result<void>::Success();
    }

    Array<AssetId> dirty(allocator_);
    if (auto collected = editing_.DirtyPackages(dirty); !collected) {
        return collected;
    }

    for (const AssetId id : dirty) {
        if (auto added = AppendRow(id, out); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> ShellSaveContent::AppendRow(AssetId id, Array<SaveContentRow>& out) const noexcept {
    const StringView text = editing_.PathOf(id);
    auto path = ParseLogicalPath(allocator_, text);
    if (!path) {
        return Result<void>::Failure(path.Error());
    }

    SaveContentRow row(allocator_);
    row.id = id;
    auto built = row.name.TryAssign(path.Value().Name());
    if (built) {
        built = row.path.TryAssign(text);
    }

    if (built) {
        built = editing_.Assets().Packages().PendingSaves(id, row.first);
    }

    return built ? out.TryPushBack(Move(row)) : Move(built);
}

Result<void> ShellSaveContent::SaveSelected(Span<const AssetId> ids, SaveContentFailure* failure,
                                            Array<AssetId>* refused,
                                            Span<const EditorApprovedDrop> approvedDrops) noexcept {
    Array<AssetId> done(allocator_);
    Array<AssetId> also(allocator_);
    Array<AssetId> outside(allocator_);
    for (const AssetId id : ids) {
        if (ContainsAsset(done.View(), id)) {
            continue;
        }

        AssetDiagnostic diagnostic;
        auto saved = editing_.Save(id, &diagnostic, &also, approvedDrops);
        // done에 적지 못하면(할당 실패) 한 번 더 저장할 뿐이다. 알림에 적지 못한 것은 로그로
        // 남긴다.
        (void)done.TryAppend(also.View());
        outside.Clear();
        for (const AssetId each : also) {
            if (!ContainsAsset(ids, each) && !outside.TryPushBack(each)) {
                Log::Info(LogEditorFramework, "Asset {Id} was also saved", each);
            }
        }

        editing_.ReportAlsoSaved(id, outside.View(), static_cast<bool>(saved));
        if (!saved) {
            if (failure != nullptr) {
                *failure =
                    SaveContentFailure{.id = id, .error = saved.Error(), .diagnostic = diagnostic};
            }

            if (refused != nullptr && missing_ != nullptr && missing_->IsRefusal(diagnostic) &&
                refused->TryPushBack(id)) {
                continue;
            }

            return saved;
        }
    }

    return Result<void>::Success();
}

void ShellSaveContent::Confirm(Continuation&& next, SaveContentScope scope) noexcept {
    if (IsPrompting()) {
        Log::Info(LogEditorFramework,
                  "A Save Content prompt is already open; the request is ignored");
        return;
    }

    Array<SaveContentRow> rows(allocator_);
    if (auto collected = CollectRows(rows, scope); !collected) {
        // 묻지 못한 변경은 버리지 않는다.
        Log::Error(
            LogEditorFramework,
            "The dirty asset packages could not be listed ({Error}); the request is canceled",
            ErrorCodeName(collected.Error()));
        return;
    }

    if (rows.IsEmpty()) {
        next.ExecuteIfBound();
        return;
    }

    if (!anchor_) {
        Log::Error(LogEditorFramework,
                   "The Save Content prompt has no window; the request is canceled");
        return;
    }

    auto dialog = SharedPtr<ui::CustomDialog>::TryMake(allocator_, allocator_, shaper_);
    Result<void> shown = dialog ? Result<void>::Success() : Result<void>::Failure(dialog.Error());
    SharedPtr<ui::Element> content;
    if (shown) {
        auto built = BuildContent(Move(rows));
        if (built) {
            content = Move(built.Value());
        } else {
            shown = Result<void>::Failure(built.Error());
        }
    }

    if (shown) {
        // 순서는 SaveContentButton이다.
        ui::CustomDialogButton buttons[] = {
            {.text = SaveContentSaveText,
             .toolTip = SaveContentSaveToolTip,
             .role = ui::CustomDialogButtonRole::Confirm,
             .primary = true},
            {.text = SaveContentDontSaveText, .toolTip = SaveContentDontSaveToolTip},
            {.text = ui::CommonText::Cancel,
             .toolTip = SaveContentCancelToolTip,
             .role = ui::CustomDialogButtonRole::Cancel}};
        shown = dialog.Value()->Initialize({.title = SaveContentTitleText,
                                            .content = content,
                                            .buttons = buttons,
                                            .rootPadding = SaveContentPadding,
                                            .buttonAreaPadding = SaveContentButtonArea,
                                            .contentAreaPadding = Vec4{},
                                            .buttonGap = SaveContentButtonGap,
                                            .useScrollBox = false,
                                            .clientSize = SaveContentWindowSize});
    }

    if (shown) {
        pending_ = Move(next);
        prompt_ = dialog.Value();
        ShellSaveContent* self = this;
        shown = prompt_->Show(*anchor_,
                              ui::CustomDialog::ClosedCallback::CreateLambda(
                                  [self](int32 result) noexcept { self->HandleClosed(result); }));
        if (!shown) {
            pending_ = {};
            prompt_.Reset();
        }
    }

    if (!shown) {
        Log::Warning(LogEditorFramework, "The Save Content prompt could not be shown ({Error})",
                     ErrorCodeName(shown.Error()));
    }
}

bool ShellSaveContent::IsPrompting() const noexcept {
    return IsContentOpen() || (missing_ != nullptr && missing_->IsPrompting());
}

bool ShellSaveContent::IsContentOpen() const noexcept {
    return prompt_ && prompt_->IsOpen();
}

ui::CustomDialog* ShellSaveContent::Dialog() const noexcept {
    return IsContentOpen() ? prompt_.Get() : nullptr;
}

SaveContentList* ShellSaveContent::List() const noexcept {
    return IsContentOpen() ? list_.Get() : nullptr;
}

usize ShellSaveContent::RowCount() const noexcept {
    const SaveContentList* list = List();
    return list != nullptr ? list->RowCount() : 0;
}

Result<SharedPtr<ui::Element>>
ShellSaveContent::BuildContent(Array<SaveContentRow>&& rows) noexcept {
    for (SaveContentRow& row : rows) {
        DescribeRow(row);
    }

    auto list = SharedPtr<SaveContentList>::TryMake(allocator_, allocator_, shaper_, Move(rows));
    if (!list) {
        return Result<SharedPtr<ui::Element>>::Failure(list.Error());
    }

    if (auto built = list.Value()->Initialize(); !built) {
        return Result<SharedPtr<ui::Element>>::Failure(built.Error());
    }

    for (usize index = 0; index < list.Value()->RowCount(); ++index) {
        if (ContainsAsset(unchecked_.View(), list.Value()->Row(index).id)) {
            list.Value()->SetChosen(index, false);
        }
    }

    list_ = list.Value();
    return Result<SharedPtr<ui::Element>>::Success(Move(list.Value()));
}

void ShellSaveContent::DescribeRow(SaveContentRow& row) const noexcept {
    EditorAssetSession& assets = editing_.Assets();
    auto path = ParseLogicalPath(allocator_, row.path.View());
    if (!path || !assets.Layout().TryMakeFilePath(path.Value(), row.file)) {
        row.file.Clear();
    }

    EditorPackageSet& packages = assets.Packages();
    const EditorPackageInfo* package = packages.Find(row.id);
    if (kinds_ == nullptr || package == nullptr) {
        return;
    }

    // 종류는 대표 객체의 형식으로 찾는다(색인에 없는 새 패키지도 같다).
    auto object = packages.Registry().FindChild(packages.Access(), package->package, "");
    if (!object) {
        return;
    }

    auto type = packages.Registry().AcquireType(packages.Access(), object.Value());
    const AssetKindDesc* kind = type ? kinds_->Find(type.Value().Id()) : nullptr;
    if (kind != nullptr) {
        row.typeName = kind->displayName.Clone();
        row.icon = kind->icon;
        row.tint = kind->tint;
    }
}

void ShellSaveContent::HandleClosed(int32 result) noexcept {
    Continuation next = Move(pending_);
    if (result == static_cast<int32>(SaveContentButton::Save)) {
        SaveChosen(Move(next));
    } else if (result == static_cast<int32>(SaveContentButton::DontSave)) {
        Log::Info(LogEditorFramework, "Save Content: the dirty asset packages are not saved");
        next.ExecuteIfBound();
    } else {
        Log::Info(LogEditorFramework, "The Save Content prompt was canceled");
    }
}

void ShellSaveContent::SaveChosen(Continuation&& next) noexcept {
    Array<AssetId> chosen(allocator_);
    Result<void> saved = Result<void>::Success();
    unchecked_.Clear();
    // 레벨은 에셋과 다른 길로 저장한다. 에셋 행에는 열린 레벨이 나오지 않으므로 id로 가른다.
    const AssetId level = editing_.Levels().LevelId();
    bool savesLevel = false;
    for (usize index = 0; saved && index < list_->RowCount(); ++index) {
        const AssetId id = list_->Row(index).id;
        if (!list_->IsChosen(index)) {
            saved = unchecked_.TryPushBack(id);
        } else if (id == level) {
            savesLevel = true;
        } else {
            saved = chosen.TryPushBack(id);
        }
    }

    if (!saved) {
        Log::Error(LogEditorFramework, "Out of memory while saving the chosen content");
        return;
    }

    if (savesLevel && (!saveLevel_.IsBound() || !saveLevel_.Execute())) {
        return;
    }

    SaveAssets(chosen.View(), {}, Move(next));
}

void ShellSaveContent::SaveAssets(Span<const AssetId> ids,
                                  Span<const EditorApprovedDrop> approvedDrops,
                                  Continuation&& next) noexcept {
    SaveContentFailure failure;
    Array<AssetId> refused(allocator_);
    if (auto saved = SaveSelected(ids, &failure, &refused, approvedDrops); !saved) {
        const StringView first = editing_.FailedFirstPath(failure.id, failure.diagnostic);
        Log::Error(LogEditorFramework,
                   "Save Content: '{Path}' could not be saved ({Error}, {Diagnostic}) while saving "
                   "'{Chosen}'; the operation is canceled",
                   first.IsEmpty() ? editing_.PathOf(failure.id) : first,
                   ErrorCodeName(failure.error), AssetDiagnosticName(failure.diagnostic.code),
                   editing_.PathOf(failure.id));
        ShowFailure(failure);
        return;
    }

    if (!refused.IsEmpty()) {
        AskMissing(refused.View(), failure, Move(next));
        return;
    }

    Log::Info(LogEditorFramework, "Save Content: saved {Count} asset packages", ids.Size());
    next.ExecuteIfBound();
}

void ShellSaveContent::AskMissing(Span<const AssetId> refused, const SaveContentFailure& failure,
                                  Continuation&& next) noexcept {
    // 열린 물음의 답을 기다리는 일을 덮어쓰지 않는다.
    if (missing_ != nullptr && missing_->IsPrompting()) {
        Log::Info(LogEditorFramework,
                  "The missing references prompt is already open; the request is ignored");
        return;
    }

    Result<void> asked = Result<void>::Failure(ErrorCode::NotReady);
    if (missing_ != nullptr && anchor_) {
        pendingMissing_ = Move(next);
        ShellSaveContent* self = this;
        asked = missing_->Ask(*anchor_, refused,
                              ShellMissingReferences::SaveCallback::CreateLambda(
                                  [self](const MissingReferencesAnswer& answer) noexcept {
                                      self->HandleMissingAnswer(answer);
                                  }),
                              ShellMissingReferences::CancelCallback::CreateLambda(
                                  [self]() noexcept { self->pendingMissing_ = {}; }));
    }

    if (!asked) {
        pendingMissing_ = {};
        ShowFailure(failure);
    }
}

void ShellSaveContent::HandleMissingAnswer(const MissingReferencesAnswer& answer) noexcept {
    Continuation next = Move(pendingMissing_);
    if (!answer.isComplete) {
        Log::Info(LogEditorFramework,
                  "Save Content: some assets have empty references that must be assigned before "
                  "saving; the operation is canceled");
        next = {};
    }

    SaveAssets(answer.assets, answer.drops, Move(next));
}

Text SaveContentFailureText(StringView name, StringView first,
                            const SaveContentFailure& failure) noexcept {
    const Text error = Text::FromValue(ErrorCodeName(failure.error));
    const Text diagnostic = Text::FromValue(AssetDiagnosticName(failure.diagnostic.code));
    // 패턴이 쓰지 않는 인자를 넘기면 Text::Format이 멈춘다. Other는 그것을 쓰는 글에만 넘긴다.
    return first.IsEmpty()
               ? Text::Format(SaveContentFailedText, {{"Name", Text::FromValue(name)},
                                                      {"Error", error},
                                                      {"Diagnostic", diagnostic}})
               : Text::Format(SaveContentFirstFailedText, {{"Name", Text::FromValue(name)},
                                                           {"Other", Text::FromValue(first)},
                                                           {"Error", error},
                                                           {"Diagnostic", diagnostic}});
}

void ShellSaveContent::ShowFailure(const SaveContentFailure& failure) noexcept {
    if (!anchor_) {
        return;
    }

    const StringView first = editing_.FailedFirstPath(failure.id, failure.diagnostic);
    const Text message = SaveContentFailureText(editing_.PathOf(failure.id), first, failure);
    auto dialog = SharedPtr<ui::MessageDialog>::TryMake(
        allocator_, allocator_, shaper_,
        ui::Platform{.readClipboardText = &platform::ReadClipboardText,
                     .writeClipboardText = &platform::WriteClipboardText});
    Result<void> shown = dialog ? Result<void>::Success() : Result<void>::Failure(dialog.Error());
    if (shown) {
        shown = dialog.Value()->Initialize({.category = ui::AppMessageCategory::Error,
                                            .type = ui::AppMessageType::Ok,
                                            .message = message.Clone(),
                                            .title = SaveContentFailedTitleText});
    }

    if (shown) {
        failureDialog_ = dialog.Value();
        shown = failureDialog_->Show(*anchor_, ui::MessageDialog::ResultCallback::CreateLambda(
                                                   [](ui::AppReturnType) noexcept {}));
    }

    if (!shown) {
        Log::Warning(LogEditorFramework,
                     "The Save Content failure message could not be shown ({Error})",
                     ErrorCodeName(shown.Error()));
    }
}

} // namespace rocks::editor
