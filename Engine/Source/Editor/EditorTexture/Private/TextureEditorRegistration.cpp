#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TextureEditorRegistration.h"

#include "EditorTextureLog.h"
#include "RenderTargetKinds.h"
#include "TextureEditorCommands.h"
#include "TextureThumbnail.h"

#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorFramework/Menus/MenuFillContext.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Shell/AssetCategory.h>
#include <EditorFramework/Shell/AssetEditorMenuContext.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorTexture/TextureEditorIds.h>
#include <Localization/Loc.h>
#include <Object/NativeClass.h>
#include <Platform/File.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiCore/ThemeColors.h>
#include <UiCore/VectorImageKey.h>

// 텍스처 편집기의 셸 등록이다(Docs/Design/TextureEditor.ko.md 7.3절).
namespace rocks::editor {

namespace {

constexpr TextLiteral TextureEditorDisplayText = Loc("TextureEditor.Name", "Texture Editor");
constexpr StringView TextureEditorMenuOwnerName = "EditorTexture";
constexpr ui::VectorImageKey TextureKindIcon = ui::VectorImageKey::FromPath("AssetBrowser/Texture");
constexpr ui::VectorImageKey TextureCubeKindIcon =
    ui::VectorImageKey::FromPath("AssetBrowser/TextureCube");
// 배치 판이다.
constexpr uint32 TextureEditorLayoutVersion = 1;

// 텍스처 종류 하나다(셸 테이블에서 옮겨 왔다 — 같은 Loc 키·아이콘·색·분류).
struct TextureKindRow {
    TypeId type;
    TextLiteral text;
    ui::VectorImageKey icon;
};

TextureKindRow TextureKindOf(usize index) noexcept {
    switch (index) {
    case 0:
        return {ObjectTypeIdOf<Texture2D>(), Loc("AssetKind.Texture2D", "Texture"),
                TextureKindIcon};
    case 1:
        return {ObjectTypeIdOf<Texture2DArray>(),
                Loc("AssetKind.Texture2DArray", "Texture 2D Array"), TextureKindIcon};
    case 2:
        return {ObjectTypeIdOf<VolumeTexture>(), Loc("AssetKind.VolumeTexture", "Volume Texture"),
                TextureKindIcon};
    case 3:
        return {ObjectTypeIdOf<TextureCube>(), Loc("AssetKind.TextureCube", "Texture Cube"),
                TextureCubeKindIcon};
    default:
        return {ObjectTypeIdOf<TextureCubeArray>(),
                Loc("AssetKind.TextureCubeArray", "Texture Cube Array"), TextureCubeKindIcon};
    }
}

// 이 편집기와 썸네일을 쓰는 타입이다: 텍스처 종류 다섯과 render target 종류 넷이다.
struct TextureEditorTypes {
    TextureEditorTypes() noexcept {
        for (usize index = 0; index < TextureEditorKindCount; ++index) {
            values[index] = TextureKindOf(index).type;
        }

        for (usize index = 0; index < RenderTargetKindCount; ++index) {
            values[TextureEditorKindCount + index] = RenderTargetKindType(index);
        }
    }

