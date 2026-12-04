#pragma once

#include "../GalleryParts.h"
#include "BrowserDetailsSource.h"
#include "BrowserItem.h"

namespace rocks::ui {

class PropertyGrid;
class TextShaper;
class VerticalStack;

} // namespace rocks::ui

namespace rocks::ui::gallery {

// 견본 Content Browser의 Details 패널이다(Docs/Design/UiToolkit 16.14절 — UE SDetailsView 모양):
// 머리(형식 아이콘·이름·여러 개 선택 글자), 이름·값 격자(PropertyGrid — 원본
// BrowserDetailsSource: Asset·형식별 범주, 검색·보기 설정은 격자 위 줄), 동작 단추(Reimport·Find
// Source — 견본 상태 글자). 값은 견본 안에서만 바뀌고 저장하지 않는다.
//
// 사용 예:
//   auto details = SharedPtr<BrowserDetails>::TryMake(allocator, allocator, context, shaper);
//   if (auto ready = details.Value()->Initialize(); !ready) { return ready; }
//   if (auto shown = details.Value()->Show(item, "/Game/Props", 1); !shown) { return shown; }
class BrowserDetails final : public Element {
    ROCKS_UI_ELEMENT(BrowserDetails, Element)

public:
    BrowserDetails(Allocator& allocator, GalleryContext& context,
                   SharedPtr<TextShaper> shaper) noexcept;
    // 머리·격자·동작 단추를 만든다. 할당·글자 설정 실패는 그 오류다.
    Result<void> Initialize() noexcept;
    // item(없으면 빈 패널)의 속성을 보인다. path는 Path 행 글자, selectionCount가 1보다 크면 여러
    // 개 선택 표시다. 같은 자산이면 편집한 값을 둔다. 글자·값 설정 실패는 그 오류다.
    Result<void> Show(const BrowserItem* item, StringView path, usize selectionCount) noexcept;
    // 격자·원본이다(Initialize 뒤 — 시험용).
    PropertyGrid* Grid() const noexcept;
    const BrowserDetailsSource& Source() const noexcept;
    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;

private:
    Allocator& allocator_;
    GalleryContext& context_;
    SharedPtr<TextShaper> shaper_;
    SharedPtr<BrowserDetailsSource> source_;
    SharedPtr<PropertyGrid> grid_;
    SharedPtr<VerticalStack> stack_;
    SharedPtr<TextLabel> title_;
    SharedPtr<Frame> icon_;
    SharedPtr<Element> actions_;
    SharedPtr<TextLabel> actionStatus_;
};

} // namespace rocks::ui::gallery
