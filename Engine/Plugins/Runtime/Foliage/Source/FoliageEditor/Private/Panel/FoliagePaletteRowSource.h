#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <UiFramework/Lists/TableRowSource.h>

namespace rocks {

class FoliagePaletteViews;

// 팔레트의 항목을 목록의 줄이나 썸네일로 내준다. 목록과 썸네일은 만드는 요소가 달라 하나씩 쓴다.
// views를 빌린다.
class FoliagePaletteRowSource final : public ui::TableRowSource {
public:
    enum class Shape : uint8 {
        Row,
        Tile
    };

    FoliagePaletteRowSource(FoliagePaletteViews& views, Shape shape) noexcept
        : views_(views), shape_(shape) {
    }

    uint32 RootCount() const noexcept override;
    uint64 RootKey(uint32 index) const noexcept override;
    Optional<uint32> FindRootIndex(uint64 key) const noexcept override;
    Result<SharedPtr<ui::Element>> CreateRow(Allocator& allocator) noexcept override;
    Result<void> BindRow(ui::Element& row, ui::TableItem item) noexcept override;
    void SetRowSelected(ui::Element& row, ui::TableItem item, bool selected) noexcept override;
    void ReleaseRow(ui::Element& row, ui::TableItem item) noexcept override;

private:
    FoliagePaletteViews& views_;
    Shape shape_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
