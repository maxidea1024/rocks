#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <UiCore/Element.h>
#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::ui {

class TextLabel;

} // namespace rocks::ui

namespace rocks::editor {

class NameFindList;

// NameFindList의 행이다(Docs/Design/MeshEditor 17.12절 MX9h2 4): 에셋의 이름, 맞은 이름, 형식,
// 경로. 칸 자리는 열 머리를 따른다. 목록이 행을 다시 쓰므로 Bind가 값을 바꾼다. 바탕과 글자색은
// 목록이 맡는다. 소유 스레드 전용이다.
class NameFindRow final : public ui::Element {
    ROCKS_UI_ELEMENT(NameFindRow, ui::Element)

public:
    static constexpr usize ColumnCount = 4;

    NameFindRow(Allocator& allocator, NameFindList& list) noexcept;
    ~NameFindRow() noexcept override;

    // 칸을 만든다. 오류: 두 번 AlreadyExists, 할당의 오류.
    Result<void> Initialize() noexcept;
    // 항목 item을 보인다. 오류: Initialize 전이거나 목록에 없는 키 NotReady, 글자의 오류.
    Result<void> Bind(ui::TableItem item) noexcept;

    const ui::TableItem& Item() const noexcept {
        return item_;
    }

    // 보이는 에셋이다.
    AssetId Asset() const noexcept {
        return asset_;
    }

    // 열 column(NameFind…Column)의 글이다.
    ui::TextLabel* Cell(usize column) const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    Allocator& allocator_;
    NameFindList& list_;
    SharedPtr<ui::TextLabel> cells_[ColumnCount];
    ui::TableItem item_{};
    AssetId asset_{};
};

} // namespace rocks::editor
