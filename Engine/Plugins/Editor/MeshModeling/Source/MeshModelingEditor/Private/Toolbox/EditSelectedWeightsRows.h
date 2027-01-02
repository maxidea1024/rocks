#pragma once

#include "SkinWeightPanelLink.h"

#include <Base/Types.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Inspector/InspectorLayoutBuilder.h>
#include <MeshModelingTools/Tools/EditSkinWeightsCommand.h>

namespace rocks::ui {

class Button;
class Element;
class HorizontalStack;
class SegmentedControl;
class SpinBox;
class ToolBar;

} // namespace rocks::ui

namespace rocks::editor {

class SkinWeightTable;

// Edit Skin Weights의 Mesh 방식에서 보이는 Edit Selection과 Edit Weights의 행이다
// (Docs/Design/MeshModeling 7.1절 — UE FSkinWeightDetailCustomization::AddSelectionUI). 고른 것이
// 바뀌어도 행을 다시 짓지 않고 켜짐과 숫자만 맞춘다. EditSkinWeightsLayout이 갖는다. 그 보기보다
// 오래 산다. UI 스레드 전용이다.
class EditSelectedWeightsRows {
public:
    // 행이다. 차례는 보이는 차례다.
    enum class Row : uint8 {
        Element,
        Grow,
        Affected,
        InfluenceCount,
        Empty,
        Flood,
        Add,
        Replace,
        Average,
        Relax,
        Mirror,
        Normalize,
        Prune,
        Clamp,
        Clipboard,
        Table,
        Count
    };

    explicit EditSelectedWeightsRows(const SkinWeightPanelLink& link) noexcept;

    EditSelectedWeightsRows(const EditSelectedWeightsRows&) = delete;
    EditSelectedWeightsRows& operator=(const EditSelectedWeightsRows&) = delete;

    // 두 묶음의 이름과 행을 더한다.
    Result<void> Customize(InspectorLayoutBuilder& layout) noexcept;
    // 도구가 바꾼 것과 되돌린 설정을 보이는 행에 맞춘다.
    void Follow() noexcept;

    // 시험용이다. 화면에 없으면 null이다.
    SharedPtr<ui::Element> ShownRow(Row row) const noexcept {
        return rows_[static_cast<usize>(row)].Lock();
    }
    SharedPtr<ui::Button> ButtonOf(EditSkinWeightsCommand command) const noexcept {
        return buttons_[static_cast<usize>(command)].Lock();
    }
    SharedPtr<ui::SpinBox> NumberOf(Row row) const noexcept {
        return numbers_[static_cast<usize>(row)].Lock();
    }
    SharedPtr<ui::ToolBar> ElementBar() const noexcept {
        return elementBar_.Lock();
    }
    SharedPtr<SkinWeightTable> Table() const noexcept {
        return table_.Lock();
    }

private:
    static constexpr usize RowCount = static_cast<usize>(Row::Count);
    static constexpr usize CommandCount = static_cast<usize>(EditSkinWeightsCommand::Paste) + 1;

    // 고를 수 있는 값을 보이는 막대 셋이다.
    enum class Bar : uint8 {
        Flood,
        Axis,
        Direction,
        Count
    };

    using ElementResult = Result<SharedPtr<ui::Element>>;

    ElementResult MakeRow(Allocator& allocator, Row row) noexcept;
    ElementResult MakeElementBar(Allocator& allocator) noexcept;
    ElementResult MakeCommands(Allocator& allocator, Row row) noexcept;
    ElementResult MakeEmptyText(Allocator& allocator) noexcept;
    ElementResult MakeFlood(Allocator& allocator) noexcept;
    ElementResult MakeMirror(Allocator& allocator) noexcept;
    ElementResult MakeTable(Allocator& allocator) noexcept;
    Result<SharedPtr<ui::SegmentedControl>> MakeBar(Allocator& allocator, Bar bar) noexcept;
    Result<SharedPtr<ui::Button>> MakeButton(Allocator& allocator,
                                             EditSkinWeightsCommand command) noexcept;
    Result<SharedPtr<ui::SpinBox>> MakeNumber(Allocator& allocator, Row row) noexcept;

    // 도구와 설정의 값이다.
    double ValueOf(Row row) const noexcept;
    uint64 ValueOf(Bar bar) const noexcept;

    void Run(EditSkinWeightsCommand command) noexcept;
    void SelectElement(uint64 element) noexcept;
    void CommitNumber(Row row, double value) noexcept;
    void ChooseBar(Bar bar, uint64 value) noexcept;
    void BeginFlood() noexcept;
    void EndFlood() noexcept;
    // 쳐 넣은 값을 끌기 한 번으로 적용한다.
    void ApplyFlood(double value) noexcept;
    void ResetFlood() noexcept;
    // 지금 누르고 있는 수정키다.
    bool IsHeld(Row row, bool control) const noexcept;

    SkinWeightPanelLink link_;
    InspectorRowUi rowUi_{};
    WeakPtr<ui::Element> rows_[RowCount];
    WeakPtr<ui::Button> buttons_[CommandCount];
    WeakPtr<ui::SpinBox> numbers_[RowCount];
    WeakPtr<ui::SegmentedControl> bars_[static_cast<usize>(Bar::Count)];
    WeakPtr<ui::ToolBar> elementBar_;
    WeakPtr<SkinWeightTable> table_;
    bool flooding_ = false;
};

} // namespace rocks::editor
