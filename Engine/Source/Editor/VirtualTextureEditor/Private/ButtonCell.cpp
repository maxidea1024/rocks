// 버튼 행의 값 칸(Docs/Design/VirtualTexture 9.1.1절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "ButtonCell.h"

#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <UiCore/Element.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

using ButtonElementResult = Result<SharedPtr<ui::Element>>;

ButtonElementResult MakeButtonElement(Allocator& allocator, const SharedPtr<ui::TextShaper>& shaper,
                                      float fontSize, const SharedPtr<ButtonCell>& cell) noexcept {
    auto stack = SharedPtr<ui::HorizontalStack>::TryMake(allocator, allocator);
    auto button = SharedPtr<ui::Button>::TryMake(allocator, allocator);
    auto label = ui::MakePlainLabel(allocator, shaper, cell->name.Execute(), fontSize);
    if (!stack || !button || !label) {
        return ButtonElementResult::Failure(!stack    ? stack.Error()
                                            : !button ? button.Error()
                                                      : label.Error());
    }

    auto made =
        button.Value()->Construct({.content = label.Value(),
                                   .horizontalAlignment = ui::StackAlignment::Center,
                                   .verticalAlignment = ui::StackAlignment::Center,
                                   .onClicked = Delegate<void()>::CreateLambda([cell]() noexcept {
                                       // 누르는 동안 버튼이 사라져도 남는다.
                                       const auto kept = cell;
                                       kept->press.Execute();
                                   })});
    if (made) {
        made = button.Value()->BindEnabled(
            Delegate<bool()>::CreateLambda([cell]() noexcept { return cell->canPress.Execute(); }));
    }

    if (made) {
        made = stack.Value()->TryAddSlot(button.Value(), {.alignment = ui::StackAlignment::Center});
    }

    if (made && cell->addExtras.IsBound()) {
        made = cell->addExtras.Execute(allocator, *stack.Value());
    }

    return made ? ButtonElementResult::Success(stack.Value())
                : ButtonElementResult::Failure(made.Error());
}

} // namespace

Result<InspectorRowFactory> MakeButtonCell(Allocator& allocator, const InspectorRowUi& rowUi,
                                           ButtonCell&& cell) noexcept {
    auto shared = SharedPtr<ButtonCell>::TryMake(allocator, Move(cell));
    if (!shared) {
        return Result<InspectorRowFactory>::Failure(shared.Error());
    }

    return InspectorRowFactory::TryCreateLambda(
        allocator,
        [shaper = rowUi.shaper, fontSize = rowUi.fontSize,
         held = shared.Value()](Allocator& elements) noexcept -> ButtonElementResult {
            return MakeButtonElement(elements, shaper, fontSize, held);
        });
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
