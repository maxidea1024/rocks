#pragma once

#include <EditorFramework/DragDrop/EditorDropHint.h>

#include <Core/Memory/SharedPtr.h>
#include <Localization/Text.h>
#include <UiCore/Element.h>

namespace rocks::ui {

class ListView;
class ScrollBar;
class TextLabel;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class AssetBrowserView;

// 자산 보기 칸이다(Docs/Design/RocksStrata 22.5절 ST8a4 1 — 견본 BrowserScrollPanel에서 OS 파일
// 끌기를 뺀 것). content는 목록 또는 목록을 감싼 가로 스크롤 뷰다. 목록이면 목록 막대(UI 툴킷
// 38장)를 쓰고, 가로 스크롤 뷰면 그 밖 오른쪽에 바깥 막대를 달아 목록에 넘긴다(UE
// ExternalScrollbar — 38.3절). OS 파일 끌기의 빈 자리 놓을 곳이기도 하다(Docs/Design/RocksStrata
// 23.5절 세부 5 — 에셋 카드·빈 곳에서 bubble로 받아 판 전체를 강조하고 지금 폴더에 임포트한다.
// 판정·놓기는 본체가 하고, 폴더 카드가 받으면 본체가 ResetDropHint로 판 강조를 지운다).
class AssetBrowserScrollPanel final : public ui::Element {
    ROCKS_UI_ELEMENT(AssetBrowserScrollPanel, ui::Element)

public:
    explicit AssetBrowserScrollPanel(Allocator& allocator) noexcept;

    // content를 담고 list의 막대를 정한다(list는 content이거나 그 안에 있다 — 이 판보다 오래 산다).
    // 오류: 빈 content·이미 부모가 있음·두 번 부름 InvalidArgument, 할당 실패.
    Result<void> Initialize(const SharedPtr<ui::Element>& content, ui::ListView& list) noexcept;

    // 지금 막대다(목록 막대 또는 바깥 막대 — 배치 전이면 nullptr).
    ui::ScrollBar* Bar() const noexcept;
    // 목록 위 가운데에 text를 보인다(보일 항목이 없을 때의 안내 — UE SAssetView). 빈 글이면 감춘다.
    // 누름은 받지 않는다. 오류: 할당 실패, 셰이핑 오류.
    Result<void> ShowMessage(const SharedPtr<ui::TextShaper>& shaper, const Text& text) noexcept;
    // 놓기 판정·처리를 맡을 본체다(이 판보다 오래 산다 — 정하지 않으면 끌기를 받지 않는다).
    void SetDropView(AssetBrowserView& view) noexcept;
    // 놓을 곳 표시를 지운다(안쪽 폴더 카드가 받았다).
    void ResetDropHint() noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    ui::DragOverReply OnDragOver(const ui::DragEvent& event) noexcept override;
    void OnDragLeave(const ui::DragEvent& event) noexcept override;
    bool OnDrop(const ui::DragEvent& event) noexcept override;
    Result<void> OnPaintOverlay(ui::PaintList& list, int32 layer) const noexcept override;
    void ApplyStyles(const ui::UiHostServices& host) noexcept override;

private:
    Allocator& allocator_;
    SharedPtr<ui::Element> content_;
    // 바깥 막대다(content가 목록 그대로면 비어 있다).
    SharedPtr<ui::ScrollBar> bar_;
    // 처음 보일 때 만든다.
    SharedPtr<ui::TextLabel> message_;
    ui::ListView* list_ = nullptr;
    AssetBrowserView* dropView_ = nullptr;
    EditorDropHint hint_;
};

} // namespace rocks::editor
