#include "../../../Developer/ToolElements/Tests/DialogTestBench.h"
#include "../../EditorFramework/Tests/ImportDialogTestSupport.h"
#include "../Private/FontPageFiles.h"
#include "PrebakedWindowBench.h"

#include <Base/Compiler.h>
#include <Core/Text/Path.h>
#include <DesktopDialogs/OpenDirectoryDialog.h>
#include <TestSupport/Test.h>
#include <ToolElements/Dialogs/MessageDialog.h>

// 페이지 파일의 명령이다(Docs/Design/Font 17.7절): 모두 내보내고 손질해서 모두 읽는다. 있는 파일은
// 묻고 덮으며, 하나라도 잘못이면 아무것도 바뀌지 않고, 읽기는 실행 취소 하나다.
#if ROCKS_WITH_EDITOR_DATA

namespace font_page_files_tests_file {

using namespace rocks;
using asset_test::AssetEnv;
using editor::FontPageFiles;
using editor::FontPageView;
using font_test::PrebakedWindowBench;

namespace {

struct FilesBench {
    FilesBench(AssetEnv& env, const char* projectTag, const char* engineTag) noexcept
        : at(env, projectTag, engineTag), dialogApp(env.allocator), folder(env.allocator),
          filePick(env.allocator) {
        auto madeModals = SharedPtr<ui::FakeModalService>::TryMake(env.allocator, env.allocator,
                                                                   at.app, dialogApp);
        auto madeSystem =
            SharedPtr<import_dialog_test::QueuedSystemModal>::TryMake(env.allocator, env.allocator);
        // 글자가 커서 페이지가 여럿이다.
        if (!at.ready || !madeModals || !madeSystem || at.baked.Rebake("200") != ErrorCode::None) {
            return;
        }

        modals = Move(madeModals.Value());
        system = Move(madeSystem.Value());
        at.Frames();
        const String file = at.baked.font.faces.scene.SourcePath("Title.ttf");
        const auto parent = Path::Parent(file.View());
        FilesBench* const self = this;
        Files().SetFolderPresenter(editor::FolderDialog::Presenter::CreateLambda(
            [self](Allocator&, const desktop_dialogs::OpenDirectoryDialogArgs&,
                   String& out) noexcept -> Result<bool> {
                ++self->folderShown;
                CHECK(out.TryAssign(self->folder.View()));
                return Result<bool>::Success(!self->folder.IsEmpty());
            }));
        Files().SetFilePresenter(filePick.Presenter());
        ready = parent && folder.TryAssign(parent.Value()) &&
                at.app.SetModalWindowService(modals) && dialogApp.SetModalWindowService(modals) &&
                at.app.SetSystemModalService(SharedPtr<ui::SystemModalService>(system)) &&
                at.baked.Pages().Size() >= 2;
    }

    ~FilesBench() noexcept {
        at.window->Release();
        dialogApp.SetRoot({});
        dialogApp.Shutdown();
    }

    FontPageFiles& Files() noexcept {
        return *at.window->PageFiles();
    }

    String PageFile(usize page, StringView extension = "png") noexcept {
        Allocator& allocator = at.baked.font.faces.allocator;
        const auto name = editor::FontPageFileName(allocator, "Title_Font", page, extension);
        return at.baked.font.faces.scene.SourcePath(name ? name.Value().View() : StringView());
    }

    bool Exists(usize page) noexcept {
        const String path = PageFile(page);
        bool exists = false;
        const auto looked = platform::PhysicalFileSystem().FileExists(
            path.View().Data(), path.View().ByteCount(), exists);
        return looked && exists;
    }

    bool Write(StringView path, const Array<uint8>& bytes) noexcept {
        const auto name = Path::FileName(path);
        return name && at.baked.font.faces.scene.PutSource(
                           name.Value(),
                           StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size()));
    }

    // page의 PNG를 알파 하나만 다른 그림으로 바꾼다.
    bool EditFile(usize page) noexcept {
        Allocator& allocator = at.baked.font.faces.allocator;
        const FontPageView view = at.baked.Pages()[page];
        Array<uint8> pixels = at.baked.Pixels(view);
        Array<uint8> png(allocator);
        if (pixels.Size() < 4) {
            return false;
        }

        pixels[3] = static_cast<uint8>(pixels[3] ^ 0x55);
        const String path = PageFile(page);
        return editor::EncodeFontPage(allocator, view.shape, pixels.View(), png) &&
               Write(path.View(), png);
    }

    // page의 첫 알파다.
    uint8 FirstAlpha(usize page) noexcept {
        const Array<uint8> pixels = at.baked.Pixels(at.baked.Pages()[page]);
        return pixels.Size() < 4 ? uint8{0} : pixels[3];
    }

