#pragma once

#include "UeParityTypes.h"

#include <Core/Containers/Array.h>
#include <UiCore/Element.h>

namespace rocks::ui::ue_parity {

// 기록 줄을 모은다(47.3절 어휘). 켜져 있을 때만 적는다(창 준비 중 사건은 버린다).
class ParityRecorder {
public:
    explicit ParityRecorder(Allocator& allocator) noexcept;

    void Begin() noexcept;
    void End() noexcept;
    void SetStep(uint16 step) noexcept;
    void Add(uint16 node, ParityEvent event, ParityPhase phase, ParityResult result) noexcept;

    // 기록 줄을 더하다 메모리가 모자랐으면 true다(시험이 실패로 본다).
    bool Overflowed() const noexcept {
        return overflowed_;
    }

    Span<const RecordLine> Lines() const noexcept {
        return lines_.View();
    }

private:
    Array<RecordLine> lines_;
    uint16 step_ = NoIndex;
    bool active_ = false;
    bool overflowed_ = false;
};

// 장면 마디 Probe다(UE 덤프의 SParityProbe와 같은 동작 — 47.3절). 원하는 크기는 지정 크기와 자식
// 원하는 크기의 성분별 큰 값이고, 자식 하나를 자기 영역 전체에 놓는다. 받은 입력을 기록하고 장면이
// 정한 사건만 처리한다.
class ParityProbe final : public Element {
    ROCKS_UI_ELEMENT(ParityProbe, Element)

public:
    ParityProbe(Allocator& allocator, const NodeDesc& desc, uint16 index,
                ParityRecorder& recorder) noexcept;

    Vec2 ComputeDesiredSize(float layoutScale) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;
    bool SupportsKeyboardFocus() const noexcept override;
    PointerReply OnPreviewPointerDown(const PointerEvent& event) noexcept override;
    PointerReply OnPointerEvent(const PointerEvent& event) noexcept override;
    void OnMouseEnter(uint32 user) noexcept override;
    void OnMouseLeave(uint32 user) noexcept override;
    void OnFocusReceived(uint32 user) noexcept override;
    void OnFocusLost(uint32 user) noexcept override;
    bool OnPreviewKeyDown(uint32 user, const input::InputEvent& event) noexcept override;
    KeyReply OnKeyEvent(const KeyEvent& key) noexcept override;
    NavigationBoundary OnNavigation(uint32 user, FocusDirection direction) noexcept override;

private:
    PointerReply Respond(ParityEvent event, uint32 handled, ParityPhase phase) noexcept;

    const NodeDesc& desc_;
    uint16 index_;
    ParityRecorder& recorder_;
};

} // namespace rocks::ui::ue_parity
