#include <EditorFramework/Import/ExportFileDialog.h>

#include <EditorFramework/EditorFrameworkLog.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/Path.h>
#include <DesktopDialogs/FileDialogFilter.h>
#include <DesktopDialogs/SaveFileDialog.h>
#include <UiCore/Element.h>
#include <UiCore/UiHostServices.h>

namespace rocks::editor {

namespace {

namespace export_file_dialog_file {

// text를 owner가 붙은 창의 언어로 푼다. 풀지 못한 글은 원문 패턴이 담기므로 그대로 연다.
Result<void> ResolveInto(const ui::Element& owner, const Text& text, String& out) noexcept {
    auto shown = owner.ResolveDisplayText(text, out);
    const bool blocks = !shown && (shown.Error() == ErrorCode::OutOfMemory ||
                                   shown.Error() == ErrorCode::InvalidArgument);
    if (blocks) {
        return shown;
    }

    return Result<void>::Success();
}

} // namespace export_file_dialog_file

} // namespace

ExportFileDialog::ExportFileDialog(Allocator& allocator) noexcept
    : allocator_(allocator), title_(allocator), filterName_(allocator), extension_(allocator),
      fileName_(allocator), file_(allocator), lastDirectory_(allocator) {
}

void ExportFileDialog::SetPresenter(Presenter&& presenter) noexcept {
    presenter_ = Move(presenter);
}

Result<void> ExportFileDialog::Open(const SharedPtr<ExportFileDialog>& self,
                                    const ui::Element& from, ExportFileDialogRequest&& request,
                                    PickedCallback&& onPicked) noexcept {
    if (!self || !request.title.IsValid() || !request.filterName.IsValid() ||
        request.fileName.IsEmpty() || request.extension.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ExportFileDialog& dialog = *self;
    if (dialog.pending_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    const ui::UiHostServices* host = from.FindUiHostServices();
    ui::SystemModalService* service = host != nullptr ? host->SystemModal().Get() : nullptr;
    if (service == nullptr) {
        Log::Warning(LogEditorFramework,
                     "The window has no system modal service; the file dialog cannot open");
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    using export_file_dialog_file::ResolveInto;
    Result<void> kept = ResolveInto(from, request.title, dialog.title_);
    if (kept) {
        kept = ResolveInto(from, request.filterName, dialog.filterName_);
    }

    if (kept) {
        kept = dialog.fileName_.TryAssign(request.fileName);
    }

    if (kept) {
        kept = dialog.extension_.TryAssign(request.extension);
    }

    if (kept) {
        kept = service->Post(ui::SystemModalTask::CreateWeak(self, &ExportFileDialog::Run),
                             ui::SystemModalDone::CreateWeak(self, &ExportFileDialog::Deliver));
    }

    if (kept) {
        dialog.pending_ = true;
        dialog.onPicked_ = Move(onPicked);
    }

    return kept;
}

void ExportFileDialog::Run(const ui::SystemModalOwner& owner) noexcept {
    const StringView extensions[] = {extension_.View()};
    const desktop_dialogs::FileDialogFilter filters[] = {{filterName_.View(), extensions}};
    desktop_dialogs::SaveFileDialogArgs args;
    // 대화상자가 부모를 끄고, 닫기 전에 켜 활성이 돌아온다(STD59).
    args.parent = {owner.window, owner.instance};
    args.title = title_.View();
    args.initialDirectory = lastDirectory_.View();
    args.defaultFileName = fileName_.View();
    args.filters = filters;
    file_.Clear();
    chosen_ = presenter_.IsBound() ? presenter_.Execute(allocator_, args, file_)
                                   : desktop_dialogs::ShowSaveFileDialog(allocator_, args, file_);
    ran_ = true;
    if (!chosen_ || !chosen_.Value()) {
        return;
    }

    // Path::Directory는 드라이브의 루트를 잃는다("C:/x.ttf"가 "C:"가 된다).
    const auto folder = Path::Parent(file_.View());
    if (auto stored = folder ? lastDirectory_.TryAssign(folder.Value())
                             : Result<void>::Failure(folder.Error());
        !stored) {
        Log::Warning(LogEditorFramework, "The last export folder could not be kept ({Error})",
                     ErrorCodeName(stored.Error()));
    }
}

void ExportFileDialog::Deliver() noexcept {
    if (!ran_) {
        return;
    }

    // 콜백이 다음 요청을 맡겨도 되게 결과를 꺼낸 뒤 부른다.
    ran_ = false;
    pending_ = false;
    const Result<bool> chosen = Move(chosen_);
    const String file = Move(file_);
    const PickedCallback onPicked = Move(onPicked_);
    chosen_ = Result<bool>::Success(false);
    file_ = String(allocator_);
    (void)onPicked.ExecuteIfBound(chosen, file.View());
}

} // namespace rocks::editor
