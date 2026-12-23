#include <ToolElements/Docking/DockTabSpawners.h>

#include <Core/Move.h>
#include <Localization/Loc.h>
#include <UiCore/Styles/FontStyle.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::ui {

Result<DockTabSpawner> MakeDockTabSpawner(Allocator& allocator, SharedPtr<TextShaper> shaper,
                                          TextLiteral title, SharedPtr<Element> content,
                                          ModuleLease lease) noexcept {
    return DockTabSpawner::TryCreateLambda(
        allocator,
        [shaper = Move(shaper), title, content = Move(content),
         lease = Move(lease)](Allocator& tabAllocator) noexcept -> Result<DockTabViews> {
            auto header = MakeStyledLabel(tabAllocator, shaper, Text(title), FontStyle{});
            if (!header) {
                return Result<DockTabViews>::Failure(header.Error());
            }

            return Result<DockTabViews>::Success(
                {.header = SharedPtr<Element>(header.Value()), .content = content});
        });
}

} // namespace rocks::ui
