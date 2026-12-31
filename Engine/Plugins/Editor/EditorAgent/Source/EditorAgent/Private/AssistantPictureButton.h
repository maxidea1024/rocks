#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <UiFramework/Popups/MenuAnchor.h>

namespace rocks::ui {

class UiRenderer;

} // namespace rocks::ui

namespace rocks::editor {

// 작게 보이는 그림이다. 누르면 그 자리 위에 크게 보이고(창 밖으로 나가지 않는다), 다시 누르거나
// 바깥을 누르거나 Escape면 닫힌다. 큰 텍스처는 열려 있는 동안만 있다. renderer는 이 요소보다 오래
// 산다.
class AssistantPictureButton final : public ui::MenuAnchor {
    ROCKS_UI_ELEMENT(AssistantPictureButton, MenuAnchor)

public:
    AssistantPictureButton(Allocator& allocator, ui::UiRenderer& renderer) noexcept;
    ~AssistantPictureButton() noexcept override;

    // file은 그림 파일의 내용이고 복사해 둔다. 크기는 논리 픽셀이다. 읽지 못하면 실패다.
    Result<void> Build(Span<const uint8> file, Vec2 maxSize) noexcept;

    // 작은 그림의 크기다. 배치하기 전에도 안다.
    Vec2 PictureSize() const noexcept {
        return size_;
    }

private:
    Result<SharedPtr<ui::Element>> MakeLarge() noexcept;
    Vec2 LargestSize() const noexcept;

    Allocator& allocator_;
    ui::UiRenderer& renderer_;
    Array<uint8> file_;
    Vec2 size_{};
};

} // namespace rocks::editor
