#include "../../EditorFramework/Tests/ImportDialogTestSupport.h"
#include "../Private/EditedFontFiles.h"
#include "../Private/FontFaceExport.h"
#include "../Private/FontFaceSource.h"
#include "FontFaceTestBench.h"

#include <Base/Compiler.h>
#include <DesktopDialogs/SaveFileDialog.h>
#include <EditorFramework/Import/ExportFileDialog.h>
#include <EditorFramework/Shell/AssetEditorWindow.h>
#include <EditorFramework/Shell/AssetWindowReimport.h>
#include <TestSupport/Test.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Notifications/NotificationInfo.h>

// 열린 FontFace의 글꼴 파일이다(Docs/Design/Font 17.9절 2·17.11절): 쥔 동안 다시 읽지 않는다, 같은
// 오류를 되풀이한다, 하위 face, 내보낸 파일의 이름과 내용, 대화상자의 답마다 창에 뜨는 알림.
#if ROCKS_WITH_EDITOR_DATA

namespace font_face_file_tests_file {

using namespace rocks;
using asset_test::AssetEnv;
using asset_test::SameBytes;
using editor::EditedFontFiles;
using editor::FontFaceExport;
using editor::FontFaceExportArgs;
using font_face_test::FontFaceBench;
using font_face_test::ReadBytes;

namespace {

// 원본 파일의 이름만 답하는 재임포트다.
class NamedSource final : public editor::AssetWindowReimport {
public:
    explicit NamedSource(StringView file) noexcept : file_(file) {
    }

    bool CanReimport() const noexcept override {
        return false;
    }

    bool IsBusy() const noexcept override {
        return false;
    }

    Result<void> Request(editor::AssetReimportMode, DoneCallback&&) noexcept override {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Result<void> SourceFile(String& out, bool& exists) const noexcept override {
        exists = false;
        return out.TryAssign(file_);
    }

private:
    StringView file_;
};

// 마지막 알림을 적어 두는 창이다.
class NoticeWindow final : public editor::AssetEditorWindow {
public:
    AssetId Asset() const noexcept override {
        return {};
    }

    void RequestClose() noexcept override {
    }

    void RequestToolBarRebuild() noexcept override {
    }

    void ShowError(const Text&, const Text&) noexcept override {
        CHECK(false);
    }

    void Notify(ui::NotificationInfo&& info, bool showLog) noexcept override {
        ++notices;
        text = Move(info.text);
        detail = Move(info.subText);
        state = info.defaultState;
        logLink = showLog;
    }

    int notices = 0;
    Text text{};
    Text detail{};
    ui::NotificationCompletionState state = ui::NotificationCompletionState::None;
    bool logLink = false;
};

// 내보내기를 청하는 창이다. 대화상자는 pick을 고르고, 비면 취소하며, fail이 있으면 그 오류다.
struct ExportBench {
    explicit ExportBench(Allocator& allocator) noexcept
        : pick(allocator), suggested(allocator), app(allocator) {
        auto madeRoot = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
        auto madeModal =
            SharedPtr<import_dialog_test::QueuedSystemModal>::TryMake(allocator, allocator);
        auto madeDialog = SharedPtr<editor::ExportFileDialog>::TryMake(allocator, allocator);
        if (!madeRoot || !madeModal || !madeDialog) {
            return;
        }

        root = Move(madeRoot.Value());
        modal = Move(madeModal.Value());
        dialog = Move(madeDialog.Value());
        ExportBench* self = this;
        dialog->SetPresenter(editor::ExportFileDialog::Presenter::CreateLambda(
            [self](Allocator&, const desktop_dialogs::SaveFileDialogArgs& args,
                   String& file) noexcept -> Result<bool> {
                CHECK(self->suggested.TryAssign(args.defaultFileName));
                if (self->fail != ErrorCode::None) {
                    return Result<bool>::Failure(self->fail);
                }

                CHECK(file.TryAssign(self->pick.View()));
                return Result<bool>::Success(!self->pick.IsEmpty());
            }));
        app.SetRoot(root);
        app.BeginFrame();
        ready = true;
    }

    bool AttachModal() noexcept {
        return static_cast<bool>(
            app.SetSystemModalService(SharedPtr<ui::SystemModalService>(modal)));
    }

