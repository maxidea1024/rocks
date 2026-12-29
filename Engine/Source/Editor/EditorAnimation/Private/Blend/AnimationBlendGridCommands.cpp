#include "AnimationBlendGridCommands.h"

#include "../EditorAnimationLog.h"
#include "AnimationBlendEdits.h"
#include "AnimationBlendGrid.h"
#include "AnimationBlendGridView.h"
#include "AnimationBlendSampleCells.h"
#include "AnimationBlendSampleText.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <Input/InputTypes.h>
#include <Localization/Loc.h>
#include <UiCore/KeyEvent.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Menus/MenuPanel.h>

namespace rocks::editor {

namespace animation_blend_grid_commands {

constexpr StringView CutTitle = "Cut Sample";
constexpr StringView DeleteTitle = "Delete Sample";

constexpr Guid SampleCommands[] = {GenericCutCommand, GenericCopyCommand, GenericPasteCommand,
                                   GenericDeleteCommand};

constexpr TextLiteral SampleHeading =
    Loc("AnimationBlendEditor.Grid.SampleMenu", "Sample",
        {.note = "Menu section with the commands of one blend sample."});
constexpr TextLiteral OpenAssetText = Loc("AnimationBlendEditor.Grid.OpenAsset", "Open Asset");
constexpr TextLiteral BrowseAssetText =
    Loc("AnimationBlendEditor.Grid.BrowseToAsset", "Browse to Asset");
constexpr TextLiteral CopyFailedText =
    Loc("AnimationBlendEditor.Edit.CopyFailed", "The blend sample could not be copied.");
constexpr TextLiteral ClipboardFailedText =
    Loc("AnimationBlendEditor.Edit.ClipboardFailed", "The clipboard could not be read.");

} // namespace animation_blend_grid_commands

AnimationBlendGridCommands::AnimationBlendGridCommands(Allocator& allocator) noexcept
    : allocator_(allocator) {
}

AnimationBlendGridCommands::~AnimationBlendGridCommands() noexcept {
    Release();
}

Result<void> AnimationBlendGridCommands::Start(StartArgs&& args) noexcept {
    if (!args.grid || args.grid->View().Menu() == nullptr || args.edits == nullptr ||
        !args.shaper) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (args_.grid) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    args_ = Move(args);
    auto keys = MakeList(PasteSpot::Pointer);
    auto menu = keys ? MakeList(PasteSpot::Menu) : Result<SharedPtr<ui::CommandList>>::Success({});
    args_.shell = nullptr;
    if (!keys || !menu) {
        Release();
        return Result<void>::Failure(!keys ? keys.Error() : menu.Error());
    }

    keys_ = Move(keys.Value());
    menuCommands_ = Move(menu.Value());
    AttachHandlers();
    return Result<void>::Success();
}

void AnimationBlendGridCommands::AttachHandlers() noexcept {
    // 처리기가 창을 닫아 이 객체를 놓을 수 있다.
    const WeakPtr<AnimationBlendGridCommands> weak = WeakFromThis();
    AnimationBlendGridView& view = args_.grid->View();
    view.SetOnKey(
        AnimationBlendGridView::KeyHandler::CreateLambda([weak](const ui::KeyEvent& key) noexcept {
            const SharedPtr<AnimationBlendGridCommands> self = weak.Lock();
            return self && self->OnKey(key);
        }));
    view.SetOnRightClick(AnimationBlendGridView::ClickHandler::CreateLambda(
        [weak](const ui::PointerEvent& event, const Optional<uint32>& sample) noexcept {
            if (const SharedPtr<AnimationBlendGridCommands> self = weak.Lock()) {
                self->OnRightClick(event, sample);
            }
        }));
    view.SetOnDoubleClick(AnimationBlendGridView::ClickHandler::CreateLambda(
        [weak](const ui::PointerEvent&, const Optional<uint32>& sample) noexcept {
            if (const SharedPtr<AnimationBlendGridCommands> self = weak.Lock()) {
                self->OnDoubleClick(sample);
            }
        }));
    view.SetMenuFactory(ui::MenuAnchor::MenuFactory::CreateLambda([weak]() noexcept {
        const SharedPtr<AnimationBlendGridCommands> self = weak.Lock();
        return self ? self->MakeMenu()
                    : Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotReady);
    }));
}

void AnimationBlendGridCommands::Release() noexcept {
    if (args_.grid) {
        AnimationBlendGridView& view = args_.grid->View();
        view.SetOnKey({});
        view.SetOnRightClick({});
        view.SetOnDoubleClick({});
        view.SetMenuFactory({});
    }

    // 이 처리기들 안에서 창을 닫을 수 있다. 실행 중인 것은 비울 수만 있다.
    args_.openAsset.Unbind();
    args_.browseAsset.Unbind();
    args_.onNotice.Unbind();
    args_.grid.Reset();
    args_.shaper.Reset();
    args_.samples.Reset();
    args_.rowUi = {};
    args_.edits = nullptr;
    args_.shell = nullptr;
    args_.platform = {};
    menuSample_.Reset();
    menuValue_.Reset();
}

