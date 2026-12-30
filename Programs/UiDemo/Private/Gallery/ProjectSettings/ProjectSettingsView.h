#pragma once

#include "../GalleryParts.h"
#include "ProjectSettingsSource.h"

#include <Core/Containers/Array.h>

namespace rocks::ui {

class PropertyGrid;
class SearchBox;
class TextShaper;

} // namespace rocks::ui

namespace rocks::ui::gallery {

// 프로젝트 설정 창의 보기다(Docs/Design/UiToolkit 16.11절 — UE SSettingsEditor): 왼쪽은 All
// Settings와 범주별 섹션 탐색, 오른쪽은 검색 상자·섹션 제목·설명·견본 안내와 이름·값
// 격자(PropertyGrid — 위 줄 숨김, 검색 상자 글자를 넘긴다). 값은 원본(ProjectSettingsSource)이 쥐어
// 창을 닫았다 다시 열어도 남는다(실제 프로젝트 설정에는 접근하지 않는다). 보기를 창보다 오래
// 보유한다.
class ProjectSettingsView final : public Element {
    ROCKS_UI_ELEMENT(ProjectSettingsView, Element)

public:
    ProjectSettingsView(Allocator& allocator, GalleryContext& context,
                        SharedPtr<TextShaper> shaper) noexcept;

    // 원본·격자·탐색을 한 번 구성한다. 할당·하위 컨트롤 초기화 실패는 그 오류다.
    Result<void> Initialize() noexcept;

    // -1은 모든 설정, 0 이상은 표시 순서의 섹션이다. 범위 밖의 값은 무시한다. 섹션 전환은 검색을
    // 지우고 격자를 다시 읽는다(다른 섹션의 편집값은 원본에 남는다).
    void SelectSection(int32 section) noexcept;
    int32 SelectedSection() const noexcept;

    // 검색 상자·격자·원본이다(Initialize 이후 유효 — 이 보기보다 오래 보유하지 않는다, 시험용).
    SearchBox* Search() const noexcept;
    PropertyGrid* Grid() const noexcept;
    ProjectSettingsSource& Source() const noexcept;
    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;

private:
    Allocator& allocator_;
    GalleryContext& context_;
    SharedPtr<TextShaper> shaper_;
    SharedPtr<ProjectSettingsSource> source_;
    SharedPtr<Element> root_;
    SharedPtr<SearchBox> search_;
    SharedPtr<TextLabel> title_;
    SharedPtr<TextLabel> description_;
    SharedPtr<PropertyGrid> grid_;
    Array<SharedPtr<Frame>> navigation_;
    SharedPtr<Frame> allNavigation_;
    int32 selected_ = -1;
};

} // namespace rocks::ui::gallery
