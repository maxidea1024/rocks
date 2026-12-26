#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <Localization/Text.h>
#include <UiCore/Element.h>

namespace rocks::ui {

class HeaderRow;
class TextLabel;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

// 임포트 창 정보 표의 한 줄이다(Docs/Design/RocksStrata 23.10절 4 — UE SOpenVDBGridInfoTableRow).
// 칸은 열 머리의 자리를 따르고, 좁으면 말줄임표를 보이며 툴팁에 전체 글이 있다. 고르지 않는다.
class AssetImportSourceRow final : public ui::Element {
    ROCKS_UI_ELEMENT(AssetImportSourceRow, ui::Element)

public:
    // alternate면 번갈이 바탕을 칠한다.
    AssetImportSourceRow(Allocator& allocator, SharedPtr<ui::HeaderRow> header,
                         bool alternate) noexcept;
    ~AssetImportSourceRow() noexcept override;

    // 칸마다 글자를 만든다. ellipsis는 말줄임 표지다. 오류: 두 번 부르면 AlreadyExists, 할당·셰이핑
    // 실패.
    Result<void> Initialize(const SharedPtr<ui::TextShaper>& shaper,
                            const SharedPtr<ui::TextLabel>& ellipsis,
                            Span<const Text> cells) noexcept;

    // 칸에 보이는 글이다(범위 밖이면 빈 글 — 시험·self-check).
    StringView CellShown(usize column) const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    Result<void> OnPaint(ui::PaintList& list, int32 layer) const noexcept override;

private:
    Allocator& allocator_;
    SharedPtr<ui::HeaderRow> header_;
    Array<SharedPtr<ui::TextLabel>> cells_;
    bool alternate_;
};

} // namespace rocks::editor
