#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PlantGraphOutputMenu.h"

#include "../Session/PlantNodeOutputs.h"
#include "PlantGraphWindow.h"

#include <Core/Delegate.h>
#include <Localization/Text.h>
#include <UiFramework/Menus/MenuBuilder.h>

namespace rocks::plant {

Result<void> FillPlantGraphOutputMenu(Allocator& allocator,
                                      const SharedPtr<PlantGraphWindow>& window,
                                      ui::MenuBuilder& menu) noexcept {
    if (!window) {
        return Result<void>::Success();
    }

    PlantNodeOutputs outputs(allocator);
    if (auto listed = window->ListOutputs(outputs); !listed) {
        return listed;
    }

    if (outputs.items.Size() < 2) {
        return Result<void>::Success();
    }

    // 고르면 메뉴가 닫히므로 열 때의 것으로 표시한다.
    const Name shownPin = outputs.Choose(window->ViewedOutput());
    // 메뉴는 창보다 오래 열려 있을 수 있다.
    const WeakPtr<PlantGraphWindow> weak(window);
    for (const PlantNodeOutputs::Output& output : outputs.items) {
        menu.AddEntry(
            Text::FromValue(output.name.View()),
            {.execute = Delegate<void()>::CreateLambda([weak, pin = output.pin]() noexcept {
                 if (const SharedPtr<PlantGraphWindow> shown = weak.Lock()) {
                     shown->ShowOutput(pin);
                 }
             }),
             .isChecked = Delegate<bool()>::CreateLambda(
                 [isShown = output.pin == shownPin]() noexcept { return isShown; }),
             .check = ui::MenuCheckKind::Radio});
    }

    return Result<void>::Success();
}

} // namespace rocks::plant

#endif // ROCKS_WITH_EDITOR_DATA
