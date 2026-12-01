#pragma once

#include "../GalleryParts.h"

// 끌어 놓기 탭의 상태 글자다(Docs/Design/UiToolkit 29.6절 — 마지막 결과: 누름·놓음·받지 않음·취소와
// 복사·이동). 견본 요소들이 함께 쓰고, self-test가 Text로 결과를 읽는다.
namespace rocks::ui::gallery {

class DragDropStatus {
public:
    explicit DragDropStatus(GalleryContext& context) noexcept;

    Result<void> Initialize() noexcept;
    // 글자를 바꾼다. shaping이 실패하면 경고 로그를 남기고 앞 글자를 둔다.
    void Report(StringView text) noexcept;
    StringView Text() const noexcept;
    const SharedPtr<TextLabel>& Label() const noexcept;
    // 글자를 만들 때 쓰는 allocator다.
    Allocator& Memory() const noexcept;

private:
    GalleryContext& context_;
    String text_;
    SharedPtr<TextLabel> label_;
};

} // namespace rocks::ui::gallery