    bool Asks() const noexcept {
        return modals->open != 0;
    }

    bool Answer(usize button) noexcept {
        const SharedPtr<ui::Element> root = dialogApp.GetRoot();
        auto* const dialog = ui::ElementCast<ui::MessageDialog>(root.Get());
        const bool pressed = Asks() && dialog != nullptr && dialog->PressButton(button);
        modals->Flush();
        return pressed;
    }

    PrebakedWindowBench at;
    ui::Application dialogApp;
    SharedPtr<ui::FakeModalService> modals;
    SharedPtr<import_dialog_test::QueuedSystemModal> system;
    String folder;
    import_dialog_test::ScriptedFileDialog filePick;
    int folderShown = 0;
    bool ready = false;
};

} // namespace

TEST(FontPageFiles_ExportsEveryPage) {
    AssetEnv env;
    FilesBench bench(env, "font-page-files", "font-page-files-engine");
    REQUIRE(bench.ready && bench.at.window->CanExportAllPages());
    const usize count = bench.at.baked.Pages().Size();
    // 고르지 않으면 쓰지 않는다.
    String folder(env.allocator);
    REQUIRE(folder.TryAssign(bench.folder.View()));
    bench.folder.Clear();
    bench.at.window->RequestExportAllPages();
    CHECK(!bench.at.window->CanExportAllPages() && !bench.at.window->CanUpdateAllPages());
    bench.system->RunAll();
    CHECK(bench.folderShown == 1 && !bench.Exists(0) && bench.at.service.notices == 0 &&
          bench.at.window->CanExportAllPages());

    REQUIRE(bench.folder.TryAssign(folder.View()));
    bench.at.window->RequestExportAllPages();
    bench.system->RunAll();
    CHECK(bench.at.service.notices == 1 && bench.at.service.errors == 0 &&
          bench.at.service.lastState == ui::NotificationCompletionState::Success);
    for (usize page = 0; page < count; ++page) {
        CHECK(bench.Exists(page));
    }

    CHECK(!bench.Exists(count));
    // 이미 있으면 묻는다. No면 그대로 둔다.
    const usize undoCount = bench.at.baked.font.History().UndoCount();
    REQUIRE(bench.EditFile(0));
    bench.Files().ExportTo(folder.View());
    REQUIRE(bench.Asks() && bench.Files().IsAsking() && !bench.Files().CanExport());
    REQUIRE(bench.Answer(1));
    CHECK(bench.at.service.notices == 1);
    bench.Files().ExportTo(folder.View());
    REQUIRE(bench.Answer(0));
    CHECK(bench.at.service.notices == 2 && bench.at.service.errors == 0);
    // 덮은 파일은 지금 페이지와 같다.
    const uint8 alpha = bench.FirstAlpha(0);
    bench.Files().UpdateFromFolder(folder.View());
    CHECK(bench.FirstAlpha(0) == alpha && bench.at.service.errors == 0 &&
          bench.at.baked.font.History().UndoCount() <= undoCount + 1);
}

TEST(FontPageFiles_ExportsTheChosenPage) {
    AssetEnv env;
    FilesBench bench(env, "font-page-files-one", "font-page-files-one-engine");
    REQUIRE(bench.ready && !bench.at.window->CanExportPage() && bench.at.Pages().Choose(1));
    bench.at.Frames();
    REQUIRE(bench.at.window->CanExportPage() && bench.at.window->CanUpdatePage());
    bench.at.window->RequestExportPage();
    bench.system->RunAll();
    // 번호는 글꼴의 페이지 번호 그대로다.
    CHECK(bench.Exists(1) && !bench.Exists(0) && bench.at.service.notices == 1);

    // 손질한 파일을 그 페이지에만 넣는다. 고르는 창은 내보낸 폴더에서 시작한다.
    REQUIRE(bench.EditFile(1));
    const uint8 first = bench.FirstAlpha(0);
    const uint8 second = bench.FirstAlpha(1);
    const String file = bench.PageFile(1);
    REQUIRE(bench.filePick.pick.TryAssign(file.View()));
    bench.at.window->RequestUpdatePage();
    bench.system->RunAll();
    CHECK(bench.filePick.shown == 1 && !bench.filePick.multiple &&
          bench.filePick.directory.View() == bench.folder.View());
    CHECK(bench.FirstAlpha(0) == first && bench.FirstAlpha(1) == (second ^ 0x55) &&
          bench.at.service.notices == 2 && bench.at.service.errors == 0);
    REQUIRE(bench.at.baked.font.Undo());
    CHECK(bench.FirstAlpha(1) == second);
}

