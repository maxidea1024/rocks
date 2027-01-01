#include "ImportDialogTestSupport.h"

#include <Base/Compiler.h>
#include <Core/Memory/SystemAllocator.h>
#include <DesktopDialogs/SaveFileDialog.h>
#include <EditorFramework/Import/ExportFileDialog.h>
#include <Localization/Loc.h>
#include <TestSupport/Test.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Overlay.h>

// 내보낼 파일 저장 대화상자 시험이다(Docs/Design/Font 17.11절): 요청은 하나씩이고 결과는 범위를
// 닫은 뒤 한 번 온다, 고른 폴더를 기억한다, 취소와 오류를 가른다, 쥔 쪽이 놓으면 결과가 오지
// 않는다.
#if ROCKS_WITH_EDITOR_DATA

namespace export_file_dialog_tests_file {

using namespace rocks;
using namespace rocks::import_dialog_test;
using editor::ExportFileDialog;
using editor::ExportFileDialogRequest;

namespace {

// OS 저장 대화상자의 정해 둔 답과 받은 인자다.
struct ScriptedSaveDialog {
    explicit ScriptedSaveDialog(Allocator& allocator) noexcept
        : pick(allocator), title(allocator), fileName(allocator), filter(allocator),
          extension(allocator), directory(allocator) {
    }

    ExportFileDialog::Presenter Presenter() noexcept {
        ScriptedSaveDialog* self = this;
        return ExportFileDialog::Presenter::CreateLambda(
            [self](Allocator&, const desktop_dialogs::SaveFileDialogArgs& args,
                   String& file) noexcept -> Result<bool> {
                ++self->shown;
                CHECK(args.filters.Size() == 1 && args.filters[0].extensions.Size() == 1);
                CHECK(self->title.TryAssign(args.title) &&
                      self->fileName.TryAssign(args.defaultFileName) &&
                      self->directory.TryAssign(args.initialDirectory) &&
                      self->filter.TryAssign(args.filters[0].name) &&
                      self->extension.TryAssign(args.filters[0].extensions[0]));
                if (self->fail != ErrorCode::None) {
                    return Result<bool>::Failure(self->fail);
                }

                CHECK(file.TryAssign(self->pick.View()));
                return Result<bool>::Success(!self->pick.IsEmpty());
            });
    }

    // 고를 파일이다(비면 취소).
    String pick;
    ErrorCode fail = ErrorCode::None;
    int shown = 0;
    String title;
    String fileName;
    String filter;
    String extension;
    String directory;
};

struct ExportPicked {
    explicit ExportPicked(Allocator& allocator) noexcept : file(allocator) {
    }

    ExportFileDialog::PickedCallback Callback() noexcept {
        ExportPicked* self = this;
        return ExportFileDialog::PickedCallback::CreateLambda(
            [self](const Result<bool>& result, StringView picked) noexcept {
                ++self->calls;
                self->chosen = result && result.Value();
                self->error = result ? ErrorCode::None : result.Error();
                CHECK(self->file.TryAssign(picked));
            });
    }

    int calls = 0;
    bool chosen = false;
    ErrorCode error = ErrorCode::None;
    String file;
};

ExportFileDialogRequest FontRequest() noexcept {
    return {.title = Text(Invariant("Export Font File")),
            .fileName = "Title.ttf",
            .filterName = Text(Invariant("Font File")),
            .extension = "ttf"};
}

ErrorCode ErrorOf(const Result<void>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
}

} // namespace

TEST(ExportFileDialog_Requests) {
    SystemAllocator allocator;
    auto root = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
    auto modal = SharedPtr<QueuedSystemModal>::TryMake(allocator, allocator);
    auto made = SharedPtr<ExportFileDialog>::TryMake(allocator, allocator);
    REQUIRE(root && modal && made);
    SharedPtr<ExportFileDialog> dialog = Move(made.Value());
    ui::Application app(allocator);
    app.SetRoot(root.Value());
    app.BeginFrame();
    ExportPicked picked(allocator);
    const auto open = [&](ExportFileDialogRequest&& request) noexcept {
        return ErrorOf(
            ExportFileDialog::Open(dialog, *root.Value(), Move(request), picked.Callback()));
    };

    // 빠진 것이 있거나 창이 시스템 모달을 주지 않으면 요청이 남지 않는다.
    for (int missing = 0; missing < 4; ++missing) {
        ExportFileDialogRequest request = FontRequest();
        switch (missing) {
        case 0:
            request.title = Text();
            break;
        case 1:
            request.filterName = Text();
            break;
        case 2:
            request.fileName = {};
            break;
        default:
            request.extension = {};
            break;
        }

        CHECK(open(Move(request)) == ErrorCode::InvalidArgument);
    }

    CHECK(open(FontRequest()) == ErrorCode::Unsupported && !dialog->IsPending());
    REQUIRE(app.SetSystemModalService(SharedPtr<ui::SystemModalService>(modal.Value())));
    modal.Value()->fail = ErrorCode::OutOfMemory;
    CHECK(open(FontRequest()) == ErrorCode::OutOfMemory && !dialog->IsPending());
    modal.Value()->fail = ErrorCode::None;

    ScriptedSaveDialog script(allocator);
    dialog->SetPresenter(script.Presenter());
    CHECK(open(FontRequest()) == ErrorCode::None && dialog->IsPending());
    CHECK(open(FontRequest()) == ErrorCode::Busy && picked.calls == 0);
    modal.Value()->RunAll();
    CHECK(script.shown == 1 && script.title.View() == "Export Font File" &&
          script.fileName.View() == "Title.ttf" && script.filter.View() == "Font File" &&
          script.extension.View() == "ttf" && script.directory.IsEmpty());
    CHECK(picked.calls == 1 && !picked.chosen && picked.error == ErrorCode::None &&
          picked.file.IsEmpty() && !dialog->IsPending());

    // 고르면 그 폴더를 기억한다.
    REQUIRE(script.pick.TryAssign("C:/Fonts/Out/Title.ttf"));
    CHECK(open(FontRequest()) == ErrorCode::None);
    modal.Value()->RunAll();
    CHECK(picked.calls == 2 && picked.chosen && picked.file.View() == "C:/Fonts/Out/Title.ttf" &&
          dialog->LastDirectory() == "C:/Fonts/Out");
    script.fail = ErrorCode::IoError;
    CHECK(open(FontRequest()) == ErrorCode::None);
    modal.Value()->RunAll();
    CHECK(script.directory.View() == "C:/Fonts/Out" && picked.calls == 3 && !picked.chosen &&
          picked.error == ErrorCode::IoError && picked.file.IsEmpty());

    // 쥔 쪽이 놓으면 떠 있던 요청의 결과가 오지 않는다.
    CHECK(open(FontRequest()) == ErrorCode::None);
    dialog = {};
    modal.Value()->RunAll();
    CHECK(script.shown == 3 && picked.calls == 3);
}

} // namespace export_file_dialog_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
