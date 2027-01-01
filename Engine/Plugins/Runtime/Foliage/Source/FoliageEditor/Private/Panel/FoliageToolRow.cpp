#include "FoliageToolRow.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Mode/FoliageEditorMode.h"
#include "FoliagePanelLink.h"
#include "FoliagePanelText.h"

#include <Core/Delegate.h>
#include <Core/Move.h>
#include <ToolElements/ToolBars/ToolBar.h>
#include <ToolElements/ToolBars/ToolBarBuilder.h>
#include <UiFramework/Layout/WrapStack.h>
#include <UiFramework/Menus/MenuAction.h>

namespace rocks {

namespace {

// 막대 사이의 틈이다.
constexpr Vec2 ToolBarGap{8.0f, 0.0f};

// 막대 하나를 채운다.
class ToolBarFill {
public:
    ToolBarFill(Allocator& allocator, const SharedPtr<ui::TextShaper>& shaper,
                const SharedPtr<FoliagePanelLink>& link) noexcept
        : builder_(allocator, shaper, {}, ui::ToolBarKind::Normal), link_(link) {
    }

    ToolBarFill& Add(FoliageToolKind tool) noexcept {
        Add(LookOf(tool),
            {.execute = Delegate<void()>::CreateLambda([link = link_, tool]() noexcept {
                 if (link->mode != nullptr) {
                     link->mode->SetTool(tool);
                 }
             }),
             .canExecute = Delegate<bool()>::CreateLambda([link = link_, tool]() noexcept {
                 return link->mode != nullptr && link->mode->CanUse(tool);
             }),
             .isChecked = Delegate<bool()>::CreateLambda([link = link_, tool]() noexcept {
                 return link->mode != nullptr && link->mode->Session().Tool() == tool;
             }),
             .check = ui::MenuCheckKind::Radio});
        return *this;
    }

    ToolBarFill& Add(FoliageToolCommand command) noexcept {
        Add(LookOf(command),
            {.execute = Delegate<void()>::CreateLambda([link = link_, command]() noexcept {
                 if (link->mode != nullptr) {
                     link->mode->Run(command);
                 }
             }),
             .canExecute = Delegate<bool()>::CreateLambda([link = link_, command]() noexcept {
                 return link->mode != nullptr && link->mode->CanRun(command);
             })});
        return *this;
    }

    Result<void> AddTo(ui::WrapStack& row) noexcept {
        auto bar = builder_.MakeToolBar();
        return bar ? row.TryAddSlot(bar.Value(), {.shrinksToLine = true})
                   : Result<void>::Failure(bar.Error());
    }

private:
    void Add(const FoliageToolLook& look, ui::MenuAction&& action) noexcept {
        builder_.AddButton(look.name, look.icon, Move(action), look.toolTip);
    }

    ui::ToolBarBuilder builder_;
    SharedPtr<FoliagePanelLink> link_;
};

} // namespace

Result<SharedPtr<ui::WrapStack>>
MakeFoliageToolRow(Allocator& allocator, const SharedPtr<ui::TextShaper>& shaper,
                   const SharedPtr<FoliagePanelLink>& link) noexcept {
    using Made = Result<SharedPtr<ui::WrapStack>>;
    auto row = SharedPtr<ui::WrapStack>::TryMake(allocator, allocator);
    if (!row) {
        return row;
    }

    row.Value()->SetUseAllottedSize(true);
    auto built = row.Value()->SetSpacing(ToolBarGap);
    if (built) {
        built = ToolBarFill(allocator, shaper, link)
                    .Add(FoliageToolKind::Select)
                    .Add(FoliageToolCommand::SelectAll)
                    .Add(FoliageToolCommand::Deselect)
                    .Add(FoliageToolCommand::SelectInvalid)
                    .Add(FoliageToolKind::Lasso)
                    .AddTo(*row.Value());
    }

    if (built) {
        built = ToolBarFill(allocator, shaper, link)
                    .Add(FoliageToolKind::Paint)
                    .Add(FoliageToolKind::Reapply)
                    .Add(FoliageToolKind::Single)
                    .Add(FoliageToolKind::Fill)
                    .Add(FoliageToolKind::Erase)
                    .AddTo(*row.Value());
    }

    if (built) {
        built = ToolBarFill(allocator, shaper, link)
                    .Add(FoliageToolCommand::RemoveSelected)
                    .AddTo(*row.Value());
    }

    return built ? Move(row) : Made::Failure(built.Error());
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
