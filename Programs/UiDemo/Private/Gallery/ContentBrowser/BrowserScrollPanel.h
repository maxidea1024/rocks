#pragma once

#include "../DragDrop/DragCandidateLink.h"

#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Text/String.h>
#include <UiCore/Element.h>
#include <UiCore/Styles/DropTargetStyle.h>

namespace rocks::ui {

class ListView;
class ScrollBar;

} // namespace rocks::ui

namespace rocks::ui::gallery {

// 자산 보기 칸이다. content는 목록 또는 목록을 감싼 가로 스크롤 뷰다. 목록이면 목록 막대(38장)를
// 쓰고, 가로 스크롤 뷰면 그 밖 오른쪽에 바깥 막대를 달아 목록에 넘긴다(UE ExternalScrollbar —
// 38.3절). OS 파일 끌기 대상이기도 하다
// (붙은 창의 Application에 후보로 스스로 등록하고, 외부 끌기의 OnDragOver·OnDrop을 받는다 —
// 36.10절 DT3). 폴더 행이 받지 않은 자리(빈 곳·자산 카드·타일 여백)는 지금 폴더로 놓는다.
class BrowserScrollPanel final : public Element {
    ROCKS_UI_ELEMENT(BrowserScrollPanel, Element)

public:
    explicit BrowserScrollPanel(Allocator& allocator) noexcept;
    ~BrowserScrollPanel() noexcept override;
    Result<void> Initialize(const SharedPtr<Element>& content, ListView& list) noexcept;
    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;
    // 지금 막대다(목록 막대 또는 바깥 막대 — 배치 전이면 nullptr).
    ScrollBar* Bar() const noexcept;
    // 지금 폴더에 놓을 수 있는가(가상 루트면 거짓)·놓기(경로 — 처리했으면 참)다.
    using CanDropFiles = Delegate<bool()>;
    using DropFilesHandler = Delegate<bool(Span<const String>)>;
    void SetFileDrop(CanDropFiles&& canDrop, DropFilesHandler&& drop) noexcept;
    // 자식 폴더 행이 놓을 곳이면 판 강조를 끈다(36.2.2 — 활성 강조는 실제 대상 하나).
    void SetDropHintSuppressed(bool suppressed) noexcept;
    // 지금 그리는 드롭 표시다(억제 반영 — 시험용).
    DropHintState DropHint() const noexcept;
    // 폴더 강조를 지운다(판 위·나감·놓음 — 남은 강조가 세션 끝·행 재사용 뒤에 남지 않게).
    using ClearDropFolder = Delegate<void()>;
    void SetClearDropFolder(ClearDropFolder&& clear) noexcept;
    bool CanAcceptDragCandidate(const DragOperation& operation) const noexcept override;
    void OnDropHintChanged(DropHintState state) noexcept override;
    DragOverReply OnDragOver(const DragEvent& event) noexcept override;
    void OnDragLeave(const DragEvent& event) noexcept override;
    bool OnDrop(const DragEvent& event) noexcept override;
    // 목록 위에 드롭 표시를 그린다(PaintDropHint — 36.10절).
    Result<void> OnPaintOverlay(PaintList& list, int32 layer) const noexcept override;

protected:
    void OnUiHostServicesChanged() noexcept override;
    void ApplyStyles(const UiHostServices& host) noexcept override;

private:
    Allocator& allocator_;
    DragCandidateLink candidateLink_;
    SharedPtr<Element> content_;
    // 바깥 막대다(content가 목록 그대로면 비어 있다).
    SharedPtr<ScrollBar> bar_;
    CanDropFiles canDrop_;
    DropFilesHandler drop_;
    ClearDropFolder clearFolder_;
    DropTargetStyle dropStyle_{};
    DropHintState hint_ = DropHintState::None;
    bool suppressed_ = false;
    // 지금 그리는 표시다(억제 반영 — 바뀔 때만 다시 그린다).
    DropHintState shown_ = DropHintState::None;
    // 그릴 표시를 맞춘다(억제 반영).
    void UpdateDropHighlight() noexcept;
    // 남은 폴더 강조를 지운다.
    void ClearFolderHighlight() noexcept;
    ListView* list_ = nullptr;
};

} // namespace rocks::ui::gallery
