#pragma once

#include "../DragDrop/DragCandidateLink.h"

#include <UiCore/Element.h>

namespace rocks::ui {

class ListView;
class ScrollBar;
class Frame;

} // namespace rocks::ui

namespace rocks::ui::gallery {

// 가상 목록과 세로 스크롤바를 연결한다. content는 목록 또는 목록을 감싼 가로 스크롤 뷰다(목록이
// 막대를 갖게 하는 엔진 경로는 LS1 — Docs/Design/UiToolkit 9장). OS 파일 끌기 후보이기도 하다
// (붙은 창의 Application에 스스로 등록한다 — 36.3절).
class BrowserScrollPanel final : public Element {
    ROCKS_UI_ELEMENT(BrowserScrollPanel, Element)

public:
    explicit BrowserScrollPanel(Allocator& allocator) noexcept;
    ~BrowserScrollPanel() noexcept override;
    Result<void> Initialize(const SharedPtr<Element>& content, ListView& list) noexcept;
    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;
    ScrollBar* Bar() const noexcept;
    void SetOsFileDragOver(bool over) noexcept;
    void SetOsFileDragState(bool candidate, bool over) noexcept;
    bool IsOsFileDragCandidate() const noexcept;
    bool IsOsFileDragOver() const noexcept;
    bool CanAcceptDragCandidate(const DragOperation& operation) const noexcept override;
    void OnDragCandidateChanged(bool candidate) noexcept override;

protected:
    void OnUiHostServicesChanged() noexcept override;

private:
    Allocator& allocator_;
    DragCandidateLink candidateLink_;
    SharedPtr<Element> content_;
    SharedPtr<ScrollBar> bar_;
    SharedPtr<Frame> dropHighlight_;
    bool fileCandidate_ = false;
    bool fileOver_ = false;
    ListView* list_ = nullptr;
};

} // namespace rocks::ui::gallery
