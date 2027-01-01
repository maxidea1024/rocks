#include "../Private/CompositeFontPanel.h"
#include "../Private/EditedFontFiles.h"
#include "../Private/EditedFontSource.h"
#include "../Private/FontEditorPreferences.h"
#include "../Private/FontEditorWindow.h"
#include "../Private/FontEditorCommands.h"
#include "../Private/FontFamilySection.h"
#include "../Private/FontPreviewPanel.h"
#include "FontTestBench.h"
#include "PlainDetails.h"

#include <Base/Compiler.h>
#include <EditorFont/FontEditorIds.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <Object/NativeClass.h>
#include <TestSupport/Test.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiCore/ManualClock.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Layout/Overlay.h>

// Font 창이다(Docs/Design/Font 17.4절): 탭 셋과 색 명령, 편집과 실행 취소를 따르는 패널과 미리보기,
// 다른 창에서 고친 FontFace, 놓은 뒤의 명령.
#if ROCKS_WITH_EDITOR_DATA

namespace font_editor_window_tests_file {

using namespace rocks;
using asset_test::AssetEnv;
using editor::FontEditorWindow;
using editor::FontPreviewColor;
using font_face_test::ShellText;
using font_test::FontBench;
using font_test::PlainDetails;

namespace {

struct WindowBench {
    WindowBench(AssetEnv& env, const char* projectTag, const char* engineTag) noexcept
        : font(env, projectTag, engineTag), text(env.allocator), extensions(env.allocator),
          bindings(env.allocator), source(env.allocator), files(env.allocator), app(env.allocator) {
        app.SetClock(clock.Function());
        auto token = extensions.RegisterAssetDetails(details.Extension(env.allocator));
        auto set = SharedPtr<ui::CommandSet>::TryMake(env.allocator, env.allocator);
        if (!font.ready || !text.ready || !token || !set) {
            return;
        }

        detailsToken = Move(token.Value());
        commandSet = Move(set.Value());
        FillArgs();
        ready = editor::DefineFontEditorCommands(*commandSet) && Build() && Show();
    }

    ~WindowBench() noexcept {
        if (window) {
            window->Release();
        }

        app.SetRoot({});
        app.Shutdown();
    }

    void FillArgs() noexcept {
        editorArgs.details.allocator = &font.faces.allocator;
        editorArgs.details.document = font.document;
        editorArgs.details.commands = &font.faces.commands;
        editorArgs.details.object = font.font;
        editorArgs.details.assets = &font.faces.Session();
        editorArgs.details.shaper = font.faces.shaper;
        editorArgs.bindings = &bindings;
        editorArgs.preview.text = &text.font;
    }

    bool Build() noexcept {
        auto made =
            SharedPtr<FontEditorWindow>::TryMake(font.faces.allocator, font.faces.allocator);
        if (!made) {
            return false;
        }

        window = Move(made.Value());
        return static_cast<bool>(window->Build({.editor = &editorArgs,
                                                .extensions = &extensions,
                                                .commandSet = commandSet,
                                                .source = &source,
                                                .files = &files,
                                                .preferences = &preferences}));
    }

    bool Show() noexcept {
        auto root = SharedPtr<ui::Overlay>::TryMake(font.faces.allocator, font.faces.allocator);
        if (!root || !root.Value()->TryAddChild(SharedPtr<ui::Element>(window->Docks()))) {
            return false;
        }

        app.SetRoot(SharedPtr<ui::Element>(root.Value()));
        Frames();
        return true;
    }

    void Frames() noexcept {
        for (int frame = 0; frame < 4; ++frame) {
            clock.Advance(0.016);
            (void)text.font.BeginFrame();
            app.BeginFrame();
            CHECK(app.PrepareLayout(ui::Geometry::Root({1200, 1200}, {}), 1));
        }
    }

