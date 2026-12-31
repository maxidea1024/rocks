#pragma once

#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <UiCore/Rendering/UiTexture.h>
#include <UiFramework/Layout/Frame.h>

namespace rocks::ui {

class UiRenderer;

} // namespace rocks::ui

namespace rocks::editor {

// 말에 붙인 그림을 작게 보인다. 텍스처는 이 요소의 것이고 함께 사라진다. renderer는 이 요소보다
// 오래 산다.
class AssistantPicture final : public ui::Frame {
    ROCKS_UI_ELEMENT(AssistantPicture, Frame)

public:
    AssistantPicture(Allocator& allocator, ui::UiRenderer& renderer) noexcept;
    ~AssistantPicture() noexcept override;

    // file을 읽어 maxSize 안에 맞춘다. 크기는 논리 픽셀이다. 실패하면 부른 쪽이 이 요소를 버린다.
    Result<void> Build(Span<const uint8> file, Vec2 maxSize) noexcept;

    Vec2 Size() const noexcept {
        return size_;
    }

    // 폭이 모자라면 비율을 지키며 줄어든다.
    Vec2 MeasureForWidth(float width) noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

protected:
    Vec2 ComputeDesiredSize(float layoutScale) const noexcept override;

private:
    Vec2 SizeIn(float width) const noexcept;

    Allocator& allocator_;
    ui::UiRenderer& renderer_;
    ui::UiTextureId texture_ = ui::NoUiTexture;
    Vec2 size_{};
    // 마지막으로 놓인 폭에서의 높이다. 줄바꿈 글과 같은 규칙이다. 아직 놓이지 않았으면 0이다.
    float height_ = 0;
};

} // namespace rocks::editor
