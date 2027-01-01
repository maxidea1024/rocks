#include <Core/Diagnostics/Log.h>
#include <ToolElements/ToolBars/ToolBarBuilder.h>
#include <UiFramework/Menus/MakeCommandAction.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogToolBarBuilder{"ToolElements.ToolBarBuilder"};

} // namespace

ToolBarBuilder::ToolBarBuilder(Allocator& allocator, SharedPtr<TextShaper> shaper,
                               SharedPtr<const CommandList> commands, ToolBarKind kind,
                               Optional<ToolBarStyle> style) noexcept
    : allocator_(allocator), shaper_(Move(shaper)), commands_(Move(commands)), kind_(kind),
      style_(Move(style)), styleName_(allocator), blocks_(allocator), noIndent_(allocator),
      styleNames_(allocator), nextStyle_(allocator) {
    if (!shaper_) {
        status_ = Result<void>::Failure(ErrorCode::InvalidArgument);
    }
}

SharedPtr<ToolBarBlock> ToolBarBuilder::NewBlock(ToolBarBlockKind kind, const Text& label,
                                                 VectorImageKey icon,
                                                 const Text& toolTip) noexcept {
    if (!status_) {
        return {};
    }

    auto block = SharedPtr<ToolBarBlock>::TryMake(allocator_);
    if (!block) {
        status_ = Result<void>::Failure(block.Error());
        return {};
    }

    // 복제는 할당하지 않는다(같은 노드를 공유한다).
    block.Value()->kind = kind;
    block.Value()->icon = icon;
    block.Value()->label = label.Clone();
    block.Value()->toolTip = toolTip.Clone();
    return block.Value();
}

void ToolBarBuilder::Push(SharedPtr<ToolBarBlock> block, bool noIndent) noexcept {
    if (!status_ || !block) {
        return;
    }

    // 묶음의 첫 블록이면 앞 블록이 있을 때 묶음 구분선을 먼저 넣는다(UE ApplySectionBeginning).
    if (sectionPending_) {
        sectionPending_ = false;
        if (sectionSeparator_ && !blocks_.IsEmpty()) {
            auto separator = NewBlock(ToolBarBlockKind::Separator, {}, {}, {});
            if (!separator) {
                return;
            }

            status_ = blocks_.TryPushBack(Move(separator));
            if (status_) {
                status_ = noIndent_.TryPushBack(false);
            }

            if (status_) {
                status_ = styleNames_.TryPushBack(String(allocator_));
            }

            if (!status_) {
                return;
            }
        }
    }

    // 구분선은 칸 스타일·겹침·글자 보이기를 받지 않는다(UE 구분선은 툴바 스타일 — 다음 블록에
    // 넘긴다).
    String styleName(allocator_);
    if (block->kind != ToolBarBlockKind::Separator) {
        styleName = Move(nextStyle_);
        nextStyle_ = String(allocator_);
        if (block->overlayIcon == VectorImageKey{} && !(nextOverlay_ == VectorImageKey{})) {
            block->overlayIcon = nextOverlay_;
            block->overlayColor = nextOverlayColor_;
        }

        block->liveOverlay = Move(nextLiveOverlay_);
        nextLiveOverlay_ = {};
        block->downArrow = nextDownArrow_;
        nextOverlay_ = VectorImageKey{};
        nextOverlayColor_ = ColorRef{ColorSource::Foreground};
        block->labelVisibility = nextLabelVisibility_;
        nextLabelVisibility_ = {};
        nextDownArrow_ = true;
    }

    status_ = blocks_.TryPushBack(Move(block));
    if (status_) {
        status_ = noIndent_.TryPushBack(noIndent);
    }

    if (status_) {
        status_ = styleNames_.TryPushBack(Move(styleName));
    }
}

void ToolBarBuilder::AddCommand(Guid id, MenuCheckKind check, VectorImageKey icon,
                                const Text& labelOverride) noexcept {
    AddCommandFrom(id, commands_.Get(), check, false, icon, labelOverride, Text());
}

void ToolBarBuilder::AddCommand(Guid id, const CommandList& commands, MenuCheckKind check,
                                VectorImageKey icon, const Text& labelOverride) noexcept {
    AddCommandFrom(id, &commands, check, false, icon, labelOverride, Text());
}

void ToolBarBuilder::AddIconCommand(Guid id, const CommandList& commands, MenuCheckKind check,
                                    VectorImageKey icon, const Text& toolTip) noexcept {
    AddCommandFrom(id, &commands, check, true, icon, Text(), toolTip);
}