Result<SharedPtr<ui::CommandList>> AnimationBlendGridCommands::MakeList(PasteSpot spot) noexcept {
    using namespace animation_blend_grid_commands;
    using ListResult = Result<SharedPtr<ui::CommandList>>;
    const ui::CommandSet* const set =
        args_.shell != nullptr ? args_.shell->FindSet(GenericCommandSetName) : nullptr;
    if (set == nullptr) {
        if (spot == PasteSpot::Pointer) {
            Log::Warning(LogEditorAnimation,
                         "The animation blend editor has no {Set} command set; the keys and menu "
                         "commands of blend samples are unavailable",
                         GenericCommandSetName);
        }

        return ListResult::Success({});
    }

    auto list =
        SharedPtr<ui::CommandList>::TryMake(allocator_, allocator_, *set, args_.shell->Bindings());
    if (!list) {
        return ListResult::Failure(list.Error());
    }

    const WeakPtr<AnimationBlendGridCommands> weak = WeakFromThis();
    for (const Guid& command : SampleCommands) {
        auto mapped = list.Value()->Map(
            command, {.execute = Delegate<void()>::CreateLambda([weak, command, spot]() noexcept {
                          if (const SharedPtr<AnimationBlendGridCommands> self = weak.Lock();
                              self && self->args_.grid) {
                              self->Run(command, spot == PasteSpot::Menu
                                                     ? self->menuValue_
                                                     : self->args_.grid->View().PointerValue());
                          }
                      }),
                      .canExecute = Delegate<bool()>::CreateLambda([weak, command]() noexcept {
                          const SharedPtr<AnimationBlendGridCommands> self = weak.Lock();
                          return self && self->CanRun(command);
                      })});
        if (!mapped) {
            return ListResult::Failure(mapped.Error());
        }
    }

    return ListResult::Success(Move(list.Value()));
}

// ---- 화면의 처리기 ----

bool AnimationBlendGridCommands::OnKey(const ui::KeyEvent& key) const noexcept {
    return key.input.type == input::InputEventType::KeyDown && keys_ &&
           keys_->Process(key.chord, key.input.repeat);
}

void AnimationBlendGridCommands::OnRightClick(const ui::PointerEvent& event,
                                              const Optional<uint32>& sample) noexcept {
    AnimationBlendGridView& view = args_.grid->View();
    menuSample_ = sample;
    menuValue_ = view.FindValue(event.position, false);
    if (!menuValue_) {
        // 축의 글자 위에서 눌렀다.
        menuValue_ = view.PointerValue();
    }

    if (auto opened = view.OpenMenu(event.position, event.userId); !opened) {
        Log::Warning(LogEditorAnimation, "The menu of the blend grid could not be opened: {Error}",
                     ErrorCodeName(opened.Error()));
    }
}

void AnimationBlendGridCommands::OnDoubleClick(const Optional<uint32>& sample) noexcept {
    const AssetId clip = sample ? args_.edits->SampleClip(*sample) : AssetId{};
    if (!clip.IsNull()) {
        args_.openAsset.ExecuteIfBound(clip);
    }
}

Result<SharedPtr<ui::Element>> AnimationBlendGridCommands::MakeMenu() noexcept {
    using namespace animation_blend_grid_commands;
    using ElementResult = Result<SharedPtr<ui::Element>>;
    if (!args_.grid) {
        return ElementResult::Failure(ErrorCode::NotReady);
    }

    AnimationBlendGridView& view = args_.grid->View();
    auto context = ui::MenuContext::ForElement(allocator_, view, args_.shaper, *view.Menu());
    if (!context) {
        return ElementResult::Failure(context.Error());
    }

    ui::MenuBuilder menu(context.Value(), view.Menu());
    if (menuSample_ && args_.samples) {
        AddSampleFields(menu, *menuSample_);
    }

    menu.BeginSection(Text(SampleHeading));
    if (menuSample_) {
        if (menuCommands_) {
            menu.AddCommand(GenericCutCommand, *menuCommands_);
            menu.AddCommand(GenericCopyCommand, *menuCommands_);
            menu.AddCommand(GenericDeleteCommand, *menuCommands_);
        }

        const AssetId clip = args_.edits->SampleClip(*menuSample_);
        AddAssetEntry(menu, OpenAssetText, args_.openAsset, clip);
        AddAssetEntry(menu, BrowseAssetText, args_.browseAsset, clip);
    } else if (menuCommands_) {
        menu.AddCommand(GenericPasteCommand, *menuCommands_);
    }

    args_.grid->AddViewOptions(menu);
    auto panel = menu.MakePanel();
    return panel ? ElementResult::Success(panel.Value()) : ElementResult::Failure(panel.Error());
}