TEST(FontPageFiles_UpdatesEveryPageOrNone) {
    AssetEnv env;
    FilesBench bench(env, "font-page-files-all", "font-page-files-all-engine");
    REQUIRE(bench.ready);
    const usize undoCount = bench.at.baked.font.History().UndoCount();
    const usize last = bench.at.baked.Pages().Size() - 1;
    const uint8 first = bench.FirstAlpha(0);
    const uint8 other = bench.FirstAlpha(last);
    const auto isUntouched = [&]() noexcept {
        return bench.FirstAlpha(0) == first && bench.FirstAlpha(last) == other &&
               bench.at.baked.font.History().UndoCount() == undoCount &&
               bench.at.service.notices == 0;
    };
    // 파일이 하나 모자라다.
    for (usize page = 0; page < last; ++page) {
        REQUIRE(bench.EditFile(page));
    }

    bench.at.window->RequestUpdateAllPages();
    bench.system->RunAll();
    CHECK(bench.at.service.errors == 1 && isUntouched());

    // 마지막 파일이 그림이 아니다.
    const String lastFile = bench.PageFile(last);
    REQUIRE(bench.at.baked.font.faces.scene.PutSource(Path::FileName(lastFile.View()).Value(),
                                                      "not an image"));
    bench.Files().UpdateFromFolder(bench.folder.View());
    CHECK(bench.at.service.errors == 2 && isUntouched());

    // 모두 바르면 한꺼번에 바뀌고 실행 취소 하나로 돌아온다.
    REQUIRE(bench.EditFile(last));
    bench.Files().UpdateFromFolder(bench.folder.View());
    CHECK(bench.at.service.errors == 2 && bench.at.service.notices == 1 &&
          bench.FirstAlpha(0) == (first ^ 0x55) && bench.FirstAlpha(last) == (other ^ 0x55) &&
          bench.at.baked.font.History().UndoCount() == undoCount + 1);
    REQUIRE(bench.at.baked.font.Undo());
    CHECK(bench.FirstAlpha(0) == first && bench.FirstAlpha(last) == other);
}

// PNG가 없으면 같은 이름의 TGA를 읽는다.
TEST(FontPageFiles_ReadsTgaPages) {
    AssetEnv env;
    FilesBench bench(env, "font-page-files-tga", "font-page-files-tga-engine");
    REQUIRE(bench.ready);
    for (usize page = 0; page < bench.at.baked.Pages().Size(); ++page) {
        const FontPageView view = bench.at.baked.Pages()[page];
        REQUIRE(view.shape.format == TextureSourceFormat::RGBA8);
        const Array<uint8> pixels = bench.at.baked.Pixels(view);
        // 압축하지 않은 32비트 그림이고, 위에서 아래로 적었다.
        const uint8 header[] = {0,
                                0,
                                2,
                                0,
                                0,
                                0,
                                0,
                                0,
                                0,
                                0,
                                0,
                                0,
                                static_cast<uint8>(view.shape.width & 0xFF),
                                static_cast<uint8>(view.shape.width >> 8),
                                static_cast<uint8>(view.shape.height & 0xFF),
                                static_cast<uint8>(view.shape.height >> 8),
                                32,
                                0x28};
        Array<uint8> tga(env.allocator);
        REQUIRE(tga.TryAppend(Span<const uint8>(header)) && tga.TryAppend(pixels.View()));
        uint8* const body = tga.Data() + sizeof(header);
        for (usize at = 0; at + 3 < pixels.Size(); at += 4) {
            body[at] = pixels[at + 2];
            body[at + 2] = pixels[at];
        }

        body[3] = static_cast<uint8>(body[3] ^ 0x55);
        const String path = bench.PageFile(page, "tga");
        REQUIRE(bench.Write(path.View(), tga));
    }

    const uint8 first = bench.FirstAlpha(0);
    bench.Files().UpdateFromFolder(bench.folder.View());
    CHECK(bench.at.service.errors == 0 && bench.at.service.notices == 1 &&
          bench.FirstAlpha(0) == (first ^ 0x55));
}

// 대화상자가 열린 동안 창을 놓으면 결과를 버린다.
TEST(FontPageFiles_ReleaseDropsResults) {
    AssetEnv env;
    FilesBench bench(env, "font-page-files-release", "font-page-files-release-engine");
    REQUIRE(bench.ready);
    bench.at.window->RequestExportAllPages();
    REQUIRE(bench.system->Count() == 1);
    bench.at.window->Release();
    bench.system->RunAll();
    CHECK(!bench.Exists(0) && bench.at.service.notices == 0 && bench.at.service.errors == 0 &&
          !bench.at.window->CanExportAllPages());
}

} // namespace font_page_files_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
