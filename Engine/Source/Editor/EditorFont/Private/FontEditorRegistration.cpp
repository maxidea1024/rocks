#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "FontEditorRegistration.h"

#include "EditorFontLog.h"
#include "FontEditorCommands.h"
#include "FontEditorSelfCheck.h"
#include "FontEditorWindow.h"
#include "FontFaceEditorCommands.h"
#include "FontFaceEditorWindow.h"
#include "FontThumbnail.h"

#include <Core/Delegate.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorFont/FontEditorIds.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorFramework/Thumbnails/AssetThumbnailExtension.h>
#include <Font/EngineFontAssets.h>
#include <Font/Font.generated.h>
#include <Font/Font.h>
#include <Font/FontFace.generated.h>
#include <Font/FontFace.h>
#include <Localization/Loc.h>
#include <Object/NativeClass.h>
#include <Platform/File.h>
#include <ToolElements/Docking/DockManager.h>

// Docs/Design/Font 17.3절.
namespace rocks::editor {

namespace {

namespace font_editor_registration_file {

constexpr TextLiteral FaceEditorText = Loc("FontFaceEditor.Name", "Font Face Editor");
constexpr TextLiteral FontEditorText = Loc("FontEditor.Name", "Font Editor");
constexpr StringView MenuOwnerName = "EditorFont";
// 기본 배치를 바꾸면 올린다.
constexpr uint32 FaceEditorLayoutVersion = 1;
constexpr uint32 FontEditorLayoutVersion = 1;

// set이 비었으면 만들고, define이 명령을 넣고, name으로 올린다. 오류: 할당 실패와 두 등록의 오류.
Result<CommandSetToken> RegisterCommandSet(Allocator& allocator, EditorCommands& commands,
                                           StringView name, const ModuleLease& lease,
                                           Result<void> (*define)(ui::CommandSet&) noexcept,
                                           SharedPtr<ui::CommandSet>& set) noexcept {
    if (!set) {
        auto made = SharedPtr<ui::CommandSet>::TryMake(allocator, allocator);
        if (!made) {
            return Result<CommandSetToken>::Failure(made.Error());
        }

        set = Move(made.Value());
    }

    const auto defined = define(*set);
    return defined ? commands.RegisterSet(name, *set, lease)
                   : Result<CommandSetToken>::Failure(defined.Error());
}

// 다 지은 창을 windows에 적고 host에 줄 내용으로 만든다. 놓인 창은 이때 목록에서 치운다. 실패하면
// 창을 놓는다.
template <typename Window>
Result<AssetEditorContent> MakeWindowContent(Allocator& allocator, const SharedPtr<Window>& window,
                                             Array<WeakPtr<Window>>& windows) noexcept {
    using Made = Result<AssetEditorContent>;
    for (usize index = windows.Size(); index > 0; --index) {
        if (!windows[index - 1].Lock()) {
            (void)windows.TryRemoveAt(index - 1);
        }
    }

    if (auto kept = windows.TryPushBack(WeakPtr<Window>(window)); !kept) {
        window->Release();
        return Made::Failure(kept.Error());
    }

    // 창 내용 객체는 release가 쥔다(host가 release를 부른 뒤 놓는다).
    auto release = Delegate<void()>::TryCreateLambda(
        allocator, [kept = window]() noexcept { kept->Release(); });
    if (!release) {
        window->Release();
        return Made::Failure(release.Error());
    }

    const SharedPtr<ui::DockManager>& docks = window->Docks();
    return Made::Success({.element = SharedPtr<ui::Element>(docks),
                          .commands = window->Commands(),
                          .docks = docks,
                          .release = Move(release.Value())});
}

// 살아 있는 창 가운데 독 영역이 docks인 것이다(없으면 null).
template <typename Window>
SharedPtr<Window> FindWindow(const Array<WeakPtr<Window>>& windows,
                             const ui::Element& docks) noexcept {
    for (const WeakPtr<Window>& weak : windows) {
        SharedPtr<Window> window = weak.Lock();
        if (window && static_cast<const ui::Element*>(window->Docks().Get()) == &docks) {
            return window;
        }
    }

    return {};
}

} // namespace font_editor_registration_file

} // namespace

using namespace font_editor_registration_file;

FontEditorRegistration::FontEditorRegistration(Allocator& allocator) noexcept
    : allocator_(allocator), source_(allocator), files_(allocator), faceWindows_(allocator),
      fontWindows_(allocator), kinds_(allocator) {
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
        ready = RegisterEditors(shell, lease);
    }