    String pick;
    String suggested;
    ErrorCode fail = ErrorCode::None;
    NoticeWindow window;
    SharedPtr<ui::Overlay> root;
    SharedPtr<import_dialog_test::QueuedSystemModal> modal;
    SharedPtr<editor::ExportFileDialog> dialog;
    ui::Application app;
    bool ready = false;
};

BulkDataRef SourceOf(FontFaceBench& bench) noexcept {
    const auto source = editor::ReadFontFaceSource(*bench.document, bench.face);
    return source ? source.Value() : BulkDataRef{};
}

FontFaceExportArgs ExportArgs(FontFaceBench& bench, EditedFontFiles& files) noexcept {
    return {.document = bench.document,
            .face = bench.face,
            .asset = bench.asset,
            .packages = &bench.Packages(),
            .files = &files};
}

} // namespace

TEST(EditedFontFiles_ReadsOnceWhileHeld) {
    AssetEnv env;
    FontFaceBench bench(env, "font-files-held", "font-files-held-engine");
    REQUIRE(bench.ready && bench.OpenTitle(font_import_test::CollectionPath, "Title.ttc"));
    EditedFontFiles files(env.allocator);
    const BulkDataRef source = SourceOf(bench);
    REQUIRE(!source.IsEmpty());
    auto first = files.Open(bench.Packages(), bench.asset, source);
    REQUIRE(first);
    CHECK(first.Value()->kind == text::FontFileKind::TrueTypeCollection &&
          first.Value()->faces.Size() == 2 && first.Value()->faces[0].scalable);
    auto again = files.Open(bench.Packages(), bench.asset, source);
    CHECK(again && again.Value().Get() == first.Value().Get());

    // 설정만 고치면 같은 파일이다.
    REQUIRE(bench.SetInteger("strikeHeightPercent", 40));
    CHECK(SourceOf(bench).SameContent(source));

    // 다시 임포트하면 새 파일이고, 되돌리면 앞의 내용이다.
    REQUIRE(bench.Reimport(font_import_test::OpenTypePath, "Other.otf"));
    const BulkDataRef changed = SourceOf(bench);
    CHECK(!changed.SameContent(source));
    auto other = files.Open(bench.Packages(), bench.asset, changed);
    REQUIRE(other);
    CHECK(other.Value()->kind == text::FontFileKind::OpenType && other.Value()->faces.Size() == 1);
    REQUIRE(bench.Undo());
    CHECK(SourceOf(bench).SameContent(source));
    auto undone = files.Open(bench.Packages(), bench.asset, SourceOf(bench));
    CHECK(undone && undone.Value()->faces.Size() == 2);
}

TEST(EditedFontFiles_Errors) {
    AssetEnv env;
    FontFaceBench bench(env, "font-files-errors", "font-files-errors-engine");
    REQUIRE(bench.ready && bench.OpenTitle(font_import_test::RobotoPath, "Title.ttf"));
    EditedFontFiles files(env.allocator);
    const BulkDataRef source = SourceOf(bench);
    CHECK(files.Open(bench.Packages(), bench.asset, {}).Error() == ErrorCode::NotFound);
    CHECK(files.Open(bench.Packages(), AssetId{Guid{0x1714, 1}}, source).Error() ==
          ErrorCode::NotFound);
    // 열리지 않은 패키지의 오류는 기억하지 않는다.
    CHECK(files.Open(bench.Packages(), bench.asset, source));
}

// 고른 파일에 원본의 byte가 그대로 나간다. 저장하지 않은 재임포트도 나가고, 읽기 전용이어도 된다.
TEST(FontFaceExport_WritesTheFontFile) {
    AssetEnv env;
    FontFaceBench bench(env, "font-export", "font-export-engine");
    REQUIRE(bench.ready && bench.OpenTitle(font_import_test::RobotoPath, "Title.ttf"));
    EditedFontFiles files(env.allocator);
    FontFaceExport exporter(env.allocator, ExportArgs(bench, files));
    CHECK(exporter.CanExport());
    REQUIRE(bench.Packages().MarkReadOnly(bench.asset));
    CHECK(exporter.CanExport());

    const String path = bench.scene.SourcePath("Exported.ttf");
    REQUIRE(exporter.WriteTo(path.View()));
    Array<uint8> written(env.allocator);
    REQUIRE(ReadBytes(path.View(), written));
    CHECK(SameBytes(written.View(), bench.bytes.View()));

    // 있는 파일은 바꾼다.
    REQUIRE(bench.scene.PutSource("Exported.ttf", "old"));
    REQUIRE(exporter.WriteTo(path.View()));
    REQUIRE(ReadBytes(path.View(), written));
    CHECK(SameBytes(written.View(), bench.bytes.View()));

    CHECK(exporter.WriteTo("").Error() == ErrorCode::InvalidArgument);
    exporter.Release();
    CHECK(!exporter.CanExport() && exporter.WriteTo(path.View()).Error() == ErrorCode::NotReady &&
          exporter.SuggestedFileName().Error() == ErrorCode::NotReady);
}

TEST(FontFaceExport_UsesTheUnsavedReimport) {
    AssetEnv env;
    FontFaceBench bench(env, "font-export-reimport", "font-export-reimport-engine");
    REQUIRE(bench.ready && bench.OpenTitle(font_import_test::RobotoPath, "Title.ttf"));
    REQUIRE(bench.Reimport(font_import_test::OpenTypePath, "Other.otf"));
    EditedFontFiles files(env.allocator);
    FontFaceExport exporter(env.allocator, ExportArgs(bench, files));
    const auto name = exporter.SuggestedFileName();
    CHECK(name && name.Value().View() == "Title.otf");
    const String path = bench.scene.SourcePath("Exported.otf");
    REQUIRE(exporter.WriteTo(path.View()));
    Array<uint8> written(env.allocator);
    REQUIRE(ReadBytes(path.View(), written));
    // Reimport가 둔 새 파일의 내용이다.
    CHECK(SameBytes(written.View(), bench.bytes.View()));
}

// 확장자는 기록된 원본의 것이고, 글꼴의 확장자가 아니면 내용으로 정한다.
TEST(FontFaceExport_SuggestedName) {
    AssetEnv env;
    FontFaceBench bench(env, "font-export-name", "font-export-name-engine");
    REQUIRE(bench.ready && bench.OpenTitle(font_import_test::CollectionPath, "Title.ttc"));
    EditedFontFiles files(env.allocator);
    struct Case {
        StringView recorded;
        StringView expected;
    };
    const Case cases[] = {{"C:/Fonts/Many.OTC", "Title.otc"},
                          {"Fonts/Many.ttc", "Title.ttc"},
                          {"C:/Fonts/Many.bin", "Title.ttc"},
                          {"C:/Fonts/Many", "Title.ttc"},
                          {"", "Title.ttc"}};
    for (const Case& at : cases) {
        const NamedSource recorded(at.recorded);
        FontFaceExportArgs args = ExportArgs(bench, files);
        args.reimport = &recorded;
        const FontFaceExport exporter(env.allocator, args);
        const auto name = exporter.SuggestedFileName();
        CHECK(name && name.Value().View() == at.expected);
    }
}

// 메뉴에서 청한 내보내기의 답마다 창에 뜨는 알림이다(Docs/Design/Font 17.11절): 쓴 파일의 이름,
// 취소면 없음, 대화상자나 쓰기가 실패하면 까닭, 창을 닫으면 늦은 답을 버림.
TEST(FontFaceExport_TellsTheWindowHowItWent) {
    AssetEnv env;
    FontFaceBench bench(env, "font-export-notice", "font-export-notice-engine");
    REQUIRE(bench.ready && bench.OpenTitle(font_import_test::RobotoPath, "Title.ttf"));
    EditedFontFiles files(env.allocator);
    ExportBench shell(env.allocator);
    REQUIRE(shell.ready);
    FontFaceExportArgs args = ExportArgs(bench, files);
    args.window = &shell.window;
    args.dialog = shell.dialog;
    auto made = SharedPtr<FontFaceExport>::TryMake(env.allocator, env.allocator, args);
    REQUIRE(made);
    FontFaceExport& exporter = *made.Value();
    const NoticeWindow& window = shell.window;
    const auto failedWith = [&window](int notices, StringView reason) noexcept {
        return window.notices == notices && window.state == ui::NotificationCompletionState::Fail &&
               window.logLink &&
               font_face_test::ShowsText(window.text, "The font file could not be exported") &&
               font_face_test::ShowsText(window.detail, reason);
    };

    // 대화상자를 열 수 없는 창이다.
    exporter.Request(*shell.root);
    CHECK(failedWith(1, ErrorCodeName(ErrorCode::Unsupported)) && exporter.CanExport());
    REQUIRE(shell.AttachModal());

    // 취소는 알리지 않는다. 떠 있는 동안은 다시 청하지 못한다.
    exporter.Request(*shell.root);
    CHECK(!exporter.CanExport());
    exporter.Request(*shell.root);
    CHECK(shell.modal->Count() == 1);
    shell.modal->RunAll();
    CHECK(window.notices == 1 && exporter.CanExport() && shell.suggested.View() == "Title.ttf");

    const String path = bench.scene.SourcePath("Exported.ttf");
    REQUIRE(shell.pick.TryAssign(path.View()));
    exporter.Request(*shell.root);
    shell.modal->RunAll();
    CHECK(window.notices == 2 && window.state == ui::NotificationCompletionState::Success &&
          !window.logLink && font_face_test::ShowsText(window.text, "Exported.ttf was exported") &&
          window.detail.IsEmpty());
    Array<uint8> written(env.allocator);
    CHECK(ReadBytes(path.View(), written) && SameBytes(written.View(), bench.bytes.View()));

    shell.fail = ErrorCode::IoError;
    exporter.Request(*shell.root);
    shell.modal->RunAll();
    CHECK(failedWith(3, ErrorCodeName(ErrorCode::IoError)));
    shell.fail = ErrorCode::None;

    // 쓰지 못한 까닭도 그대로 알린다. 파일을 폴더로 쓰는 경로다.
    const String blocked = bench.scene.SourcePath("Exported.ttf/Title.ttf");
    const auto refused = exporter.WriteTo(blocked.View());
    REQUIRE(!refused && shell.pick.TryAssign(blocked.View()));
    exporter.Request(*shell.root);
    shell.modal->RunAll();
    CHECK(failedWith(4, ErrorCodeName(refused.Error())));

    // 대화상자가 떠 있는 동안 창이 닫히면 답이 와도 쓰거나 알리지 않는다.
    const String late = bench.scene.SourcePath("Late.ttf");
    REQUIRE(shell.pick.TryAssign(late.View()));
    exporter.Request(*shell.root);
    exporter.Release();
    shell.dialog = {};
    shell.modal->RunAll();
    CHECK(window.notices == 4 && !ReadBytes(late.View(), written));
}

} // namespace font_face_file_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
