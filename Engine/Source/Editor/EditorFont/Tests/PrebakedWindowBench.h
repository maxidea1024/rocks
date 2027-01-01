#pragma once

#include "../Private/EditedFontFiles.h"
#include "../Private/EditedFontSource.h"
#include "../Private/FontEditorCommands.h"
#include "../Private/FontEditorPreferences.h"
#include "../Private/FontEditorWindow.h"
#include "../Private/FontPagesPanel.h"
#include "../Private/FontPreviewPanel.h"
#include "PlainDetails.h"
#include "PrebakedFontBench.h"

#include <Base/Compiler.h>
#include <EditorFramework/Shell/AssetEditorWindow.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <TestSupport/Test.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiCore/ManualClock.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Notifications/NotificationInfo.h>

// 미리 구운 글꼴의 Font 창 시험이 함께 쓰는 장면이다(Docs/Design/Font 17.14절 9). 셸은 없고, 창
// 서비스와 세부 공장은 부른 것만 적는다.
#if ROCKS_WITH_EDITOR_DATA

namespace rocks::font_test {

struct RecordingWindow final : editor::AssetEditorWindow {
    AssetId Asset() const noexcept override {
        return asset;
    }

    void RequestClose() noexcept override {
    }

    void RequestToolBarRebuild() noexcept override {
    }

    void RequestContentRebuild() noexcept override {
        ++rebuilds;
    }

    void ShowError(const Text&, const Text&) noexcept override {
        ++errors;
    }

    void Notify(ui::NotificationInfo&& notice, bool) noexcept override {
        ++notices;
        lastState = notice.defaultState;
    }

    AssetId asset{};
    int rebuilds = 0;
    int errors = 0;
    int notices = 0;
    ui::NotificationCompletionState lastState = ui::NotificationCompletionState::None;
};

struct PrebakedWindowBench {
    PrebakedWindowBench(AssetEnv& env, const char* projectTag, const char* engineTag) noexcept
        : baked(env, projectTag, engineTag), text(env.allocator), extensions(env.allocator),
          bindings(env.allocator), source(env.allocator), files(env.allocator), app(env.allocator) {
        app.SetClock(clock.Function());
        auto token = extensions.RegisterAssetDetails(details.Extension(env.allocator));
        auto set = SharedPtr<ui::CommandSet>::TryMake(env.allocator, env.allocator);
        if (!baked.ready || !text.ready || !token || !set ||
            baked.Switch("Title.ttf") != ErrorCode::None) {
            return;
        }

        detailsToken = Move(token.Value());
        commandSet = Move(set.Value());
        Session().SetReimportEditing(&baked.font.faces.editing);
        FillArgs();
        ready = editor::DefineFontEditorCommands(*commandSet) && Build() && Show();
    }

    ~PrebakedWindowBench() noexcept {
        if (window) {
            window->Release();
        }

        app.SetRoot({});
        app.Shutdown();
        Session().SetReimportEditing(nullptr);
    }

    editor::EditorAssetSession& Session() noexcept {
        return baked.font.faces.Session();
    }

    editor::AssetEditing& Editing() noexcept {
        return baked.font.faces.editing;
    }

    void FillArgs() noexcept {
        FontBench& font = baked.font;
        service.asset = font.asset;
        editorArgs.details.allocator = &font.faces.allocator;
        editorArgs.details.document = font.document;
        editorArgs.details.commands = &font.faces.commands;
        editorArgs.details.object = font.font;
        editorArgs.details.assets = &Session();
        editorArgs.details.shaper = font.faces.shaper;
        editorArgs.bindings = &bindings;
        editorArgs.window = &service;
        editorArgs.preview.text = &text.font;
        editorArgs.preview.renderer = &text.renderer;
    }

    bool Build() noexcept {
        Allocator& allocator = baked.font.faces.allocator;
        auto made = SharedPtr<editor::FontEditorWindow>::TryMake(allocator, allocator);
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
        Allocator& allocator = baked.font.faces.allocator;
        auto root = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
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

    editor::FontPagesPanel& Pages() noexcept {
        return *window->PagesPanel();
    }

    PrebakedBench baked;
    // 소스보다 나중에 부순다.
    font_face_test::ShellText text;
    PlainDetails details;
    RecordingWindow service;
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
    SharedPtr<editor::FontEditorWindow> window;
    bool ready = false;
};

} // namespace rocks::font_test

#endif // ROCKS_WITH_EDITOR_DATA
