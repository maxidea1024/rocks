#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <UiCore/Element.h>

namespace rocks::ui {

class HeaderRow;
class ListView;

} // namespace rocks::ui

namespace rocks::editor {

// 머티리얼 편집기의 표가 쓰는 행 높이다(목록의 SetRowHeight와 같아야 한다).
inline constexpr float MaterialTableRowHeight = 22.0f;

// 머리(HeaderRow)의 열을 따라 칸을 놓는 행이다(Docs/Design/MaterialEditor 13.5절 — UE
// SMultiColumnTableRow). 바탕과 글자색은 목록이 준다. UI 스레드 전용이다.
//
// 사용 예:
//   auto row = SharedPtr<MaterialTableRow>::TryMake(allocator, allocator, header);
//   (void)row.Value()->AddCell(nameLabel);    // 0번 열
//   (void)row.Value()->AddCell(countLabel);   // 1번 열
class MaterialTableRow final : public ui::Element {
    ROCKS_UI_ELEMENT(MaterialTableRow, ui::Element)

public:
    // height는 목록의 SetRowHeight와 같은 값이다.
    MaterialTableRow(Allocator& allocator, SharedPtr<ui::HeaderRow> header,
                     float height = MaterialTableRowHeight) noexcept;
    ~MaterialTableRow() noexcept override;

    // 다음 열의 칸을 더한다. 칸은 열의 폭을 다 쓰고 위아래로 가운데에 선다. 오류: 열보다 많음
    // InvalidArgument, 할당 실패.
    Result<void> AddCell(const SharedPtr<ui::Element>& cell) noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    SharedPtr<ui::HeaderRow> header_;
    float height_ = MaterialTableRowHeight;
};

// 열 폭이 바뀌면 붙은 행이 칸을 다시 놓게 잇는다. 둘은 같은 화면이 쥔다(머리가 목록보다 오래 살면
// 화면이 SetOnColumnsChanged({})로 끊는다).
void LinkMaterialTableColumns(ui::HeaderRow& header, ui::ListView& list) noexcept;

} // namespace rocks::editor
