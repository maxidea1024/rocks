#include <Core/Diagnostics/Log.h>
#include <Localization/TextContext.h>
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
      style_(style ? *style
                   : (kind == ToolBarKind::Normal ? DefaultToolBarStyle()
                                                  : DefaultSlimToolBarStyle())),
      blocks_(allocator), noIndent_(allocator) {
    if (!shaper_) {
        status_ = Result<void>::Failure(ErrorCode::InvalidArgument);
    }
}

SharedPtr<ToolBarBlock> ToolBarBuilder::NewBlock(ToolBarBlockKind kind, StringView label,
                                                 VectorImageKey icon, StringView toolTip) noexcept {
    if (!status_) {
        return {};
    }

    auto block = SharedPtr<ToolBarBlock>::TryMake(allocator_, allocator_);
    if (!block) {
        status_ = Result<void>::Failure(block.Error());
        return {};
    }

    block.Value()->kind = kind;
    block.Value()->icon = icon;
    status_ = block.Value()->label.TryAssign(label);
    if (status_) {
        status_ = block.Value()->toolTip.TryAssign(toolTip);
    }

    return status_ ? block.Value() : SharedPtr<ToolBarBlock>{};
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

            if (!status_) {
                return;
            }
        }
    }

    status_ = blocks_.TryPushBack(Move(block));
    if (status_) {
        status_ = noIndent_.TryPushBack(noIndent);
    }
}

void ToolBarBuilder::AddCommand(Guid id, MenuCheckKind check, VectorImageKey icon,
                                StringView labelOverride) noexcept {
    if (!status_) {
        return;
    }

    const CommandInfo* info = commands_ ? commands_->Definitions().Find(id) : nullptr;
    if (!info) {
        Log::Warning(LogToolBarBuilder, "Toolbar command {High}:{Low} is not defined", id.high,
                     id.low);
        status_ = Result<void>::Failure(ErrorCode::NotFound);
        return;
    }

    const bool checkable = check != MenuCheckKind::None || commands_->IsCheckable(id);
    auto block = NewBlock(checkable ? ToolBarBlockKind::Toggle : ToolBarBlockKind::Button,
                          labelOverride.IsEmpty() ? info->label.View() : labelOverride, icon,
                          info->description.View());
    if (!block) {
        return;
    }

    CommandDelegates delegates = MakeCommandAction(*commands_, id);
    block->command = id;
    block->check = checkable && check == MenuCheckKind::None ? MenuCheckKind::Check : check;
    block->execute = Move(delegates.execute);
    block->canExecute = Move(delegates.canExecute);
    block->isChecked = Move(delegates.isChecked);
    block->isVisible = Move(delegates.isVisible);
    Push(Move(block));
}

void ToolBarBuilder::AddButton(StringView label, VectorImageKey icon, MenuAction action,
                               StringView toolTip) noexcept {
    if (!status_) {
        return;
    }

    if (label.IsEmpty() && icon == VectorImageKey{}) {
        Log::Warning(LogToolBarBuilder,
                     "Toolbar button skipped: it has neither a label nor an icon");
        return;
    }

    if (!action.execute.IsBound()) {
        Log::Warning(LogToolBarBuilder, "Toolbar button '{Label}' skipped: no execute action",
                     label);
        return;
    }

    // 툴바 블록 문구는 아직 String이다(Docs/Design/Localization 9.2b절 LZ2b3 — LZ2c에서 블록이
    // Text를 쥔다). 그때까지 action의 툴팁 문구는 원문 문맥으로 풀어 복사한다.
    String actionToolTip(allocator_);
    if (toolTip.IsEmpty() && !action.toolTip.IsEmpty()) {
        auto resolved = ResolveText(action.toolTip, TextContextSnapshot::Source());
        if (!resolved) {
            Log::Error(LogToolBarBuilder,
                       "Toolbar button '{Label}' tool tip could not be resolved: {Error}", label,
                       ErrorCodeName(resolved.Error()));
            status_ = Result<void>::Failure(resolved.Error());
            return;
        }

        actionToolTip = Move(resolved.Value().value);
    }

    const bool toggle = action.check != MenuCheckKind::None;
    auto block = NewBlock(toggle ? ToolBarBlockKind::Toggle : ToolBarBlockKind::Button, label, icon,
                          toolTip.IsEmpty() ? actionToolTip.View() : toolTip);
    if (!block) {
        return;
    }

    block->check = action.check;
    block->execute = Move(action.execute);
    block->canExecute = Move(action.canExecute);
    block->isChecked = Move(action.isChecked);
    Push(Move(block));
}

void ToolBarBuilder::AddToggle(StringView label, VectorImageKey icon, Delegate<bool()> isChecked,
                               Delegate<void(bool)> onChanged, StringView toolTip) noexcept {
    if (!status_) {
        return;
    }

    if (label.IsEmpty() && icon == VectorImageKey{}) {
        Log::Warning(LogToolBarBuilder,
                     "Toolbar toggle skipped: it has neither a label nor an icon");
        return;
    }

    auto block = NewBlock(ToolBarBlockKind::Toggle, label, icon, toolTip);
    if (!block) {
        return;
    }

    block->check = MenuCheckKind::Check;
    block->isChecked = Move(isChecked);
    block->onToggled = Move(onChanged);
    Push(Move(block));
}

void ToolBarBuilder::AddComboButton(StringView label, VectorImageKey icon, MenuFill fill,
                                    StringView toolTip) noexcept {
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
    Push(Move(block));
}

void ToolBarBuilder::AddWidget(StringView label, ToolBarWidgetFactory factory,
                               bool noIndent) noexcept {
    if (!status_) {
        return;
    }

    if (!factory.IsBound()) {
        Log::Warning(LogToolBarBuilder, "Toolbar widget '{Label}' skipped: no factory", label);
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
                                             .noIndent = &noIndent_});
    if (!made) {
        return Result<SharedPtr<ToolBar>>::Failure(made.Error());
    }

    noIndent_.Clear();
    return toolbar;
}

} // namespace rocks::ui