    FontBench font;
    // 소스보다 나중에 부순다.
    ShellText text;
    PlainDetails details;
    editor::ShellExtensions extensions;
    editor::ShellExtensionToken detailsToken;
    ui::BindingManager bindings;
    editor::EditedFontSource source;
    editor::EditedFontFiles files;
    editor::FontEditorPreferences preferences;
    ui::ManualClock clock;
    ui::Application app;
    SharedPtr<ui::CommandSet> commandSet;
    editor::AssetEditorArgs editorArgs;
    SharedPtr<FontEditorWindow> window;
    bool ready = false;
};

} // namespace

TEST(FontEditorWindow_TabsAndColorCommands) {
    AssetEnv env;
    WindowBench at(env, "font-editor-window", "font-editor-window-engine");
    REQUIRE(at.ready);
    ui::DockManager& docks = *at.window->Docks();
    CHECK(docks.IsOpen(editor::FontEditorCompositeFontTab) &&
          docks.IsOpen(editor::FontEditorPreviewTab) && docks.IsOpen(editor::FontEditorDetailsTab));
    REQUIRE(at.details.layouts.Size() == 1);
    CHECK(at.details.layouts[0].type == ObjectTypeIdOf<Font>() &&
          at.details.layouts[0].customize.IsBound());
    CHECK(at.window->SelfCheck({}));
    // 에셋을 찾아가는 셸이 없으면 새 에셋을 둘 곳을 묻지 못한다.
    CHECK(!at.window->Import());

    // 닫힌 탭이어도 색 명령이 다시 연다.
    REQUIRE(docks.CloseTab(editor::FontEditorPreviewTab));
    ui::CommandList& commands = *at.window->Commands();
    REQUIRE(commands.IsEnabled(editor::FontBackgroundColorCommand) &&
            commands.Execute(editor::FontBackgroundColorCommand));
    CHECK(docks.IsOpen(editor::FontEditorPreviewTab));
    at.Frames();
    CHECK(at.window->Preview()->ColorPopup().Picker() != nullptr);

    at.window->Release();
    CHECK(at.details.released == 1 && at.source.AttachedWindows() == 0);
    CHECK(!commands.IsEnabled(editor::FontBackgroundColorCommand) &&
          !commands.IsEnabled(editor::FontForegroundColorCommand));
}

// self-test 프로젝트에서는 entry를 더해 미리보기의 줄이 느는지까지 본다. 더할 수 없으면 실패다.
TEST(FontEditorWindow_SelfCheckEditsTheSample) {
    AssetEnv env;
    WindowBench at(env, "font-editor-check", "font-editor-check-engine");
    REQUIRE(at.ready);
    editor::PanelSelfCheckContext context;
    context.drawFrames = Delegate<bool()>::CreateLambda([&at]() noexcept {
        at.Frames();
        return true;
    });
    const uint64 before = at.font.document->Revision();
    CHECK(at.window->SelfCheck(context) && at.font.document->Revision() == before);

    context.scratchProject = true;
    CHECK(at.window->SelfCheck(context) && at.window->Preview()->RowCount() == 2);
    const editor::FontFamilyView& family = at.font.View().families[0];
    REQUIRE(family.entries.Size() == 2);
    CHECK(family.entries[1].face == family.entries[0].face && !family.entries[0].face.IsNull());

    // 기본 typeface가 비면 더할 face가 없다.
    editor::CompositeFontEdits edits(env.allocator, {.document = at.font.document,
                                                     .commands = &at.font.faces.commands,
                                                     .packages = &at.font.Packages(),
                                                     .font = at.font.font});
    for (uint32 index = 2; index > 0; --index) {
        const editor::TypefaceEntryView seen = at.font.View().families[0].entries[index - 1];
        REQUIRE(edits.RemoveEntry({.index = index - 1, .seen = seen}));
    }

    at.Frames();
    CHECK(!at.window->SelfCheck(context));
}

// 편집과 실행 취소는 다음 프레임에 패널과 미리보기에 나타난다. 놓은 뒤의 편집은 닿지 않는다.
TEST(FontEditorWindow_FollowsTheDocument) {
    AssetEnv env;
    WindowBench at(env, "font-editor-follow", "font-editor-follow-engine");
    REQUIRE(at.ready);
    editor::CompositeFontEdits edits(env.allocator, {.document = at.font.document,
                                                     .commands = &at.font.faces.commands,
                                                     .packages = &at.font.Packages(),
                                                     .font = at.font.font});
    REQUIRE(edits.AddSubFamily() && edits.AddEntry({}));
    at.Frames();
    CHECK(at.window->Panel()->SectionCount() == 3 &&
          at.window->Panel()->Section(0)->EntryCount() == 2 &&
          at.window->Preview()->RowCount() == 2);
    REQUIRE(at.font.Undo() && at.font.Undo());
    at.Frames();
    CHECK(at.window->Panel()->SectionCount() == 2 && at.window->Preview()->RowCount() == 1);

    // 크기가 범위를 벗어났다는 알림은 세부의 몫이다.
    CHECK(!at.window->DetailsLayout().WarnsAboutSize());
    at.window->Release();
    REQUIRE(edits.AddEntry({}));
    at.Frames();
    CHECK(at.window->Preview()->RowCount() == 0);
}

// FontFace 창에서 고친 face와 그 실행 취소를 따른다. 이 글꼴이 쓰지 않는 face는 상관없다.
TEST(FontEditorWindow_FollowsItsFaces) {
    AssetEnv env;
    WindowBench at(env, "font-editor-faces", "font-editor-faces-engine");
    REQUIRE(at.ready);
    uint64 revision = at.source.Revision();
    const uint64 documentRevision = at.font.document->Revision();
    REQUIRE(at.font.faces.SetBool("distanceField.enabled", true));
    at.Frames();
    CHECK(at.source.Revision() != revision && at.font.document->Revision() == documentRevision);
    revision = at.source.Revision();
    REQUIRE(at.font.Undo());
    at.Frames();
    CHECK(at.source.Revision() != revision);
}

TEST(FontEditorWindow_MissingArguments) {
    AssetEnv env;
    WindowBench at(env, "font-editor-missing", "font-editor-missing-engine");
    REQUIRE(at.ready);
    at.window->Release();
    at.editorArgs.details.commands = nullptr;
    CHECK(!at.Build());
    at.editorArgs.details.commands = &at.font.faces.commands;
    // 세부 공장이 없는 셸이다. 먼저 지은 패널과 미리보기는 놓인다.
    at.detailsToken.Reset();
    CHECK(!at.Build() && at.source.AttachedWindows() == 0);
}

} // namespace font_editor_window_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
