#pragma once

#include "DragDropStatus.h"

#include <UiFramework/Text/TextShaper.h>

// 순서 바꾸기 목록이다(Docs/Design/UiToolkit 29.6절): 행을 끌어 같은 목록에 놓으면 끼울 자리 선을
// 보이고 그 자리로 옮긴다. 키보드 대안은 Alt+위·아래(고른 행을 옮김)다. 누르고 문턱 전에 놓으면 그
// 행을 고른다. 다른 갤러리 연산(칩)은 거부한다.
namespace rocks::ui::gallery {

// 행 높이·목록 폭이다.
inline constexpr float ReorderRowHeight = 22;
inline constexpr float ReorderListWidth = 170;

class ReorderList final : public Element {
    ROCKS_UI_ELEMENT(ReorderList, Element)

public:
    ReorderList(GalleryContext& context, SharedPtr<TextShaper> shaper,
                SharedPtr<DragDropStatus> status) noexcept;

    // 행 이름을 정하고 처음 순서로 기억한다(Reset이 되돌린다).
    Result<void> Initialize(Span<const StringView> names) noexcept;
    Result<void> Reset() noexcept;
    usize RowCount() const noexcept;
    StringView RowName(usize row) const noexcept;
    Optional<usize> Selected() const noexcept;
    // 끌기 중 끼울 자리(0..행 수)다.
    Optional<usize> InsertionIndex() const noexcept;
    // 행 from을 자리 to(0..행 수 — 옮기기 전 기준) 앞으로 옮기고 고른다.
    Result<void> MoveRow(usize from, usize to) noexcept;
    void RemoveRow(usize row) noexcept;
    // 행의 창 좌표 가운데다(self-test).
    Vec2 RowCenter(usize row) const noexcept;

    Vec2 ComputeDesiredSize(float) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;
    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override;
    bool SupportsKeyboardFocus() const noexcept override;
    KeyReply OnKeyEvent(const KeyEvent& key) noexcept override;
    PointerReply OnPointerEvent(const PointerEvent& event) noexcept override;
    void OnPointerCaptureLost(PointerSource source, uint32 user, uint32 pointer) noexcept override;
    PointerReply OnDragDetected(const PointerEvent& event) noexcept override;
    void OnDragLeave(const DragEvent& event) noexcept override;
    DragOverReply OnDragOver(const DragEvent& event) noexcept override;
    bool OnDrop(const DragEvent& event) noexcept override;

private:
    // 창 좌표 지점의 로컬 y다(역변환이 없으면 비어 있다).
    Optional<float> LocalY(Vec2 position) const noexcept;
    Optional<usize> RowAt(Vec2 position) const noexcept;
    Result<void> SetNames(Span<const StringView> names) noexcept;
    Result<void> ShowNames() noexcept;
    void SetInsertion(Optional<usize> insertion) noexcept;

    GalleryContext& context_;
    SharedPtr<TextShaper> shaper_;
    SharedPtr<DragDropStatus> status_;
    Array<String> initial_;
    Array<String> names_;
    Array<SharedPtr<TextLabel>> labels_;
    Optional<usize> selected_{};
    Optional<usize> pressed_{};
    Optional<usize> insertion_{};
};

} // namespace rocks::ui::gallery
