#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <UiCore/Element.h>

namespace rocks::editor {

// 대화 목록의 한 행이다. 블록 하나를 가운데의 글 폭에 놓고 위아래 간격을 준다. 목록이 행을 다른
// 블록에 다시 쓰므로 블록은 갈아 끼운다.
class AssistantTranscriptRow final : public ui::Element {
    ROCKS_UI_ELEMENT(AssistantTranscriptRow, Element)

public:
    explicit AssistantTranscriptRow(Allocator& allocator) noexcept : Element(allocator) {
    }

    // content를 보인다. 접힌 것이면 before 없이 after만 남는다. nullptr이면 빈 행이다.
    // outdent만큼 왼쪽에서 시작한다(AssistantBlock::Outdent).
    Result<void> Show(const SharedPtr<ui::Element>& content, float before, float after,
                      float outdent = 0) noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Vec2 MeasureForWidth(float width) noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    bool HasContent() const noexcept;
    float Before() const noexcept;
    static float ContentWidth(float width) noexcept;

    SharedPtr<ui::Element> content_;
    float outdent_ = 0;
    float before_ = 0;
    float after_ = 0;
};

} // namespace rocks::editor
