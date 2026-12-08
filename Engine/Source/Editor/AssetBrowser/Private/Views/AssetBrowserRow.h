#pragma once

#include <Core/Memory/SharedPtr.h>
#include <UiCore/Element.h>
#include <UiFramework/Lists/ExpanderArrow.h>
#include <UiFramework/Lists/TableRowSource.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

// Asset Browser 행 높이다(트리·목록 SetRowHeight와 행 ComputeDesiredSize가 같이 쓴다 — UE
// SPathView·SAssetListItem 기본과 같은 22).
inline constexpr float AssetBrowserRowHeight = 22.0f;

// Asset Browser 폴더 트리·에셋 목록의 행이다(Docs/Design/RocksStrata 22장 ST8a3 뼈대): 트리 행은
// 들여쓰기·펼침 화살표 + 이름, 목록 행은 이름만이다. 고르면 Select 색 바탕을 칠한다. 아이콘·형식
// 열은 ST8a4다.
class AssetBrowserRow final : public ui::Element {
    ROCKS_UI_ELEMENT(AssetBrowserRow, ui::Element)

public:
    // shaper는 셸 글꼴 셰이퍼다(행보다 오래 산다 — 쥔다). tree면 펼침 화살표를 단다.
    AssetBrowserRow(Allocator& allocator, SharedPtr<ui::TextShaper> shaper, bool tree) noexcept;

    // 부품을 만든다. 오류: 할당 실패, 두 번 부르면 AlreadyExists.
    Result<void> Initialize() noexcept;

    // item 자리에 name을 보인다. 오류: Initialize 전 NotReady, 셰이핑 오류(Warning을 남긴다).
    Result<void> Bind(const ui::TableItem& item, StringView name) noexcept;
    void SetSelected(bool selected) noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    Result<void> OnPaint(ui::PaintList& list, int32 layer) const noexcept override;

private:
    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    SharedPtr<ui::ExpanderArrow> expander_;
    SharedPtr<ui::TextLabel> name_;
    bool tree_ = false;
    bool selected_ = false;
    bool initialized_ = false;
};

} // namespace rocks::editor
