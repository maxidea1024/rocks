#pragma once

#include "../GalleryGrid.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <ToolElements/Controls/SearchableComboBox.h>
#include <ToolElements/Filtering/FilterBar.h>
#include <ToolElements/Filtering/TextFilterExpression.h>
#include <UiFramework/Application/Platform.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Text/TextLabel.h>

// 갤러리 Editor Parts 탭 "Filtering" 묶음이다(Docs/Design/UiToolkit 41.1절 4번).
// - Filter Search: 필터 식 검색 상자 + 필터 막대(형식 칩 — 같은 범주 OR, 다른 범주 AND) + 견본 자산
//   30개 목록(이름·Type·Size 키, 맞는 행만 보인다)과 개수 글자. 식이 틀리면 상자에 오류 표시다.
// - Searchable Combo: 텍스처 이름 60개 검색 콤보와 고른 항목 글자.
namespace rocks::ui::gallery {

// 견본 자산 수·콤보 항목 수다(41.1절 4번).
inline constexpr usize FilteringAssetCount = 30;
inline constexpr usize FilteringComboCount = 60;
// 필터 막대 칩 번호다(처음에 Mesh·Sound가 꺼진 채 있다 — self-test가 켠다).
inline constexpr usize FilteringMeshChip = 0;
inline constexpr usize FilteringTextureChip = 1;
inline constexpr usize FilteringSoundChip = 3;
inline constexpr usize FilteringLargeChip = 5;

class FilteringSample {
public:
    FilteringSample(Allocator& allocator, SharedPtr<TextShaper> shaper) noexcept;
    FilteringSample(const FilteringSample&) = delete;
    FilteringSample& operator=(const FilteringSample&) = delete;

    // 두 행을 grid에 더한다(한 번만).
    Result<void> Build(GalleryGrid& grid, Platform platform) noexcept;
    // 검색 글자를 식으로 읽고 목록을 다시 거른다(검색 상자 바뀜 — self-test도 부른다).
    void ApplySearch(StringView text) noexcept;
    // 보이는 자산 행 수다.
    usize VisibleCount() const noexcept;
    bool IsAssetVisible(usize index) const noexcept;
    SearchBox* Search() const noexcept;
    FilterBar* Bar() const noexcept;
    SearchableComboBox* Combo() const noexcept;
    int32 ComboSelection() const noexcept;

private:
    Result<SharedPtr<Element>> BuildSearchRow(Platform platform) noexcept;
    Result<SharedPtr<Element>> BuildComboRow(Platform platform) noexcept;
    // 식·칩으로 행 보임과 개수 글자를 다시 정한다.
    void Refresh() noexcept;
    bool PassesChips(usize asset) const noexcept;

    Allocator& allocator_;
    SharedPtr<TextShaper> shaper_;
    TextFilterExpression expression_;
    SharedPtr<SearchBox> search_;
    SharedPtr<FilterBar> bar_;
    SharedPtr<TextLabel> count_;
    Array<SharedPtr<TextLabel>> rows_;
    SharedPtr<SearchableComboBox> combo_;
    SharedPtr<TextLabel> comboStatus_;
    Array<String> comboNames_;
    int32 comboSelection_ = 0;
};

} // namespace rocks::ui::gallery
