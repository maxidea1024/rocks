#include "ImportDialogTestSupport.h"

#include <Base/Compiler.h>
#include <Core/Memory/SystemAllocator.h>
#include <DesktopDialogs/OpenDirectoryDialog.h>
#include <EditorFramework/Import/FolderDialog.h>
#include <Localization/Loc.h>
#include <TestSupport/Test.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Overlay.h>

// 폴더 고르기 시험이다(Docs/Design/Font 17.7절): 요청은 하나씩이고 결과는 한 번 온다, 고른 폴더를
// 기억한다, 취소와 오류를 가른다, 쥔 쪽이 놓으면 결과가 오지 않는다.
#if ROCKS_WITH_EDITOR_DATA

namespace folder_dialog_tests_file {

using namespace rocks;
using namespace rocks::import_dialog_test;
using editor::FolderDialog;

TEST(FolderDialog_Requests) {
    SystemAllocator allocator;
    auto root = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
    auto modal = SharedPtr<QueuedSystemModal>::TryMake(allocator, allocator);
    auto made = SharedPtr<FolderDialog>::TryMake(allocator, allocator);
    REQUIRE(root && modal && made);
    SharedPtr<FolderDialog> dialog = Move(made.Value());
    ui::Application app(allocator);
    app.SetRoot(root.Value());
    app.BeginFrame();

    int calls = 0;
    Result<bool> chosen = Result<bool>::Success(false);
    String folder(allocator);
    const auto open = [&](const Text& title) noexcept {
        const auto opened =
            FolderDialog::Open(dialog, *root.Value(), title,
                               FolderDialog::PickedCallback::CreateLambda(
                                   [&](const Result<bool>& result, StringView picked) noexcept {
                                       ++calls;
                                       chosen = result ? Result<bool>::Success(bool{result.Value()})
                                                       : Result<bool>::Failure(result.Error());
                                       CHECK(folder.TryAssign(picked));
                                   }));
        return opened ? ErrorCode::None : opened.Error();
    };
    const Text title(Invariant("Export Font Pages"));

    CHECK(open(Text()) == ErrorCode::InvalidArgument);
    CHECK(open(title) == ErrorCode::Unsupported && !dialog->IsPending());
    REQUIRE(app.SetSystemModalService(SharedPtr<ui::SystemModalService>(modal.Value())));
    modal.Value()->fail = ErrorCode::OutOfMemory;
    CHECK(open(title) == ErrorCode::OutOfMemory && !dialog->IsPending());
    modal.Value()->fail = ErrorCode::None;

    int shown = 0;
    StringView pick;
    ErrorCode fail = ErrorCode::None;
    String shownTitle(allocator);
    String start(allocator);
    dialog->SetPresenter(FolderDialog::Presenter::CreateLambda(
        [&](Allocator&, const desktop_dialogs::OpenDirectoryDialogArgs& args,
            String& out) noexcept -> Result<bool> {
            ++shown;
            CHECK(shownTitle.TryAssign(args.title) && start.TryAssign(args.initialDirectory));
            if (fail != ErrorCode::None) {
                return Result<bool>::Failure(fail);
            }

            CHECK(out.TryAssign(pick));
            return Result<bool>::Success(!pick.IsEmpty());
        }));

    // 취소다.
    CHECK(open(title) == ErrorCode::None && dialog->IsPending());
    CHECK(open(title) == ErrorCode::Busy && calls == 0);
    modal.Value()->RunAll();
    CHECK(shown == 1 && shownTitle.View() == "Export Font Pages" && start.IsEmpty());
    CHECK(calls == 1 && chosen && !chosen.Value() && folder.IsEmpty() && !dialog->IsPending());

    // 고르면 그 폴더를 기억한다.
    pick = "C:/Fonts/Pages";
    CHECK(open(title) == ErrorCode::None);
    modal.Value()->RunAll();
    CHECK(calls == 2 && chosen && chosen.Value() && folder.View() == pick &&
          dialog->LastFolder() == pick);
    fail = ErrorCode::IoError;
    CHECK(open(title) == ErrorCode::None);
    modal.Value()->RunAll();
    CHECK(start.View() == pick && calls == 3 && !chosen && folder.IsEmpty() &&
          dialog->LastFolder() == pick);

    // 쥔 쪽이 놓으면 떠 있던 요청의 결과가 오지 않는다.
    CHECK(open(title) == ErrorCode::None);
    dialog = {};
    modal.Value()->RunAll();
    CHECK(shown == 3 && calls == 3);
}

} // namespace folder_dialog_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
