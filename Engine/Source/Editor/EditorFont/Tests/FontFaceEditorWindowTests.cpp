#include "../Private/EditedFontFiles.h"
#include "../Private/EditedFontSource.h"
#include "../Private/FontEditorRegistration.h"
#include "../Private/FontFaceEditorWindow.h"
#include "../Private/FontFacePreviewPanel.h"
#include "FontFaceTestBench.h"
#include "PlainDetails.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <EditorFont/FontEditorIds.h>
#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <EditorFramework/Shell/AssetWindowReimport.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <Object/NativeClass.h>
#include <TestSupport/Test.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiCore/ManualClock.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Layout/Overlay.h>

// FontFace 창이다(Docs/Design/Font 17.11절). 셸처럼 등록한 편집기의 공장으로 연다: 탭 둘과 명령,
// 재임포트가 끝난 뒤의 세부, 여닫기를 되풀이해도 글꼴 소스가 하나인 것, 놓은 뒤의 명령.
#if ROCKS_WITH_EDITOR_DATA

namespace font_face_editor_window_tests_file {

using namespace rocks;
using asset_test::AssetEnv;
using editor::AssetReimportMode;
using font_face_test::FontFaceBench;
using font_face_test::ShellText;
using font_test::PlainDetails;

namespace {

// 받은 요청을 적는 재임포트다.
class RecordedReimport final : public editor::AssetWindowReimport {
public:
    bool CanReimport() const noexcept override {
        return enabled;
    }

    bool IsBusy() const noexcept override {
        return false;
    }

    Result<void> Request(AssetReimportMode mode, DoneCallback&& done = {}) noexcept override {
        ++(mode == AssetReimportMode::Recorded ? recorded : newFile);
        (void)done.ExecuteIfBound(true);
        return Result<void>::Success();
    }

    Result<void> SourceFile(String& out, bool& exists) const noexcept override {
        exists = true;
        return out.TryAssign("C:/Fonts/Title.ttf");
    }

    bool enabled = true;
    int recorded = 0;
    int newFile = 0;
};

struct WindowBench {
    WindowBench(AssetEnv& env, const char* projectTag, const char* engineTag) noexcept
        : bench(env, projectTag, engineTag), text(env.allocator), extensions(env.allocator),
          kinds(env.allocator, nullptr), menus(env.allocator), commands(env.allocator),
          bindings(env.allocator), registration(env.allocator) {
        auto made = extensions.RegisterAssetDetails(details.Extension(env.allocator));
        ready =
            made && bench.ready && text.ready &&
            bench.OpenTitle(font_import_test::RobotoPath, "Title.ttf") &&
            registration.Register(
                {.extensions = extensions, .kinds = kinds, .menus = menus, .commands = commands},
                {});
        if (made) {
            detailsToken = Move(made.Value());
        }
    }

    editor::AssetEditorArgs Args() noexcept {
        editor::AssetEditorArgs args;
        args.details.allocator = &bench.allocator;
        args.details.document = bench.document;
        args.details.commands = &bench.commands;
        args.details.object = bench.face;
        args.details.assets = &bench.Session();
        args.details.shaper = bench.shaper;
        args.bindings = &bindings;
        args.reimport = &reimport;
        args.preview.text = &text.font;
        return args;
    }

    Result<editor::AssetEditorContent> Open() noexcept {
        return extensions.MakeAssetEditor(ObjectTypeIdOf<FontFace>(), Args());
    }

