#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Span.h>
#include <Core/Move.h>
#include <EditorFramework/Shell/AssetDetailsExtension.h>
#include <EditorFramework/Shell/AssetDetailsLayout.h>
#include <UiFramework/Layout/Overlay.h>

// 글꼴 창 시험의 세부 공장이다. 빈 요소를 주고, 받은 배치와 놓인 수를 적는다.
#if ROCKS_WITH_EDITOR_DATA

namespace rocks::font_test {

struct PlainDetails {
    editor::AssetDetailsExtension Extension(Allocator& allocator) noexcept {
        PlainDetails* self = this;
        Allocator* memory = &allocator;
        return {.make = editor::AssetDetailsFactory::CreateLambda(
                    [self, memory](const editor::AssetDetailsArgs& args) noexcept {
                        using Made = Result<editor::AssetDetailsContent>;
                        auto element = SharedPtr<ui::Overlay>::TryMake(*memory, *memory);
                        if (!element) {
                            return Made::Failure(element.Error());
                        }

                        self->layouts = args.instanceLayouts;
                        editor::AssetDetailsContent content;
                        content.element = SharedPtr<ui::Element>(element.Value());
                        content.release =
                            Delegate<void()>::CreateLambda([self]() noexcept { ++self->released; });
                        return Made::Success(Move(content));
                    }),
                .lease = {}};
    }

    // 보기처럼 빌려 두고 창을 다 지은 뒤에 읽는다.
    Span<const editor::InspectorInstanceLayout> layouts{};
    int released = 0;
};

} // namespace rocks::font_test

#endif // ROCKS_WITH_EDITOR_DATA
