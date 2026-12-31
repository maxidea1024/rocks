#include <EditorFramework/Import/FolderDialog.h>

#include <EditorFramework/EditorFrameworkLog.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <DesktopDialogs/OpenDirectoryDialog.h>
#include <UiCore/Element.h>
#include <UiCore/UiHostServices.h>

namespace rocks::editor {

FolderDialog::FolderDialog(Allocator& allocator) noexcept
    : allocator_(allocator), title_(allocator), folder_(allocator), lastFolder_(allocator) {
}

void FolderDialog::SetPresenter(Presenter&& presenter) noexcept {
    presenter_ = Move(presenter);
}

Result<void> FolderDialog::Open(const SharedPtr<FolderDialog>& self, const ui::Element& from,
                                const Text& title, PickedCallback&& onPicked) noexcept {
    if (!self || !title.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    FolderDialog& dialog = *self;
    if (dialog.pending_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    const ui::UiHostServices* host = from.FindUiHostServices();
    ui::SystemModalService* service = host != nullptr ? host->SystemModal().Get() : nullptr;
    if (service == nullptr) {
        Log::Warning(LogEditorFramework,
                     "The window has no system modal service; the folder dialog cannot open");
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    // 풀지 못한 글은 원문 패턴이 담기므로 그대로 연다.
    if (auto shown = from.ResolveDisplayText(title, dialog.title_);
        !shown &&
        (shown.Error() == ErrorCode::OutOfMemory || shown.Error() == ErrorCode::InvalidArgument)) {
        return shown;
    }

    if (auto posted = service->Post(ui::SystemModalTask::CreateWeak(self, &FolderDialog::Run),
                                    ui::SystemModalDone::CreateWeak(self, &FolderDialog::Deliver));
        !posted) {
        return posted;
    }

    dialog.pending_ = true;
    dialog.onPicked_ = Move(onPicked);
    return Result<void>::Success();
}

void FolderDialog::Run(const ui::SystemModalOwner& owner) noexcept {
    desktop_dialogs::OpenDirectoryDialogArgs args;
    // 대화상자가 부모를 끄고, 닫기 전에 켜 활성이 돌아온다(STD59).
    args.parent = {owner.window, owner.instance};
    args.title = title_.View();
    args.initialDirectory = lastFolder_.View();
    folder_.Clear();
    chosen_ = presenter_.IsBound()
                  ? presenter_.Execute(allocator_, args, folder_)
                  : desktop_dialogs::ShowOpenDirectoryDialog(allocator_, args, folder_);
    ran_ = true;
    if (!chosen_ || !chosen_.Value()) {
        return;
    }

    if (auto stored = lastFolder_.TryAssign(folder_.View()); !stored) {
        Log::Warning(LogEditorFramework, "The last chosen folder could not be kept ({Error})",
                     ErrorCodeName(stored.Error()));
    }
}

void FolderDialog::Deliver() noexcept {
    if (!ran_) {
        return;
    }

    // 콜백이 다음 요청을 맡겨도 되게 결과를 꺼낸 뒤 부른다.
    ran_ = false;
    pending_ = false;
    const Result<bool> chosen = Move(chosen_);
    const String folder = Move(folder_);
    const PickedCallback onPicked = Move(onPicked_);
    chosen_ = Result<bool>::Success(false);
    folder_ = String(allocator_);
    (void)onPicked.ExecuteIfBound(chosen, folder.View());
}

} // namespace rocks::editor
