#pragma once

#include <EditorFramework/Shell/AssetDetailsExtension.h>
#include <EditorFramework/Shell/AssetEditorExtension.h>

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <UiFramework/Layout/Overlay.h>

// 메시 편집기 창을 Inspector 없이 짓는 시험이 함께 쓰는 재료다.
namespace mesh_editor_window_test {

using namespace rocks;

// 세부 내용 대신 빈 요소를 주는 세부 공장이다.
inline editor::AssetDetailsExtension EmptyDetails(Allocator& allocator) noexcept {
    Allocator* memory = &allocator;
    return {.make = editor::AssetDetailsFactory::CreateLambda(
                [memory](const editor::AssetDetailsArgs& args) noexcept {
                    (void)args;
                    auto element = SharedPtr<ui::Overlay>::TryMake(*memory, *memory);
                    if (!element) {
                        return Result<editor::AssetDetailsContent>::Failure(element.Error());
                    }

                    editor::AssetDetailsContent content;
                    content.element = SharedPtr<ui::Element>(element.Value());
                    return Result<editor::AssetDetailsContent>::Success(Move(content));
                }),
            .lease = {}};
}

} // namespace mesh_editor_window_test