    FontFaceBench bench;
    ShellText text;
    PlainDetails details;
    RecordedReimport reimport;
    editor::ShellExtensions extensions;
    editor::ShellExtensionToken detailsToken;
    editor::AssetKindRegistry kinds;
    editor::MenuRegistry menus;
    editor::EditorCommands commands;
    ui::BindingManager bindings;
    editor::FontEditorRegistration registration;
    bool ready = false;
};

} // namespace

TEST(FontFaceEditorWindow_TabsAndCommands) {
    AssetEnv env;
    WindowBench at(env, "font-window", "font-window-engine");
    REQUIRE(at.ready);
    auto content = at.Open();
    REQUIRE(content);
    const editor::AssetEditorContent& window = content.Value();
    REQUIRE(window.docks && window.commands && window.release.IsBound());
    CHECK(window.element.Get() == static_cast<ui::Element*>(window.docks.Get()));
    CHECK(window.docks->IsOpen(editor::FontFaceEditorDetailsTab) &&
          window.docks->IsOpen(editor::FontFaceEditorPreviewTab));
    REQUIRE(at.details.layouts.Size() == 1);
    CHECK(at.details.layouts[0].type == ObjectTypeIdOf<FontFace>() &&
          at.details.layouts[0].customize.IsBound());

    ui::CommandList& list = *window.commands;
    CHECK(list.IsEnabled(editor::FontFaceReimportCommand) &&
          list.IsEnabled(editor::FontFaceReimportNewFileCommand) &&
          list.IsEnabled(editor::FontFaceExportCommand));
    CHECK(list.Execute(editor::FontFaceReimportCommand) && at.reimport.recorded == 1);
    CHECK(list.Execute(editor::FontFaceReimportNewFileCommand) && at.reimport.newFile == 1);

    // 재임포트할 수 없어도 내보낼 수는 있다.
    at.reimport.enabled = false;
    CHECK(!list.IsEnabled(editor::FontFaceReimportCommand) &&
          !list.IsEnabled(editor::FontFaceReimportNewFileCommand) &&
          list.IsEnabled(editor::FontFaceExportCommand));

    // 문서가 바뀌어도, 놓은 뒤에 바뀌어도 괜찮다.
    REQUIRE(at.bench.SetInteger("strikeHeightPercent", 40));
    at.reimport.enabled = true;
    window.release.Execute();
    CHECK(at.details.released == 1);
    REQUIRE(at.bench.SetInteger("strikeHeightPercent", 50));
    for (const Guid id : {editor::FontFaceReimportCommand, editor::FontFaceReimportNewFileCommand,
                          editor::FontFaceExportCommand}) {
        CHECK(!list.IsEnabled(id));
    }

    CHECK(at.reimport.recorded == 1 && at.reimport.newFile == 1);
}

// 창을 되풀이해 여닫아도 소스는 셸의 글자에 하나만 붙고, 모두 닫으면 떨어진다.
TEST(FontFaceEditorWindow_SharesOneFontSource) {
    AssetEnv env;
    WindowBench at(env, "font-window-source", "font-window-source-engine");
    REQUIRE(at.ready);
    const editor::EditedFontSource& source = at.registration.Source();
    CHECK(source.AttachedWindows() == 0);
    auto kept = at.Open();
    REQUIRE(kept && source.AttachedWindows() == 1);
    for (int pass = 0; pass < 10; ++pass) {
        auto other = at.Open();
        REQUIRE(other);
        CHECK(source.AttachedWindows() == 2);
        other.Value().release.Execute();
        CHECK(source.AttachedWindows() == 1);
    }

    kept.Value().release.Execute();
    CHECK(source.AttachedWindows() == 0 && source.RowCount() == 0 && at.details.released == 11);
}

// self-test 프로젝트에서는 거리장을 켜고 미리보기가 따르는지까지 본다.
TEST(FontFaceEditorWindow_SelfCheckEditsTheSample) {
    AssetEnv env;
    WindowBench at(env, "font-window-check", "font-window-check-engine");
    REQUIRE(at.ready);
    auto content = at.Open();
    auto root = SharedPtr<ui::Overlay>::TryMake(env.allocator, env.allocator);
    REQUIRE(content && root && root.Value()->TryAddChild(content.Value().element));
    ui::ManualClock clock;
    ui::Application app(env.allocator);
    app.SetClock(clock.Function());
    app.SetRoot(SharedPtr<ui::Element>(root.Value()));
    const auto draw = [&]() noexcept {
        for (int frame = 0; frame < 4; ++frame) {
            clock.Advance(0.016);
            (void)at.text.font.BeginFrame();
            app.BeginFrame();
            if (!app.PrepareLayout(ui::Geometry::Root({1200, 1200}, {}), 1)) {
                return false;
            }
        }

        return true;
    };
    editor::PanelSelfCheckContext context;
    context.drawFrames = Delegate<bool()>::CreateLambda([&draw]() noexcept { return draw(); });
    const TypeId type = ObjectTypeIdOf<FontFace>();
    CHECK(at.extensions.RunAssetEditorSelfCheck(type, *content.Value().element, context) &&
          !at.bench.Face()->distanceField.enabled);
    context.scratchProject = true;
    CHECK(at.extensions.RunAssetEditorSelfCheck(type, *content.Value().element, context) &&
          at.bench.Face()->distanceField.enabled);

    content.Value().release.Execute();
    app.SetRoot({});
    app.Shutdown();
}

// 재료가 모자라면 만들지 않고, 만들던 것도 남기지 않는다.
TEST(FontFaceEditorWindow_MissingArguments) {
    AssetEnv env;
    WindowBench at(env, "font-window-missing", "font-window-missing-engine");
    REQUIRE(at.ready);
    const TypeId type = ObjectTypeIdOf<FontFace>();
    editor::AssetEditorArgs args = at.Args();
    args.details.document = nullptr;
    CHECK(at.extensions.MakeAssetEditor(type, args).Error() == ErrorCode::InvalidArgument);
    args = at.Args();
    args.details.assets = nullptr;
    CHECK(at.extensions.MakeAssetEditor(type, args).Error() == ErrorCode::InvalidArgument);
    args = at.Args();
    args.bindings = nullptr;
    CHECK(at.extensions.MakeAssetEditor(type, args).Error() == ErrorCode::InvalidArgument);

    // 세부 공장이 없는 셸이다. 먼저 지은 미리보기는 놓인다.
    at.detailsToken.Reset();
    CHECK(!at.Open());
    CHECK(at.registration.Source().AttachedWindows() == 0);
}

// 셸 밖이면 미리보기 없이 열린다.
TEST(FontFaceEditorWindow_WithoutShellServices) {
    AssetEnv env;
    WindowBench at(env, "font-window-plain", "font-window-plain-engine");
    REQUIRE(at.ready);
    editor::AssetEditorArgs args = at.Args();
    args.preview = {};
    args.reimport = nullptr;
    auto content = at.extensions.MakeAssetEditor(ObjectTypeIdOf<FontFace>(), args);
    REQUIRE(content);
    CHECK(!content.Value().commands->IsEnabled(editor::FontFaceReimportCommand) &&
          content.Value().commands->IsEnabled(editor::FontFaceExportCommand));
    content.Value().release.Execute();
    CHECK(at.registration.Source().AttachedWindows() == 0);
}

} // namespace font_face_editor_window_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
