#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "RenderTargetOutputs.h"

#include "EditorTextureLog.h"
#include "RenderTargetSaveDialog.h"
#include "RenderTargetStaticTexture.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/LogicalPath.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/Path.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/AssetEditing/EditableContent.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/Menus/MenuFillContext.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <EditorFramework/Rendering/ShellSceneRendering.h>
#include <EditorFramework/Shell/AssetContextMenuContext.h>
#include <Localization/Loc.h>
#include <UiCore/Element.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Notifications/NotificationInfo.h>

// Docs/Design/RenderTargetTexture.ko.md 8.1–8.3절.
namespace rocks::editor {

namespace {

constexpr TextLiteral MenuHeadingText = Loc("RenderTarget.Menu.Heading", "Render Target");
constexpr TextLiteral StaticText = Loc("RenderTarget.Menu.Static", "Create Static Texture");
constexpr TextLiteral StaticToolTipText =
    Loc("RenderTarget.Menu.StaticToolTip",
        "Creates a texture asset from the current contents of the render target.");
constexpr TextLiteral ExportText = Loc("RenderTarget.Menu.Export", "Export to File...");
constexpr TextLiteral ExportToolTipText =
    Loc("RenderTarget.Menu.ExportToolTip",
        "Saves the current contents of the render target as a PNG or OpenEXR file.");
constexpr TextLiteral StaticDoneText = Loc("RenderTarget.Static.Done", "{Name} was created");
constexpr TextLiteral StaticFailedText =
    Loc("RenderTarget.Static.Failed", "A static texture could not be created from {Name}");
constexpr TextLiteral ExportDoneText = Loc("RenderTarget.Export.Done", "{Name} was saved");
constexpr TextLiteral ExportFailedText =
    Loc("RenderTarget.Export.Failed", "{Name} could not be exported");
constexpr TextLiteral IntegerReasonText =
    Loc("RenderTarget.Output.Integer", "Integer render targets are not supported.");
constexpr TextLiteral NotRenderingReasonText =
    Loc("RenderTarget.Output.NotRendering", "The editor is not rendering the scene.");

constexpr TextLiteral TooLargeReasonText =
    Loc("RenderTarget.Output.TooLarge", "The render target is too large.");
constexpr TextLiteral ReadOnlyReasonText =
    Loc("RenderTarget.Output.ReadOnly", "The folder is read-only.");

// 항목을 더할 메뉴다(AssetContextMenuPrefix + 종류의 도구 이름). 종류 넷의 메뉴가 첫째를
// 물려받는다.
constexpr StringView AnyRenderTargetMenu = "AssetBrowser.AssetContextMenu.RenderTargetTexture";
constexpr StringView RenderTarget2DMenu = "AssetBrowser.AssetContextMenu.RenderTargetTexture2D";

// 읽기의 오류를 사람이 읽을 까닭으로 바꾼다. 모르는 오류면 비어 있다.
Text CaptureReason(ErrorCode error) noexcept {
    switch (error) {
    case ErrorCode::Unsupported:
        return Text(IntegerReasonText);
    case ErrorCode::NotReady:
        return Text(NotRenderingReasonText);
    case ErrorCode::CapacityExceeded:
        return Text(TooLargeReasonText);
    default:
        return Text();
    }
}

} // namespace

RenderTargetOutputs::RenderTargetOutputs(Allocator& allocator) noexcept
    : allocator_(allocator),
      captures_(allocator, RenderTargetCaptures::FindCache::CreateLambda([this]() noexcept {
                    const ShellSceneRendering* scenes =
                        extensions_ != nullptr ? extensions_->Scenes() : nullptr;
                    return scenes != nullptr ? scenes->Textures() : nullptr;
                })),
      menuAssets_(allocator) {
}

RenderTargetOutputs::~RenderTargetOutputs() noexcept {
    Release();
}

Result<void> RenderTargetOutputs::Register(const Shell& shell, const ModuleLease& lease) noexcept {
    if (extensions_ != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto dialog = SharedPtr<RenderTargetSaveDialog>::TryMake(allocator_, allocator_);
    if (!dialog) {
        return Result<void>::Failure(dialog.Error());
    }

    extensions_ = &shell.extensions;
    notifications_ = &shell.notifications;
    dialog_ = Move(dialog.Value());
    auto frame = shell.extensions.RegisterFrameExtension(
        {.owner = "EditorTexture",
         .update = Delegate<void()>::CreateRaw(&captures_, &RenderTargetCaptures::Tick),
         .needsFrames = Delegate<bool()>::CreateRaw(&captures_, &RenderTargetCaptures::IsBusy),
         .detach = Delegate<void()>::CreateRaw(this, &RenderTargetOutputs::Stop),
         .lease = lease});
    auto registered =
        frame ? RegisterMenus(shell.menus, lease) : Result<void>::Failure(frame.Error());
    if (!registered) {
        Log::Error(LogEditorTexture, "The render target menus could not be registered ({Error})",
                   ErrorCodeName(registered.Error()));
        Release();
        return registered;
    }

    frame_ = Move(frame.Value());
    return registered;
}

Result<void> RenderTargetOutputs::RegisterMenus(MenuRegistry& menus,
                                                const ModuleLease& lease) noexcept {
    auto owner = menus.CreateOwner("EditorTextureRenderTargets", lease);
    if (!owner) {
        return Result<void>::Failure(owner.Error());
    }

    menuOwner_ = Move(owner.Value());
    // 이름이 같은 묶음은 물려받은 메뉴에서 하나로 합쳐진다.
    const auto add = [&](StringView menu, MenuDynamicFill&& fill) noexcept {
        return menus.AddDynamicSection(menuOwner_, menu,
                                       {.name = RenderTargetOutputMenuSection,
                                        .heading = Text(MenuHeadingText),
                                        .insert = {.position = MenuInsertPosition::Last}},
                                       {.menu = Move(fill)});
    };
    if (auto added = add(AnyRenderTargetMenu,
                         MenuDynamicFill::CreateRaw(this, &RenderTargetOutputs::FillStaticEntry));
        !added) {
        return added;
    }

    return add(RenderTarget2DMenu,
               MenuDynamicFill::CreateRaw(this, &RenderTargetOutputs::FillExportEntry));
}

void RenderTargetOutputs::Stop() noexcept {
    captures_.Stop();
    isReadingExport_ = false;
}

bool RenderTargetOutputs::IsExporting() const noexcept {
    return isReadingExport_ || (dialog_ && dialog_->IsPending());
}

void RenderTargetOutputs::Release() noexcept {
    Stop();
    frame_.Reset();
    menuOwner_.Reset();
    // 열린 저장 창의 결과는 버린다(약한 고리로 돌아온다).
    dialog_.Reset();
    menuAssets_.Clear();
    extensions_ = nullptr;
    notifications_ = nullptr;
}

Result<void> RenderTargetOutputs::FillStaticEntry(ui::MenuBuilder& menu,
                                                  const MenuFillContext& context) noexcept {
    const AssetContextMenuContext* selected = context.Find<AssetContextMenuContext>();
    if (selected == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    menuAssets_.Clear();
    if (auto kept = menuAssets_.TryAppend(selected->assets); !kept) {
        return kept;
    }

    menu.AddEntry(StaticText, {.execute = Delegate<void()>::CreateLambda(
                                   [this]() noexcept { CreateStaticTextures(menuAssets_.View()); }),
                               .toolTip = StaticToolTipText});
    return Result<void>::Success();
}

Result<void> RenderTargetOutputs::FillExportEntry(ui::MenuBuilder& menu,
                                                  const MenuFillContext& context) noexcept {
    const AssetContextMenuContext* selected = context.Find<AssetContextMenuContext>();
    if (selected == nullptr || selected->assets.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const bool isSingle = selected->assets.Size() == 1;
    menu.AddEntry(ExportText,
                  {.execute = Delegate<void()>::CreateLambda(
                       [this, asset = selected->assets[0], from = selected->anchor]() noexcept {
                           Export(asset, from);
                       }),
                   .canExecute = Delegate<bool()>::CreateLambda(
                       [this, isSingle]() noexcept { return isSingle && !IsExporting(); }),
                   .toolTip = ExportToolTipText});
    return Result<void>::Success();
}

void RenderTargetOutputs::CreateStaticTextures(Span<const AssetId> assets) noexcept {
    for (const AssetId& asset : assets) {
        if (IsReadOnly(asset)) {
            NotifyFailed(Text::Format(StaticFailedText, {{"Name", NameOf(asset)}}),
                         ErrorCode::PermissionDenied, Text(ReadOnlyReasonText));
            continue;
        }

        auto started =
            captures_.Start(asset, RenderTargetCaptures::Done::CreateLambda(
                                       [this, asset](Result<RenderTargetImages>& images) noexcept {
                                           FinishStaticTexture(asset, images);
                                       }));
        if (!started) {
            NotifyFailed(Text::Format(StaticFailedText, {{"Name", NameOf(asset)}}), started.Error(),
                         CaptureReason(started.Error()));
        }
    }
}

void RenderTargetOutputs::FinishStaticTexture(const AssetId& asset,
                                              Result<RenderTargetImages>& images) noexcept {
    auto made = [&]() noexcept -> Result<AssetId> {
        if (!images) {
            return Result<AssetId>::Failure(images.Error());
        }

        const auto entry = EntryOf(asset);
        if (!entry) {
            return Result<AssetId>::Failure(entry.Error());
        }

        auto path = TryFormat(allocator_, "{}{}", entry.Value()->path.View(),
                              RenderTargetStaticTextureSuffix);
        if (!path) {
            return Result<AssetId>::Failure(path.Error());
        }

        // EntryOf가 세션을 확인했다.
        return CreateRenderTargetStaticTexture(allocator_, *extensions_->AssetSession(),
                                               path.Value().View(), images.Value());
    }();
    if (made) {
        NotifyDone(Text::Format(StaticDoneText, {{"Name", NameOf(made.Value())}}));
    } else {
        NotifyFailed(Text::Format(StaticFailedText, {{"Name", NameOf(asset)}}), made.Error(),
                     images ? Text() : CaptureReason(made.Error()));
    }
}

void RenderTargetOutputs::Export(const AssetId& asset, const WeakPtr<ui::Element>& from) noexcept {
    if (IsExporting()) {
        NotifyFailed(Text::Format(ExportFailedText, {{"Name", NameOf(asset)}}), ErrorCode::Busy);
        return;
    }

    auto started = captures_.Start(
        asset, RenderTargetCaptures::Done::CreateLambda(
                   [this, asset, from](Result<RenderTargetImages>& images) noexcept {
                       FinishExport(asset, from, images);
                   }));
    if (!started) {
        NotifyFailed(Text::Format(ExportFailedText, {{"Name", NameOf(asset)}}), started.Error(),
                     CaptureReason(started.Error()));
        return;
    }

    isReadingExport_ = true;
}

void RenderTargetOutputs::FinishExport(const AssetId& asset, const WeakPtr<ui::Element>& from,
                                       Result<RenderTargetImages>& images) noexcept {
    isReadingExport_ = false;
    const auto fail = [&](ErrorCode error, Text&& reason = {}) noexcept {
        NotifyFailed(Text::Format(ExportFailedText, {{"Name", NameOf(asset)}}), error,
                     Move(reason));
    };
    if (!images) {
        fail(images.Error(), CaptureReason(images.Error()));
        return;
    }

    const SharedPtr<ui::Element> window = from.Lock();
    if (!window || images.Value().images.Size() != 1) {
        fail(ErrorCode::NotFound);
        return;
    }

    const auto entry = EntryOf(asset);
    const auto name = entry ? Path::FileName(entry.Value()->path.View(), PathStyle::Posix)
                            : Result<StringView>::Failure(entry.Error());
    if (!name) {
        fail(name.Error());
        return;
    }

    auto opened = dialog_->Open(
        *window, name.Value(), Move(images.Value().images[0]),
        RenderTargetSaveDialog::Done::CreateLambda(
            [this, asset](StringView file, ErrorCode error) noexcept {
                if (error != ErrorCode::None) {
                    NotifyFailed(Text::Format(ExportFailedText, {{"Name", NameOf(asset)}}), error);
                    return;
                }

                const auto saved = Path::FileName(file);
                NotifyDone(Text::Format(ExportDoneText,
                                        {{"Name", Text::FromValue(saved ? saved.Value() : file)}}));
            }));
    if (!opened) {
        fail(opened.Error());
    }
}

Result<const AssetIndexEntry*> RenderTargetOutputs::EntryOf(const AssetId& asset) const noexcept {
    EditorAssetSession* session = extensions_ != nullptr ? extensions_->AssetSession() : nullptr;
    const AssetIndex* index =
        session != nullptr && session->IsOpen() ? session->Packages().Index() : nullptr;
    return index != nullptr ? index->FindById(asset)
                            : Result<const AssetIndexEntry*>::Failure(ErrorCode::NotReady);
}

bool RenderTargetOutputs::IsReadOnly(const AssetId& asset) const noexcept {
    // 찾지 못한 까닭은 만들 때 알린다.
    const auto entry = EntryOf(asset);
    return entry &&
           !IsEditableContentMount(extensions_->AssetSession()->Layout(), entry.Value()->mount);
}

Text RenderTargetOutputs::NameOf(const AssetId& asset) const noexcept {
    if (const auto entry = EntryOf(asset)) {
        const StringView path = entry.Value()->path.View();
        const auto name = Path::FileName(path, PathStyle::Posix);
        return Text::FromValue(name ? name.Value() : path);
    }

    auto text = TryFormat(allocator_, "{}", asset);
    return text ? Text::FromValue(text.Value().View()) : Text();
}

void RenderTargetOutputs::NotifyDone(Text&& text) noexcept {
    if (notifications_ == nullptr) {
        return;
    }

    ui::NotificationInfo info(allocator_);
    info.text = Move(text);
    info.defaultState = ui::NotificationCompletionState::Success;
    // 띄우지 못하면 Add가 원인 Warning을 남긴다.
    (void)notifications_->Add(Move(info));
}

void RenderTargetOutputs::NotifyFailed(Text&& text, ErrorCode error, Text&& reason) noexcept {
    Log::Error(LogEditorTexture, "The contents of a render target could not be used ({Error})",
               ErrorCodeName(error));
    if (notifications_ == nullptr) {
        return;
    }

    ui::NotificationInfo info(allocator_);
    info.text = Move(text);
    info.subText = reason.IsEmpty() ? Text::FromValue(ErrorCodeName(error)) : Move(reason);
    info.defaultState = ui::NotificationCompletionState::Fail;
    (void)notifications_->AddShowLogLink(info);
    (void)notifications_->Add(Move(info));
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