void ToolBarBuilder::AddCommandFrom(Guid id, const CommandList* commands, MenuCheckKind check,
                                    bool iconOnly, VectorImageKey icon, const Text& labelOverride,
                                    const Text& toolTip) noexcept {
    if (!status_) {
        return;
    }

    const CommandInfo* info = commands != nullptr ? commands->Definitions().Find(id) : nullptr;
    if (!info) {
        Log::Warning(LogToolBarBuilder, "Toolbar command {High}:{Low} is not defined", id.high,
                     id.low);
        status_ = Result<void>::Failure(ErrorCode::NotFound);
        return;
    }

    const bool checkable = check != MenuCheckKind::None || commands->IsCheckable(id);
    const Text noLabel;
    const Text commandLabel =
        labelOverride.IsEmpty() ? commands->LabelOf(id) : labelOverride.Clone();
    auto block = NewBlock(checkable ? ToolBarBlockKind::Toggle : ToolBarBlockKind::Button,
                          iconOnly ? noLabel : commandLabel, icon,
                          toolTip.IsEmpty() ? info->description.Clone() : toolTip.Clone());
    if (!block) {
        return;
    }

    CommandDelegates delegates = MakeCommandAction(*commands, id);
    block->command = id;
    block->check = checkable && check == MenuCheckKind::None ? MenuCheckKind::Check : check;
    block->execute = Move(delegates.execute);
    block->canExecute = Move(delegates.canExecute);
    block->isChecked = Move(delegates.isChecked);
    block->isVisible = Move(delegates.isVisible);
    block->describe = Move(delegates.describe);
    // 항목이 정한 글과 아이콘만 있는 단추는 바뀌지 않는다.
    if (labelOverride.IsEmpty() && !iconOnly) {
        block->liveLabel = Move(delegates.label);
    }

    // 아이콘 칸이 있는 단추만 따라 바꾼다.
    if (!(icon == VectorImageKey{})) {
        block->liveIcon = Move(delegates.icon);
    }

    Push(Move(block));
}

void ToolBarBuilder::AddButton(const Text& label, VectorImageKey icon, MenuAction action,
                               const Text& toolTip) noexcept {
    if (!status_) {
        return;
    }

    if (label.IsEmpty() && icon == VectorImageKey{}) {
        Log::Warning(LogToolBarBuilder,
                     "Toolbar button skipped: it has neither a label nor an icon");
        DropNextBlockLook();
        return;
    }

    if (!action.execute.IsBound()) {
        Log::Warning(LogToolBarBuilder, "Toolbar button '{Label}' skipped: no execute action",
                     label.SourcePattern());
        DropNextBlockLook();
        return;
    }

    const bool toggle = action.check != MenuCheckKind::None;
    auto block = NewBlock(toggle ? ToolBarBlockKind::Toggle : ToolBarBlockKind::Button, label, icon,
                          toolTip.IsEmpty() ? action.toolTip : toolTip);
    if (!block) {
        return;
    }

    block->check = action.check;
    block->execute = Move(action.execute);
    block->canExecute = Move(action.canExecute);
    block->isChecked = Move(action.isChecked);
    block->describe = Move(action.describe);
    block->overlayIcon = action.overlayIcon;
    block->overlayColor = action.overlayColor;
    Push(Move(block));
}

void ToolBarBuilder::AddToggle(const Text& label, VectorImageKey icon, Delegate<bool()> isChecked,
                               Delegate<void(bool)> onChanged, const Text& toolTip,
                               Delegate<bool()> isVisible) noexcept {
    if (!status_) {
        return;
    }

    if (label.IsEmpty() && icon == VectorImageKey{}) {
        Log::Warning(LogToolBarBuilder,
                     "Toolbar toggle skipped: it has neither a label nor an icon");
        DropNextBlockLook();
        return;
    }

    auto block = NewBlock(ToolBarBlockKind::Toggle, label, icon, toolTip);
    if (!block) {
        return;
    }

    block->check = MenuCheckKind::Check;
    block->isChecked = Move(isChecked);
    block->onToggled = Move(onChanged);
    block->isVisible = Move(isVisible);
    Push(Move(block));
}

void ToolBarBuilder::AddComboButton(const Text& label, VectorImageKey icon, MenuFill fill,
                                    const Text& toolTip, Delegate<bool()> canExecute) noexcept {
    AddComboBlock(label, icon, Move(fill), toolTip, Move(canExecute), false);
}

void ToolBarBuilder::AddIconComboButton(const Text& menuLabel, VectorImageKey icon, MenuFill fill,
                                        const Text& toolTip, Delegate<bool()> canExecute) noexcept {
    if (status_ && menuLabel.IsEmpty()) {
        Log::Warning(LogToolBarBuilder,
                     "Toolbar icon combo '{ToolTip}' skipped: it has no name for the overflow menu",
                     toolTip.SourcePattern());
        DropNextBlockLook();
        return;
    }

    AddComboBlock({}, icon, Move(fill), toolTip, Move(canExecute), false, menuLabel);
}