    TypeId values[TextureEditorKindCount + RenderTargetKindCount];
};

} // namespace

TextureEditorRegistration::TextureEditorRegistration(Allocator& allocator) noexcept
    : allocator_(allocator), windows_(allocator) {
}

TextureEditorRegistration::~TextureEditorRegistration() noexcept {
    Release();
}

Result<void> TextureEditorRegistration::Register(const Shell& shell, ModuleLease lease) noexcept {
    if (IsRegistered()) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    Result<void> ready = RegisterCommands(shell, lease);
    if (ready) {
        ready = RegisterToolBar(shell, lease);
    }

    for (usize index = 0; ready && index < TextureEditorKindCount; ++index) {
        ready = RegisterKind(shell, index, lease);
    }

    if (ready) {
        ready = RegisterEditor(shell, lease);
    }

    if (ready) {
        ready = RegisterThumbnail(shell, lease);
    }

    if (!ready) {
        ReleaseTokens();
        return ready;
    }

    extensions_ = &shell.extensions;
    openSettings_ = shell.openSettings;
    return Result<void>::Success();
}

void TextureEditorRegistration::Release() noexcept {
    ReleaseTokens();
    preferences_.Detach();
    extensions_ = nullptr;
    openSettings_ = nullptr;
}

void TextureEditorRegistration::ReleaseTokens() noexcept {
    thumbnail_.Reset();
    // 편집기 등록을 먼저 놓는다(host가 그 창 내용을 놓는다).
    editor_.Reset();
    for (AssetKindToken& kind : kinds_) {
        kind.Reset();
    }

    menuOwner_.Reset();
    commandsToken_.Reset();
}

Result<void> TextureEditorRegistration::RegisterCommands(const Shell& shell,
                                                         const ModuleLease& lease) noexcept {
    if (!commandSet_) {
        auto made = SharedPtr<ui::CommandSet>::TryMake(allocator_, allocator_);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        commandSet_ = Move(made.Value());
    }

    Result<void> ready = DefineTextureEditorCommands(*commandSet_);
    if (ready) {
        auto token = shell.commands.RegisterSet(TextureEditorCommandSetName, *commandSet_, lease);
        if (token) {
            commandsToken_ = Move(token.Value());
        } else {
            ready = Result<void>::Failure(token.Error());
        }
    }

    if (!ready) {
        Log::Error(LogEditorTexture,
                   "The texture editor commands could not be registered ({Error})",
                   ErrorCodeName(ready.Error()));
    }

    return ready;
}

Result<void> TextureEditorRegistration::RegisterToolBar(const Shell& shell,
                                                        const ModuleLease& lease) noexcept {
    auto owner = shell.menus.CreateOwner(TextureEditorMenuOwnerName, lease);
    if (!owner) {
        Log::Error(LogEditorTexture, "The texture editor menu owner could not be made ({Error})",
                   ErrorCodeName(owner.Error()));
        return Result<void>::Failure(owner.Error());
    }

    // 툴바는 host가 창을 열 때 등록한다(등록 전 이름에도 더한다 — RocksStrata 25장 STD74).
    menuOwner_ = Move(owner.Value());
    TextureEditorRegistration* self = this;
    auto added = shell.menus.AddDynamicSection(
        menuOwner_, TextureEditorToolBarName, {.name = TextureEditorViewSection},
        {.toolBar = ToolBarDynamicFill::CreateLambda(
             [self](ui::ToolBarBuilder& bar, const MenuFillContext& context) noexcept {
                 return self->FillToolBar(bar, context);
             })});
    if (!added) {
        Log::Error(LogEditorTexture, "The texture editor toolbar could not be registered ({Error})",
                   ErrorCodeName(added.Error()));
    }

    return added;
}

Result<void> TextureEditorRegistration::RegisterKind(const Shell& shell, usize index,
                                                     const ModuleLease& lease) noexcept {
    const TextureKindRow row = TextureKindOf(index);
    auto kind = shell.kinds.Register({.type = row.type,
                                      .displayName = Text(row.text),
                                      .icon = row.icon,
                                      .tint = ui::ThemeSlot::AccentRed,
                                      .categories = AssetCategoryBit(AssetCategory::Texture),
                                      .open = {},
                                      .create = {},
                                      .lease = lease});
    if (!kind) {
        Log::Error(LogEditorTexture, "The {Kind} asset kind could not be registered ({Error})",
                   Text(row.text).SourcePattern(), ErrorCodeName(kind.Error()));
        return Result<void>::Failure(kind.Error());
    }

    kinds_[index] = Move(kind.Value());
    return Result<void>::Success();
}

Result<void> TextureEditorRegistration::RegisterEditor(const Shell& shell,
                                                       const ModuleLease& lease) noexcept {
    const TextureEditorTypes types;
    TextureEditorRegistration* self = this;
    auto editor = shell.extensions.RegisterAssetEditor(
        Span<const TypeId>(types.values),
        {.name = TextureEditorName,
         .displayName = Text(TextureEditorDisplayText),
         .make = AssetEditorFactory::CreateLambda(
             [self](const AssetEditorArgs& args) noexcept { return self->Make(args); }),
         .layoutVersion = TextureEditorLayoutVersion,
         .selfCheck = AssetEditorSelfCheck::CreateLambda(
             [self](ui::Element& content, const PanelSelfCheckContext& context) noexcept {
                 return self->SelfCheck(content, context);
             }),
         .lease = lease});
    if (!editor) {
        Log::Error(LogEditorTexture, "The texture editor could not be registered ({Error})",
                   ErrorCodeName(editor.Error()));
        return Result<void>::Failure(editor.Error());
    }

    editor_ = Move(editor.Value());
    return Result<void>::Success();
}

Result<void> TextureEditorRegistration::RegisterThumbnail(const Shell& shell,
                                                          const ModuleLease& lease) noexcept {
    const TextureEditorTypes types;
    auto thumbnail = shell.extensions.RegisterAssetThumbnail(
        Span<const TypeId>(types.values),
        {.make = AssetThumbnailMaker::CreateLambda(
             [](const AssetThumbnailArgs& args) noexcept { return MakeTextureThumbnail(args); }),
         .version = TextureThumbnailVersion,
         .lease = lease});
    if (!thumbnail) {
        Log::Error(LogEditorTexture, "The texture thumbnails could not be registered ({Error})",
                   ErrorCodeName(thumbnail.Error()));
        return Result<void>::Failure(thumbnail.Error());
    }

    thumbnail_ = Move(thumbnail.Value());
    return Result<void>::Success();
}

Result<AssetEditorContent> TextureEditorRegistration::Make(const AssetEditorArgs& args) noexcept {
    // 설정 문맥은 셸이 창 재료로 준다. 붙이지 못한 까닭은 preferences가 남긴다 — 값은 이 실행
    // 동안만 남는다.
    if (args.preview.settings != nullptr) {
        (void)preferences_.Attach(*args.preview.settings, platform::PhysicalFileSystem());
    }

    auto window = SharedPtr<TextureEditorWindow>::TryMake(allocator_, allocator_);
    if (!window) {
        return Result<AssetEditorContent>::Failure(window.Error());
    }

    if (auto built = window.Value()->Build({.editor = &args,
                                            .extensions = extensions_,
                                            .commandSet = commandSet_,
                                            .preferences = &preferences_,
                                            .openSettings = openSettings_});
        !built) {
        return Result<AssetEditorContent>::Failure(built.Error());
    }

    for (usize index = windows_.Size(); index > 0; --index) {
        if (!windows_[index - 1].Lock()) {
            (void)windows_.TryRemoveAt(index - 1);
        }
    }

    if (auto kept = windows_.TryPushBack(WeakPtr<TextureEditorWindow>(window.Value())); !kept) {
        window.Value()->Release();
        return Result<AssetEditorContent>::Failure(kept.Error());
    }

    // 창 내용 객체는 release가 쥔다(host가 release를 부른 뒤 놓는다).
    SharedPtr<TextureEditorWindow> kept = window.Value();
    auto release = Delegate<void()>::TryCreateLambda(
        allocator_, [kept = Move(kept)]() noexcept { kept->Release(); });
    if (!release) {
        window.Value()->Release();
        return Result<AssetEditorContent>::Failure(release.Error());
    }

    // 단축키에 수정키 없는 F가 있어 창 전체가 아니라 화면이 키 초점일 때만 듣는다(글 칸에 f를 쳐도
    // 화면이 움직이지 않는다).
    const SharedPtr<ui::DockManager>& docks = window.Value()->Docks();
    return Result<AssetEditorContent>::Success({.element = SharedPtr<ui::Element>(docks),
                                                .commands = {},
                                                .elementCommands = window.Value()->Commands(),
                                                .docks = docks,
                                                .release = Move(release.Value()),
                                                .lease = {}});
}

SharedPtr<TextureEditorWindow>
TextureEditorRegistration::FindWindow(const ui::Element* docks) const noexcept {
    for (const WeakPtr<TextureEditorWindow>& weak : windows_) {
        SharedPtr<TextureEditorWindow> window = weak.Lock();
        if (window && docks != nullptr &&
            static_cast<const ui::Element*>(window->Docks().Get()) == docks) {
            return window;
        }
    }

    return {};
}

Result<void> TextureEditorRegistration::FillToolBar(ui::ToolBarBuilder& bar,
                                                    const MenuFillContext& context) noexcept {
    const AssetEditorMenuContext* editor = context.Find<AssetEditorMenuContext>();
    const SharedPtr<TextureEditorWindow> window =
        editor != nullptr ? FindWindow(editor->docks) : SharedPtr<TextureEditorWindow>{};
    // 창이 놓인 뒤의 다시 짓기나 메뉴 편집기의 미리 보기에는 창이 없다 — 칸이 없다.
    return window ? window->FillToolBar(bar) : Result<void>::Success();
}

bool TextureEditorRegistration::SelfCheck(ui::Element& content,
                                          const PanelSelfCheckContext& context) noexcept {
    if (const SharedPtr<TextureEditorWindow> window = FindWindow(&content)) {
        return window->SelfCheck(context);
    }

    Log::Error(LogEditorTexture, "The texture editor self check got content it did not make");
    return false;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