void AnimationBlendGridCommands::AddSampleFields(ui::MenuBuilder& menu, uint32 sample) noexcept {
    // 옮기거나 복사하면 메뉴를 연 자리의 뜻이 바뀐다. 메뉴를 닫는다.
    auto panel = args_.samples->MakePanel(
        sample, allocator_, args_.rowUi,
        Delegate<void()>::CreateLambda([weak = WeakFromThis()]() noexcept {
            const SharedPtr<AnimationBlendGridCommands> self = weak.Lock();
            ui::Application* const app =
                self && self->args_.grid ? ui::Application::Find(*self->args_.grid) : nullptr;
            if (app != nullptr) {
                app->DismissPopups();
            }
        }));
    if (!panel) {
        Log::Warning(LogEditorAnimation,
                     "The fields of the blend sample could not be shown: {Error}",
                     ErrorCodeName(panel.Error()));
        return;
    }

    menu.AddWidget(Text(), panel.Value());
}

void AnimationBlendGridCommands::AddAssetEntry(ui::MenuBuilder& menu, TextLiteral label,
                                               const AssetHandler& handler, AssetId clip) noexcept {
    const bool canOpen = handler.IsBound() && !clip.IsNull();
    const bool isOpen = &handler == &args_.openAsset;
    menu.AddEntry(
        Text(label),
        {.execute = Delegate<void()>::CreateLambda([weak = WeakFromThis(), clip,
                                                    isOpen]() noexcept {
             if (const SharedPtr<AnimationBlendGridCommands> self = weak.Lock()) {
                 (isOpen ? self->args_.openAsset : self->args_.browseAsset).ExecuteIfBound(clip);
             }
         }),
         .canExecute = Delegate<bool()>::CreateLambda([canOpen]() noexcept { return canOpen; })});
}

// ---- 명령 ----

bool AnimationBlendGridCommands::CanRun(Guid command) const noexcept {
    if (!args_.grid) {
        return false;
    }

    if (command == GenericPasteCommand) {
        if (!args_.edits->CanEdit() || args_.platform.readClipboardText == nullptr) {
            return false;
        }

        // 메뉴를 그릴 때마다 묻는 것이라 읽지 못해도 알리지 않는다.
        String text(allocator_);
        return args_.platform.readClipboardText(text).IsOk() &&
               IsAnimationBlendSampleText(text.View());
    }

    const Optional<uint32>& selected = args_.grid->View().Selected();
    if (!selected) {
        return false;
    }

    if (command == GenericDeleteCommand) {
        return args_.edits->CanEdit();
    }

    const bool canCopy = args_.platform.writeClipboardText != nullptr &&
                         !args_.edits->SampleClip(*selected).IsNull();
    return (command == GenericCopyCommand && canCopy) ||
           (command == GenericCutCommand && canCopy && args_.edits->CanEdit());
}

void AnimationBlendGridCommands::Run(Guid command, const Optional<Vec2d>& pasteAt) noexcept {
    using namespace animation_blend_grid_commands;
    if (!CanRun(command)) {
        return;
    }

    if (command == GenericPasteCommand) {
        Paste(pasteAt);
    } else if (command == GenericDeleteCommand) {
        Remove(DeleteTitle);
    } else if (Copy() && command == GenericCutCommand) {
        Remove(CutTitle);
    }
}

bool AnimationBlendGridCommands::Copy() noexcept {
    String text(allocator_);
    auto copied = args_.edits->CopySample(*args_.grid->View().Selected(), text);
    if (copied) {
        copied = args_.platform.writeClipboardText(text.View());
    }

    if (!copied) {
        Log::Warning(LogEditorAnimation, "The selected blend sample could not be copied: {Error}",
                     ErrorCodeName(copied.Error()));
        args_.onNotice.ExecuteIfBound(Text(animation_blend_grid_commands::CopyFailedText));
    }

    return copied.IsOk();
}

void AnimationBlendGridCommands::Remove(StringView title) noexcept {
    const SharedPtr<AnimationBlendGrid> grid = args_.grid;
    if (args_.edits->RemoveSample(title, *grid->View().Selected())) {
        // 번호가 당겨져 다음 표본이 고른 것처럼 남는다.
        grid->View().Refresh();
        grid->View().Select({});
    }
}

void AnimationBlendGridCommands::Paste(const Optional<Vec2d>& at) noexcept {
    String text(allocator_);
    if (auto read = args_.platform.readClipboardText(text); !read) {
        Log::Warning(LogEditorAnimation, "The clipboard could not be read: {Error}",
                     ErrorCodeName(read.Error()));
        args_.onNotice.ExecuteIfBound(Text(animation_blend_grid_commands::ClipboardFailedText));
        return;
    }

    // 자리가 없으면 쓸 수 있는 축이 없는 것이다. 초안이 그 까닭으로 거절한다.
    const SharedPtr<AnimationBlendGrid> grid = args_.grid;
    if (const auto pasted = args_.edits->PasteSample(text.View(), at ? Vec2(*at) : Vec2())) {
        // 화면이 새 표본을 읽은 뒤에 고른다.
        grid->View().Refresh();
        grid->View().Select(pasted.Value());
    }
}

} // namespace rocks::editor