    if (ready) {
        ready = RegisterThumbnails(shell, lease);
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
    fontThumbnail_.Reset();
    // 편집기 등록을 먼저 놓는다(host가 그 창 내용을 놓는다).
    fontEditor_.Reset();
    faceEditor_.Reset();
    kinds_.Release();
    menuOwner_.Reset();
    fontCommandsToken_.Reset();
    faceCommandsToken_.Reset();
    // 설정 문맥은 셸의 것이다. 창이 모두 놓인 뒤에 뗀다.
    preferences_.Detach();
}

Result<void> FontEditorRegistration::RegisterCommands(const Shell& shell,
                                                      const ModuleLease& lease) noexcept {
    auto face = RegisterCommandSet(allocator_, shell.commands, FontFaceEditorCommandSetName, lease,
                                   &DefineFontFaceEditorCommands, faceCommandSet_);
    if (!face) {
        Log::Error(LogEditorFont, "The font face editor commands could not be registered ({Error})",
                   ErrorCodeName(face.Error()));
        return Result<void>::Failure(face.Error());
    }

    faceCommandsToken_ = Move(face.Value());
    auto font = RegisterCommandSet(allocator_, shell.commands, FontEditorCommandSetName, lease,
                                   &DefineFontEditorCommands, fontCommandSet_);
    if (!font) {
        Log::Error(LogEditorFont, "The font editor commands could not be registered ({Error})",
                   ErrorCodeName(font.Error()));
        return Result<void>::Failure(font.Error());
    }

    fontCommandsToken_ = Move(font.Value());
    return Result<void>::Success();
}

Result<void> FontEditorRegistration::RegisterMenus(const Shell& shell,
                                                   const ModuleLease& lease) noexcept {
    // 메뉴는 host가 창을 열 때 등록한다(등록 전 이름에도 더한다 — RocksStrata 25장 STD74).
    auto owner = shell.menus.CreateOwner(MenuOwnerName, lease);
    auto added = owner ? AddFontFaceEditorMenus(shell.menus, owner.Value())
                       : Result<void>::Failure(owner.Error());
    if (added) {
        added = AddFontEditorMenus(shell.menus, owner.Value());
    }

    if (!added) {
        Log::Error(LogEditorFont, "The font editor menus could not be registered ({Error})",
                   ErrorCodeName(added.Error()));
        return added;
    }

    menuOwner_ = Move(owner.Value());
    return added;
}

Result<void> FontEditorRegistration::RegisterEditors(const Shell& shell,
                                                     const ModuleLease& lease) noexcept {
    FontEditorRegistration* self = this;
    const auto selfCheck = [self]() noexcept {
        return AssetEditorSelfCheck::CreateLambda(
            [self](ui::Element& content, const PanelSelfCheckContext& context) noexcept {
                return self->SelfCheck(content, context);
            });
    };
    const auto makeSample = [this, &shell](StringView source) noexcept {
        return AssetEditorSampleMaker::CreateLambda(
            [&allocator = allocator_, &extensions = shell.extensions,
             source](const AssetEditorSampleArgs& args) noexcept {
                return MakeFontEditorSample(allocator, extensions, source, args);
            });
    };
    auto face = shell.extensions.RegisterAssetEditor(
        ObjectTypeIdOf<FontFace>(),
        {.name = FontFaceEditorName,
         .displayName = Text(FaceEditorText),
         .make = AssetEditorFactory::CreateRaw(this, &FontEditorRegistration::MakeFaceWindow),
         .layoutVersion = FaceEditorLayoutVersion,
         .selfCheck = selfCheck(),
         .makeSample = makeSample(FontFaceSampleSource),
         .lease = lease});
    if (!face) {
        Log::Error(LogEditorFont, "The font face editor could not be registered ({Error})",
                   ErrorCodeName(face.Error()));
        return Result<void>::Failure(face.Error());
    }

    faceEditor_ = Move(face.Value());
    auto font = shell.extensions.RegisterAssetEditor(
        ObjectTypeIdOf<Font>(),
        {.name = FontEditorName,
         .displayName = Text(FontEditorText),
         .make = AssetEditorFactory::CreateRaw(this, &FontEditorRegistration::MakeFontWindow),
         .layoutVersion = FontEditorLayoutVersion,
         .selfCheck = selfCheck(),
         .makeSample = makeSample(EngineFontPath),
         .lease = lease});
    if (!font) {
        Log::Error(LogEditorFont, "The font editor could not be registered ({Error})",
                   ErrorCodeName(font.Error()));
        return Result<void>::Failure(font.Error());
    }

    fontEditor_ = Move(font.Value());
    return Result<void>::Success();
}

Result<void> FontEditorRegistration::RegisterThumbnails(const Shell& shell,
                                                        const ModuleLease& lease) noexcept {
    const TypeId fonts[] = {ObjectTypeIdOf<Font>()};
    auto registered = shell.extensions.RegisterAssetThumbnail(
        fonts,
        {.make = AssetThumbnailMaker::CreateLambda(
             [](const AssetThumbnailArgs& args) noexcept { return MakeFontThumbnail(args); }),
         .showsName = true,
         .version = FontThumbnailVersion,
         .lease = lease});
    if (!registered) {
        Log::Error(LogEditorFont, "The font thumbnails could not be registered ({Error})",
                   ErrorCodeName(registered.Error()));
        return Result<void>::Failure(registered.Error());
    }

    fontThumbnail_ = Move(registered.Value());
    return Result<void>::Success();
}

Result<AssetEditorContent>
FontEditorRegistration::MakeFaceWindow(const AssetEditorArgs& args) noexcept {
    using Made = Result<AssetEditorContent>;
    auto window = SharedPtr<FontFaceEditorWindow>::TryMake(allocator_, allocator_);
    if (!window) {
        return Made::Failure(window.Error());
    }

    const auto built = window.Value()->Build({.editor = &args,
                                              .extensions = extensions_,
                                              .commandSet = faceCommandSet_,
                                              .source = &source_,
                                              .files = &files_});
    return built ? MakeWindowContent(allocator_, window.Value(), faceWindows_)
                 : Made::Failure(built.Error());
}

Result<AssetEditorContent>
FontEditorRegistration::MakeFontWindow(const AssetEditorArgs& args) noexcept {
    using Made = Result<AssetEditorContent>;
    // 설정 문맥은 셸이 창 재료로 준다. 붙이지 못한 까닭은 preferences가 남긴다. 그때 고른 색은 이
    // 실행 동안만 남는다.
    if (args.preview.settings != nullptr) {
        (void)preferences_.Attach(*args.preview.settings, platform::PhysicalFileSystem());
    }

    auto window = SharedPtr<FontEditorWindow>::TryMake(allocator_, allocator_);
    if (!window) {
        return Made::Failure(window.Error());
    }

    const auto built = window.Value()->Build({.editor = &args,
                                              .extensions = extensions_,
                                              .commandSet = fontCommandSet_,
                                              .source = &source_,
                                              .files = &files_,
                                              .preferences = &preferences_});
    if (!built) {
        return Made::Failure(built.Error());
    }

    auto content = MakeWindowContent(allocator_, window.Value(), fontWindows_);
    if (content && window.Value()->IsPrebaked()) {
        content.Value().layoutVariant = FontEditorPrebakedLayout;
        // 창은 release가 쥔다. 놓은 창은 줄 것이 없다.
        content.Value().companions = Delegate<Result<void>(Array<AssetId>&)>::CreateLambda(
            [weak = WeakPtr<FontEditorWindow>(window.Value())](Array<AssetId>& out) noexcept {
                const auto live = weak.Lock();
                return live ? live->AppendCompanions(out) : Result<void>::Success();
            });
    }

    return content;
}

bool FontEditorRegistration::SelfCheck(ui::Element& content,
                                       const PanelSelfCheckContext& context) noexcept {
    if (const SharedPtr<FontEditorWindow> font = FindWindow(fontWindows_, content)) {
        return font->SelfCheck(context);
    }

    if (const SharedPtr<FontFaceEditorWindow> face = FindWindow(faceWindows_, content)) {
        return face->SelfCheck(context);
    }

    Log::Error(LogEditorFont, "The font editor self check got content it did not make");
    return false;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
