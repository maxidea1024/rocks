#include "AssetBrowsingRequest.h"

#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>
#include <EditorFramework/Shell/ShellExtensions.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <ToolElements/Dialogs/CustomDialog.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Text/CommonText.h>

// 셸 에셋 브라우저 연결의 선택기 몫이다(Docs/Design/RocksStrata 33.13절 4 — UE
// IContentBrowserSingleton::CreateAssetPicker·CreateOpenAssetDialog).
namespace rocks::editor {

namespace {

// UE SAssetDialog "Open" 단추다(SAssetDialog.cpp 152행).
constexpr TextLiteral PickerDialogOpenText = Loc("AssetPicker.Open", "Open");
// 단추 번호다(Open, Cancel 순).
constexpr usize PickerDialogOpenButton = 0;

// 열린 대화상자 하나의 상태다(선택기 알림과 닫힘 콜백이 같이 쥔다 — 대화상자는 약하게).
struct PickerDialogState {
    PickerDialogState(Allocator& allocator, const SharedPtr<AssetBrowsingRequest>& asked) noexcept
        : selected(allocator), request(asked) {
    }

    Array<AssetId> selected;
    SharedPtr<AssetBrowsingRequest> request;
    WeakPtr<ui::CustomDialog> dialog{};
};

void KeepPickerSelection(PickerDialogState& state, Span<const AssetId> ids) noexcept {
    state.selected.Clear();
    if (!state.selected.TryAppend(ids)) {
        Log::Warning(LogEditorFramework, "The asset picker dialog could not keep the selection");
        state.selected.Clear();
    }

    if (auto dialog = state.dialog.Lock()) {
        if (auto enabled =
                dialog->SetButtonEnabled(PickerDialogOpenButton, !state.selected.IsEmpty());
            !enabled) {
            Log::Warning(LogEditorFramework,
                         "The asset picker dialog Open button could not be updated ({Error})",
                         ErrorCodeName(enabled.Error()));
        }
    }
}

} // namespace

void ShellAssetBrowsing::SetPickerSource(ShellExtensions* extensions,
                                         AssetPickerArgs&& args) noexcept {
    extensions_ = extensions;
    pickerArgs_ = Move(args);
    pickerArgs_.lease = {};
}

bool ShellAssetBrowsing::CanMakeAssetPicker() const noexcept {
    return extensions_ != nullptr && extensions_->HasAssetPicker() &&
           pickerArgs_.allocator != nullptr && pickerArgs_.assets != nullptr && pickerArgs_.shaper;
}

bool ShellAssetBrowsing::CanShowReferences() const noexcept {
    return extensions_ != nullptr && extensions_->HasReferenceViewer();
}

Result<void> ShellAssetBrowsing::ShowReferences(Span<const AssetId> assets) noexcept {
    if (extensions_ == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return extensions_->ShowReferences(assets);
}

Result<SharedPtr<ui::Element>>
ShellAssetBrowsing::MakeAssetPicker(AssetPickerConfig&& config) noexcept {
    if (!CanMakeAssetPicker()) {
        return Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotFound);
    }

    return extensions_->MakeAssetPicker(pickerArgs_, Move(config));
}

Result<AssetBrowsingToken>
ShellAssetBrowsing::OpenAssetPicker(const ui::Element& owner,
                                    AssetPickerDialogArgs&& args) noexcept {
    using Opened = Result<AssetBrowsingToken>;
    // 실패하면 받은 함수도 돌아가기 전에 사라진다.
    AssetPickerDialogArgs asked = Move(args);
    auto request = SharedPtr<AssetBrowsingRequest>::TryMake(allocator_);
    if (!request) {
        return Opened::Failure(request.Error());
    }

    request.Value()->onChosen = Move(asked.onChosen);
    request.Value()->onCancelled = Move(asked.onCancelled);
    if (auto shown = ShowPickerDialog(owner, Move(asked), request.Value()); !shown) {
        request.Value()->Cancel();
        return Opened::Failure(shown.Error());
    }

    return Opened::Success(AssetBrowsingToken(request.Value()));
}

Result<void>
ShellAssetBrowsing::ShowPickerDialog(const ui::Element& owner, AssetPickerDialogArgs&& args,
                                     const SharedPtr<AssetBrowsingRequest>& request) noexcept {
    auto state = SharedPtr<PickerDialogState>::TryMake(allocator_, allocator_, request);
    if (!state) {
        return Result<void>::Failure(state.Error());
    }

    PickerDialogState& kept = *state.Value();
    // 처음 고름은 알림이 없으므로 미리 둔다(목록에 없으면 선택기가 고르지 않는다 — Open은 그
    // id를 넘긴다, UE도 InitialAssetSelection을 그대로 둔다).
    if (!args.config.initialSelection.IsNull() &&
        !kept.selected.TryPushBack(args.config.initialSelection)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    const SharedPtr<PickerDialogState> shared = state.Value();
    args.config.onSelected = AssetPickerCallback::CreateLambda(
        [shared](Span<const AssetId> ids) noexcept { KeepPickerSelection(*shared, ids); });
    // 두 번 누르기·Enter는 Open이다(UE SAssetDialog OnAssetsActivated).
    args.config.onConfirmed =
        AssetPickerCallback::CreateLambda([shared](Span<const AssetId> ids) noexcept {
            KeepPickerSelection(*shared, ids);
            if (auto dialog = shared->dialog.Lock(); dialog && !shared->selected.IsEmpty()) {
                (void)dialog->Close(static_cast<int32>(PickerDialogOpenButton));
            }
        });
    auto picker = MakeAssetPicker(Move(args.config));
    if (!picker) {
        return Result<void>::Failure(picker.Error());
    }

    auto dialog = SharedPtr<ui::CustomDialog>::TryMake(allocator_, allocator_, pickerArgs_.shaper);
    if (!dialog) {
        return Result<void>::Failure(dialog.Error());
    }

    ui::CustomDialogButton buttons[] = {
        {.text = PickerDialogOpenText,
         .role = ui::CustomDialogButtonRole::Confirm,
         .primary = true,
         .enabled = !kept.selected.IsEmpty()},
        {.text = ui::CommonText::Cancel, .role = ui::CustomDialogButtonRole::Cancel}};
    auto ready = dialog.Value()->Initialize({.title = Move(args.title),
                                             .content = picker.Value(),
                                             .buttons = buttons,
                                             .useScrollBox = false,
                                             .clientSize = AssetPickerDialogSize});
    if (!ready) {
        return ready;
    }

    kept.dialog = WeakPtr<ui::CustomDialog>(dialog.Value());
    auto shown = dialog.Value()->Show(
        owner, ui::CustomDialog::ClosedCallback::CreateLambda([shared](int32 result) noexcept {
            shared->request->AnswerPick(result == static_cast<int32>(PickerDialogOpenButton)
                                            ? Span<const AssetId>(shared->selected.View())
                                            : Span<const AssetId>());
        }));
    if (!shown) {
        return shown;
    }

    // 검색 상자에 초점을 준다(UE bFocusSearchBoxWhenOpened — 선택기가 FocusDelegate로 넘긴다).
    if (ui::Application* app = ui::Application::Find(*picker.Value())) {
        if (auto focused = app->SetFocus(0, picker.Value()); !focused) {
            Log::Debug(LogEditorFramework, "The asset picker could not take focus ({Error})",
                       ErrorCodeName(focused.Error()));
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
