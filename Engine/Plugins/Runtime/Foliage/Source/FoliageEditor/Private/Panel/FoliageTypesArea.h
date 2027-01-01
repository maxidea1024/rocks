#pragma once

#include "../Details/FoliageDetailsServices.h"
#include "FoliagePaletteServices.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <UiCore/Element.h>

namespace rocks {

class FoliageDetailsPane;
class FoliagePalettePane;
struct FoliagePanelLink;

namespace ui {

class ExpandableArea;
class Splitter;
class TextLabel;

} // namespace ui

// 팔레트와 고른 타입의 세부 정보를 위아래로 나눈다(Docs/Design/Foliage 11.11절 "세부 정보"). 사이의
// 머리줄이 세부 정보를 접고, 그 아래의 선을 끌어 높이를 나눈다. 둘 다 팔레트의 보기 설정이다.
//
// 사용 예:
//   auto area = SharedPtr<FoliageTypesArea>::TryMake(allocator, allocator, palette, details, link);
//   ROCKS_RETURN_IF_ERROR(area.Value()->Initialize());
//   ROCKS_RETURN_IF_ERROR(area.Value()->Refresh());   // 모드가 알릴 때마다
//   area.Value()->Release();                          // 모드가 끝날 때
//
// UI 스레드 전용이다.
class FoliageTypesArea final : public ui::Element {
    ROCKS_UI_ELEMENT(FoliageTypesArea, ui::Element)

public:
    FoliageTypesArea(Allocator& allocator, const FoliagePaletteServices& services,
                     const FoliageDetailsServices& details,
                     SharedPtr<FoliagePanelLink> link) noexcept;
    ~FoliageTypesArea() noexcept override;

    // 오류: 두 번 AlreadyExists, 요소를 만들지 못함.
    Result<void> Initialize() noexcept;
    // 모드의 지금 목록과 보기 설정에 맞춘다. 배치 밖에서 부른다. 오류: 할당과 요소의 오류.
    Result<void> Refresh() noexcept;
    // 모드가 끝난다. 두 번 불러도 된다.
    void Release() noexcept;

    // 넘치지 않는 가장 낮은 높이다.
    static constexpr float MinHeight = 320.0f;

    // --- 시험용
    FoliagePalettePane* Palette() const noexcept {
        return palette_.Get();
    }
    // Inspector 모듈이 없으면 null이다.
    FoliageDetailsPane* Details() const noexcept {
        return details_.Get();
    }
    ui::ExpandableArea* DetailsHeader() const noexcept {
        return header_.Get();
    }
    ui::TextLabel* DetailsTitle() const noexcept {
        return title_.Get();
    }
    ui::Splitter* Split() const noexcept {
        return split_.Get();
    }

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    Result<void> BuildDetails(const FoliageDetailsServices& details) noexcept;
    Result<void> BuildHeader() noexcept;
    Result<void> BuildSplit() noexcept;
    Result<void> RefreshTitle() noexcept;
    Result<void> RefreshSplit() noexcept;
    void HandleExpansion(bool isExpanded) noexcept;
    void HandleResized() noexcept;

    Allocator& allocator_;
    FoliagePaletteServices services_;
    // Initialize까지만 쓴다.
    FoliageDetailsServices detailsServices_;
    SharedPtr<FoliagePanelLink> link_;

    SharedPtr<ui::Splitter> split_;
    SharedPtr<FoliagePalettePane> palette_;
    SharedPtr<ui::ExpandableArea> header_;
    SharedPtr<ui::TextLabel> title_;
    SharedPtr<FoliageDetailsPane> details_;
    // 칸의 비율에 마지막으로 넣은 설정이다.
    float shownShare_ = 0.0f;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
