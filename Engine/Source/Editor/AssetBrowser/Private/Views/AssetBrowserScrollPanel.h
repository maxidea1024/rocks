#pragma once

#include <Core/Memory/SharedPtr.h>
#include <UiCore/Element.h>

namespace rocks::ui {

class ListView;
class ScrollBar;

} // namespace rocks::ui

namespace rocks::editor {

// 자산 보기 칸이다(Docs/Design/RocksStrata 22.5절 ST8a4 1 — 견본 BrowserScrollPanel에서 OS 파일
// 끌기를 뺀 것, ST8c가 붙인다). content는 목록 또는 목록을 감싼 가로 스크롤 뷰다. 목록이면 목록
// 막대(UI 툴킷 38장)를 쓰고, 가로 스크롤 뷰면 그 밖 오른쪽에 바깥 막대를 달아 목록에 넘긴다(UE
// ExternalScrollbar — 38.3절).
class AssetBrowserScrollPanel final : public ui::Element {
    ROCKS_UI_ELEMENT(AssetBrowserScrollPanel, ui::Element)

public:
    explicit AssetBrowserScrollPanel(Allocator& allocator) noexcept;

    // content를 담고 list의 막대를 정한다(list는 content이거나 그 안에 있다 — 이 판보다 오래 산다).
    // 오류: 빈 content·이미 부모가 있음·두 번 부름 InvalidArgument, 할당 실패.
    Result<void> Initialize(const SharedPtr<ui::Element>& content, ui::ListView& list) noexcept;

    // 지금 막대다(목록 막대 또는 바깥 막대 — 배치 전이면 nullptr).
    ui::ScrollBar* Bar() const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    Allocator& allocator_;
    SharedPtr<ui::Element> content_;
    // 바깥 막대다(content가 목록 그대로면 비어 있다).
    SharedPtr<ui::ScrollBar> bar_;
    ui::ListView* list_ = nullptr;
};

} // namespace rocks::editor
