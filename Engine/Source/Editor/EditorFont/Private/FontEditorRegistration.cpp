#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "FontEditorRegistration.h"

#include "EditorFontLog.h"
#include "FontFaceEditorCommands.h"
#include "FontFaceEditorWindow.h"

#include <Core/Delegate.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorFont/FontEditorIds.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <Font/FontFace.generated.h>
#include <Font/FontFace.h>
#include <Localization/Loc.h>
#include <Object/NativeClass.h>
#include <ToolElements/Docking/DockManager.h>

// Docs/Design/Font 17.3절.
namespace rocks::editor {

namespace {

namespace font_editor_registration_file {

constexpr TextLiteral FaceEditorText = Loc("FontFaceEditor.Name", "Font Face Editor");
constexpr StringView MenuOwnerName = "EditorFont";
// 기본 배치를 바꾸면 올린다.
constexpr uint32 FaceEditorLayoutVersion = 1;

} // namespace font_editor_registration_file

} // namespace

using namespace font_editor_registration_file;

FontEditorRegistration::FontEditorRegistration(Allocator& allocator) noexcept
    : allocator_(allocator), source_(allocator), files_(allocator), windows_(allocator),
      kinds_(allocator) {
}

FontEditorRegistration::~FontEditorRegistration() noexcept {
    Release();
}

Result<void> FontEditorRegistration::Register(const Shell& shell, ModuleLease lease) noexcept {
    if (IsRegistered()) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    Result<void> ready = RegisterCommands(shell, lease);
    if (ready) {
        ready = RegisterMenus(shell, lease);
    }

    if (ready) {
        ready = kinds_.Register(shell.kinds, shell.extensions, shell.notifications, lease);
    }

    if (ready) {
        ready = RegisterEditor(shell, lease);
    }

    if (!ready) {
        ReleaseTokens();
        return ready;
    }

    extensions_ = &shell.extensions;
    return Result<void>::Success();
}

void FontEditorRegistration::Release() noexcept {
    ReleaseTokens();
    extensions_ = nullptr;
}

void FontEditorRegistration::ReleaseTokens() noexcept {
    // 편집기 등록을 먼저 놓는다(host가 그 창 내용을 놓는다).
    faceEditor_.Reset();
    kinds_.Release();
    menuOwner_.Reset();
    commandsToken_.Reset();
}

Result<void> FontEditorRegistration::RegisterCommands(const Shell& shell,
                                                      const ModuleLease& lease) noexcept {
    if (!commandSet_) {
        auto made = SharedPtr<ui::CommandSet>::TryMake(allocator_, allocator_);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        commandSet_ = Move(made.Value());
    }

    Result<void> ready = DefineFontFaceEditorCommands(*commandSet_);
    if (ready) {
        auto token = shell.commands.RegisterSet(FontFaceEditorCommandSetName, *commandSet_, lease);
        if (token) {
            commandsToken_ = Move(token.Value());
        } else {
            ready = Result<void>::Failure(token.Error());
        }
    }

    if (!ready) {
        Log::Error(LogEditorFont, "The font face editor commands could not be registered ({Error})",
                   ErrorCodeName(ready.Error()));
    }

    return ready;
}

Result<void> FontEditorRegistration::RegisterMenus(const Shell& shell,
                                                   const ModuleLease& lease) noexcept {
    // 메뉴는 host가 창을 열 때 등록한다(등록 전 이름에도 더한다 — RocksStrata 25장 STD74).
    auto owner = shell.menus.CreateOwner(MenuOwnerName, lease);
    auto added = owner ? AddFontFaceEditorMenus(shell.menus, owner.Value())
                       : Result<void>::Failure(owner.Error());
    if (!added) {
        Log::Error(LogEditorFont, "The font face editor menus could not be registered ({Error})",
                   ErrorCodeName(added.Error()));
        return added;
    }

    menuOwner_ = Move(owner.Value());
    return added;
}

Result<void> FontEditorRegistration::RegisterEditor(const Shell& shell,
                                                    const ModuleLease& lease) noexcept {
    FontEditorRegistration* self = this;
    auto editor = shell.extensions.RegisterAssetEditor(
        ObjectTypeIdOf<FontFace>(),
        {.name = FontFaceEditorName,
         .displayName = Text(FaceEditorText),
         .make = AssetEditorFactory::CreateLambda(
             [self](const AssetEditorArgs& args) noexcept { return self->Make(args); }),
         .layoutVersion = FaceEditorLayoutVersion,
         .selfCheck = AssetEditorSelfCheck::CreateLambda(
             [self](ui::Element& content, const PanelSelfCheckContext& context) noexcept {
                 return self->SelfCheck(content, context);
             }),
         .lease = lease});
    if (!editor) {
        Log::Error(LogEditorFont, "The font face editor could not be registered ({Error})",
                   ErrorCodeName(editor.Error()));
        return Result<void>::Failure(editor.Error());
    }

    faceEditor_ = Move(editor.Value());
    return Result<void>::Success();
}

Result<AssetEditorContent> FontEditorRegistration::Make(const AssetEditorArgs& args) noexcept {
    using Made = Result<AssetEditorContent>;
    auto window = SharedPtr<FontFaceEditorWindow>::TryMake(allocator_, allocator_);
    if (!window) {
        return Made::Failure(window.Error());
    }

    if (auto built = window.Value()->Build({.editor = &args,
                                            .extensions = extensions_,
                                            .commandSet = commandSet_,
                                            .source = &source_,
                                            .files = &files_});
        !built) {
        return Made::Failure(built.Error());
    }

    for (usize index = windows_.Size(); index > 0; --index) {
        if (!windows_[index - 1].Lock()) {
            (void)windows_.TryRemoveAt(index - 1);
        }
    }

    if (auto kept = windows_.TryPushBack(WeakPtr<FontFaceEditorWindow>(window.Value())); !kept) {
        window.Value()->Release();
        return Made::Failure(kept.Error());
    }

    // 창 내용 객체는 release가 쥔다(host가 release를 부른 뒤 놓는다).
    auto release = Delegate<void()>::TryCreateLambda(
        allocator_, [kept = window.Value()]() noexcept { kept->Release(); });
    if (!release) {
        window.Value()->Release();
        return Made::Failure(release.Error());
    }

    const SharedPtr<ui::DockManager>& docks = window.Value()->Docks();
    return Made::Success({.element = SharedPtr<ui::Element>(docks),
                          .commands = window.Value()->Commands(),
                          .docks = docks,
                          .release = Move(release.Value())});
}

SharedPtr<FontFaceEditorWindow>
FontEditorRegistration::FindWindow(const ui::Element& docks) const noexcept {
    for (const WeakPtr<FontFaceEditorWindow>& weak : windows_) {
        SharedPtr<FontFaceEditorWindow> window = weak.Lock();
        if (window && static_cast<const ui::Element*>(window->Docks().Get()) == &docks) {
            return window;
        }
    }

    return {};
}

bool FontEditorRegistration::SelfCheck(ui::Element& content,
                                       const PanelSelfCheckContext& context) noexcept {
    if (const SharedPtr<FontFaceEditorWindow> window = FindWindow(content)) {
        return window->SelfCheck(context);
    }

    Log::Error(LogEditorFont, "The font face editor self check got content it did not make");
    return false;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
