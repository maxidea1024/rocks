#include "GalleryMenu.h"

#include <UiFramework/Application/Application.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiWindowHost/Text/FontTextShaper.h>

namespace rocks::ui::gallery {

ElementChild GalleryIcon(VectorImageKey key, float size, ThemeSlot tint) noexcept {
    const Vec2 extent{size, size};
    return Make<Frame>({.brush = Brush::Vector(key, extent, DefaultThemeColors().Get(tint)),
                        .desiredSize = extent});
}

Result<SharedRef<MenuAnchor>> GalleryMenu(GalleryContext& context, ElementChild content,
                                          StringView accessibleName, MenuFill&& fill) noexcept {
    auto anchor = Build<MenuAnchor>({.content = Move(content)});
    if (!anchor) {
        return anchor;
    }

    auto ready = anchor.Value()->SetThemeStyle(SimpleButtonStyleName, SimpleButtonStyle);
    if (ready) {
        ready = anchor.Value()->SetAccessibility(Text::FromValue(accessibleName), {},
                                                 AccessibleBehavior::Custom,
                                                 AccessibleBehavior::Auto, false);
    }

    if (!ready) {
        return Result<SharedRef<MenuAnchor>>::Failure(ready.Error());
    }

    // 메뉴 레이블 셰이퍼는 anchor마다 하나다(열 때마다 만들지 않는다).
    auto made =
        SharedPtr<FontTextShaper>::TryMake(context.allocator, context.allocator, context.text);
    if (!made) {
        return Result<SharedRef<MenuAnchor>>::Failure(made.Error());
    }

    const SharedPtr<TextShaper> menuShaper = made.Value();
    auto factory = MenuAnchor::MenuFactory::TryCreateLambda(
        context.allocator,
        [&context, owner = &anchor.Value().Get(), shaper = menuShaper,
         fill = Move(fill)]() mutable noexcept -> Result<SharedPtr<Element>> {
            auto* app = Application::Find(*owner);
            if (!app) {
                return Result<SharedPtr<Element>>::Failure(ErrorCode::NotReady);
            }

            auto menuContext = SharedPtr<MenuContext>::TryMake(
                context.allocator, context.allocator, *app,
                MenuLabelFactory::CreateLambda(
                    [&context, shaper](const Text& label, const FontStyle& font) noexcept {
                        return MakeStyledLabel(context.allocator, shaper, label, font);
                    }));
            if (!menuContext) {
                return Result<SharedPtr<Element>>::Failure(menuContext.Error());
            }

            menuContext.Value()->SetRoot(owner);
            MenuBuilder builder(menuContext.Value(), owner);
            auto filled = fill.Execute(builder);
            if (!filled) {
                return Result<SharedPtr<Element>>::Failure(filled.Error());
            }

            auto panel = builder.MakePanel();
            return panel ? Result<SharedPtr<Element>>::Success(panel.Value())
                         : Result<SharedPtr<Element>>::Failure(panel.Error());
        });
    if (!factory) {
        return Result<SharedRef<MenuAnchor>>::Failure(factory.Error());
    }

    anchor.Value()->SetMenuFactory(Move(factory.Value()));
    return anchor;
}

} // namespace rocks::ui::gallery