void ToolBarBuilder::AddSettingsComboButton(const Text& label, MenuFill fill, const Text& toolTip,
                                            Delegate<bool()> canExecute) noexcept {
    if (status_ && (label.IsEmpty() || kind_ != ToolBarKind::Slim)) {
        Log::Warning(LogToolBarBuilder, "Toolbar settings combo '{Label}' skipped: {Reason}",
                     label.SourcePattern(),
                     label.IsEmpty() ? StringView("it has no label")
                                     : StringView("only slim toolbars have its style"));
        DropNextBlockLook();
        return;
    }

    AddComboBlock(label, {}, Move(fill), toolTip, Move(canExecute), true);
}

void ToolBarBuilder::AddComboBlock(const Text& label, VectorImageKey icon, MenuFill fill,
                                   const Text& toolTip, Delegate<bool()> canExecute, bool settings,
                                   const Text& menuLabel) noexcept {
    if (!status_) {
        return;
    }

    auto block = NewBlock(ToolBarBlockKind::ComboButton, label, icon, toolTip);
    if (!block) {
        return;
    }

    auto shared = SharedPtr<MenuFill>::TryMake(allocator_, Move(fill));
    if (!shared) {
        status_ = Result<void>::Failure(shared.Error());
        return;
    }

    block->fill = shared.Value();
    block->settings = settings;
    block->menuLabel = menuLabel.Clone();
    block->canExecute = Move(canExecute);
    Push(Move(block));
}

void ToolBarBuilder::AddWidget(const Text& label, ToolBarWidgetFactory factory,
                               bool noIndent) noexcept {
    if (!status_) {
        return;
    }

    if (!factory.IsBound()) {
        Log::Warning(LogToolBarBuilder, "Toolbar widget '{Label}' skipped: no factory",
                     label.SourcePattern());
        DropNextBlockLook();
        return;
    }

    auto block = NewBlock(ToolBarBlockKind::Widget, label, {}, {});
    if (!block) {
        return;
    }

    auto shared = SharedPtr<ToolBarWidgetFactory>::TryMake(allocator_, Move(factory));
    if (!shared) {
        status_ = Result<void>::Failure(shared.Error());
        return;
    }

    block->widget = shared.Value();
    Push(Move(block), noIndent);
}

void ToolBarBuilder::AddSeparator() noexcept {
    if (!status_) {
        return;
    }

    // 명시한 구분선은 늘 넣는다(UE FToolBarBuilder::AddSeparator).
    Push(NewBlock(ToolBarBlockKind::Separator, {}, {}, {}));
}

void ToolBarBuilder::BeginSection(StringView, bool separator) noexcept {
    // 구분선은 묶음의 첫 블록이 들어올 때 넣는다(빈 묶음은 아무것도 남기지 않는다).
    sectionPending_ = true;
    sectionSeparator_ = separator;
}

void ToolBarBuilder::SetLabelVisibility(Optional<bool> visible) noexcept {
    labelVisibility_ = visible;
}

void ToolBarBuilder::SetStyleName(StringView name) noexcept {
    if (!status_) {
        return;
    }

    status_ = styleName_.TryAssign(name);
}

void ToolBarBuilder::SetNextBlockStyle(StringView name) noexcept {
    if (!status_) {
        return;
    }

    status_ = nextStyle_.TryAssign(name);
}

void ToolBarBuilder::SetNextBlockOverlay(VectorImageKey icon, ColorRef color) noexcept {
    nextOverlay_ = icon;
    nextOverlayColor_ = color;
}

void ToolBarBuilder::SetNextBlockLiveOverlay(Delegate<ToolBarOverlay()>&& overlay) noexcept {
    nextLiveOverlay_ = Move(overlay);
}

void ToolBarBuilder::SetNextBlockLabelVisibility(Optional<bool> visible) noexcept {
    nextLabelVisibility_ = visible;
}

void ToolBarBuilder::SetNextBlockDownArrow(bool shown) noexcept {
    nextDownArrow_ = shown;
}

void ToolBarBuilder::DropNextBlockLook() noexcept {
    nextStyle_ = String(allocator_);
    nextOverlay_ = VectorImageKey{};
    nextOverlayColor_ = ColorRef{ColorSource::Foreground};
    nextLiveOverlay_ = {};
    nextLabelVisibility_ = {};
    nextDownArrow_ = true;
}

Result<SharedPtr<ToolBar>> ToolBarBuilder::MakeToolBar() noexcept {
    if (!status_) {
        return Result<SharedPtr<ToolBar>>::Failure(status_.Error());
    }

    auto toolbar = SharedPtr<ToolBar>::TryMake(allocator_, allocator_, shaper_);
    if (!toolbar) {
        return toolbar;
    }

    auto made = toolbar.Value()->Initialize({.kind = kind_,
                                             .style = style_,
                                             .labelVisibility = labelVisibility_,
                                             .commands = commands_,
                                             .blocks = &blocks_,
                                             .noIndent = &noIndent_,
                                             .styleNames = &styleNames_,
                                             .styleName = styleName_.View()});
    if (!made) {
        return Result<SharedPtr<ToolBar>>::Failure(made.Error());
    }

    noIndent_.Clear();
    styleNames_.Clear();
    return toolbar;
}

} // namespace rocks::ui
