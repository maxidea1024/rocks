#include <ToolElements/Docking/DockTabSpawners.h>

#include <Core/Move.h>
#include <Localization/Loc.h>
#include <UiCore/Styles/FontStyle.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::ui {

Result<SharedPtr<TextLabel>> MakeDockTabLabel(Allocator& allocator,
                                              const SharedPtr<TextShaper>& shaper,
                                              const Text& title) noexcept {
    const FontStyle font{};
    auto label = MakeStyledLabel(allocator, shaper, title, font);
    if (!label) {
        return label;
    }

    auto shortened = EnableEllipsis(*label.Value(), allocator, shaper, font.size);
    return shortened ? Move(label) : Result<SharedPtr<TextLabel>>::Failure(shortened.Error());
}

Result<DockTabSpawner> MakeDockTabSpawner(Allocator& allocator, SharedPtr<TextShaper> shaper,
                                          TextLiteral title, SharedPtr<Element> content,
                                          ModuleLease lease) noexcept {
    return DockTabSpawner::TryCreateLambda(
        allocator,
        [shaper = Move(shaper), title, content = Move(content),
         lease = Move(lease)](Allocator& tabAllocator) noexcept -> Result<DockTabViews> {
            auto header = MakeDockTabLabel(tabAllocator, shaper, Text(title));
            if (!header) {
                return Result<DockTabViews>::Failure(header.Error());
            }

            return Result<DockTabViews>::Success(
                {.header = SharedPtr<Element>(header.Value()), .content = content});
        });
}

} // namespace rocks::ui
