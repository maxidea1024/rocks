#pragma once

#include <Core/Delegate.h>
#include <Core/Text/String.h>
#include <UiCore/DragOperation.h>
#include <UiFramework/Popups/DragDecorator.h>

// 갤러리 끌기 연산의 바탕이다(Docs/Design/UiToolkit 29.6절): 이름, Ctrl 복사 전환(장식 글자
// "Move …"·"Copy …"), 놓을 곳 판정(장식 아이콘 — 받으면 확인, 거부하면 닫기), 이동으로 놓였을 때
// 원천에서 빼기. 파생(칩·행)이 형식으로 놓을 곳의 받기 여부를 가른다.
namespace rocks::ui::gallery {

class GalleryDragOperation : public DragOperation {
    ROCKS_UI_DRAG_OPERATION(GalleryDragOperation, DragOperation)

public:
    // 끝 통지다(이유와 이름 — 상태 글자).
    using EndedHandler = Delegate<void(DragEndReason, StringView)>;

    GalleryDragOperation(Allocator& allocator, SharedPtr<TextShaper> shaper) noexcept;

    Result<void> SetName(StringView name) noexcept;
    StringView Name() const noexcept;
    // 놓을 곳이 판정을 알린다(비우면 판정 없음 — 아이콘 없음).
    void SetVerdict(Optional<bool> accepted) noexcept;
    Optional<bool> Verdict() const noexcept;
    // 사건의 수정키(Ctrl)로 복사인지 정한다.
    void Observe(const DragEvent& event) noexcept;
    bool IsCopy() const noexcept;
    // 이동으로 놓였다 — 원천에서 뺀다(기본은 아무것도 하지 않는다).
    virtual void RemoveFromSource() noexcept;
    void SetOnEnded(EndedHandler&& handler) noexcept;
    // 장식이다(만들기 전이면 null).
    DragDecorator* Decorator() const noexcept;

    void OnDragged(const DragEvent& event) noexcept override;
    void OnDropped(DragEndReason reason, const DragEvent* event) noexcept override;
    Result<SharedPtr<Element>> MakeDecorator(Allocator& allocator) noexcept override;

private:
    void UpdateDecorator() noexcept;

    SharedPtr<TextShaper> shaper_;
    String name_;
    String caption_;
    Optional<bool> verdict_{};
    bool copy_ = false;
    SharedPtr<DragDecorator> decorator_;
    EndedHandler ended_;
};

} // namespace rocks::ui::gallery
