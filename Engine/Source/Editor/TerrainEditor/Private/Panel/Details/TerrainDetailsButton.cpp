// Inspector 줄 하나를 채우는 글자 단추.
#include "TerrainDetailsButton.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Move.h>
#include <UiCore/Element.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks {

namespace {

// 줄이 다시 지어져도 남는 재료다.
struct DetailsButtonParts {
    SharedPtr<ui::TextShaper> shaper;
    float fontSize = 0.0f;
    Text name;
    Delegate<void()> press;
};

Result<SharedPtr<ui::Element>>
MakeDetailsButton(Allocator& allocator, const SharedPtr<DetailsButtonParts>& parts) noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    auto row = SharedPtr<ui::HorizontalStack>::TryMake(allocator, allocator);
    auto button = SharedPtr<ui::Button>::TryMake(allocator, allocator);
    auto label = ui::MakePlainLabel(allocator, parts->shaper, parts->name.Clone(), parts->fontSize);
    if (!row || !button || !label) {
        return Made::Failure(!row ? row.Error() : !button ? button.Error() : label.Error());
    }

    auto made =
        button.Value()->Construct({.content = label.Value(),
                                   .horizontalAlignment = ui::StackAlignment::Center,
                                   .verticalAlignment = ui::StackAlignment::Center,
                                   .onClicked = Delegate<void()>::CreateLambda([parts]() noexcept {
                                       // 누르는 동안 단추가 사라져도 끝까지 간다.
                                       const SharedPtr<DetailsButtonParts> kept = parts;
                                       kept->press.ExecuteIfBound();
                                   })});
    if (made) {
        made = row.Value()->TryAddSlot(button.Value(), {.alignment = ui::StackAlignment::Center});
    }

    return made ? Made::Success(row.Value()) : Made::Failure(made.Error());
}

} // namespace

Result<editor::InspectorRowFactory> MakeTerrainDetailsButton(Allocator& allocator,
                                                             const editor::InspectorRowUi& ui,
                                                             const Text& name,
                                                             Delegate<void()>&& press) noexcept {
    using Made = Result<editor::InspectorRowFactory>;
    auto parts = SharedPtr<DetailsButtonParts>::TryMake(allocator);
    if (!parts) {
        return Made::Failure(parts.Error());
    }

    parts.Value()->shaper = ui.shaper;
    parts.Value()->fontSize = ui.fontSize;
    parts.Value()->name = name.Clone();
    parts.Value()->press = Move(press);
    return Made::Success(editor::InspectorRowFactory::CreateLambda(
        [parts = parts.Value()](Allocator& rowAllocator) noexcept {
            return MakeDetailsButton(rowAllocator, parts);
        }));
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
