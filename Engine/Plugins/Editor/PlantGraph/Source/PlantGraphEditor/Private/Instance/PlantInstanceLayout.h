#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PlantInstanceValue.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Base/Guid.h>
#include <Inspector/InspectorLayoutBuilder.h>

namespace rocks::ui {

class Element;
class NumericEntryBox;

} // namespace rocks::ui

namespace rocks::editor {

class InspectorAssetEntryBox;

} // namespace rocks::editor

namespace rocks::plant {

class PlantOverrideEditing;

// 그래프가 밖으로 낸 값을 바꾸는 줄이다(Docs/Design/Foliage 21.9, 21.10절): 인스턴스 편집기와
// Subgraph 노드의 세부 정보가 쓴다. 값마다 줄 하나이고, 값을 바꾸면 쓰는 쪽에 적는다. 되돌리기
// 화살표는 적은 값을 지운다. 그래프에 없는 값은 Unused에 모은다.
//
// 수명: SharedPtr로 만든다. 줄은 약하게 잡는다. Stop 뒤에는 아무 일도 하지 않는다.
//
// 사용 예:
//   layouts[0] = {.type = TypeIdOf<PlantGraphInstance>(), .customize = ...Customize...};
//   layout->Start(editing);
//   ...
//   layout->SyncCells();   // 값만 바뀌었다
//   layout->Refresh();     // 줄이 바뀌었다
class PlantInstanceLayout final : public EnableSharedFromThis<PlantInstanceLayout> {
public:
    explicit PlantInstanceLayout(Allocator& allocator) noexcept;

    // editing은 Stop까지 산다.
    void Start(PlantOverrideEditing& editing) noexcept;
    void Stop() noexcept;

    Result<void> Customize(editor::InspectorLayoutBuilder& layout) noexcept;

    void Refresh() const noexcept {
        refresh_.Request();
    }

    // 살아 있는 칸을 지금 값에 맞춘다. 끄는 중인 숫자는 건드리지 않는다.
    void SyncCells() noexcept;

private:
    using Made = Result<SharedPtr<ui::Element>>;

    // 만든 칸이다. 둘 가운데 하나만 있다.
    struct Cell {
        Guid id{};
        WeakPtr<ui::NumericEntryBox> number;
        WeakPtr<editor::InspectorAssetEntryBox> asset;
    };

    // 값 하나의 모양과 지금 값이다.
    struct Shown {
        PlantInstanceValue value{};
        PlantParameterType type = PlantParameterType::Number;
        double minimum = 0.0;
        double maximum = 0.0;
        bool isFound = false;
    };

    Result<void> AddNote(editor::InspectorLayoutBuilder& layout, const TextLiteral& text) noexcept;
    Result<void> AddParameter(editor::InspectorLayoutBuilder& layout,
                              const PlantGraphParameter& parameter,
                              const PlantInstanceValue& value) noexcept;
    Result<void> AddUnused(editor::InspectorLayoutBuilder& layout,
                           const PlantParameterOverride& value) noexcept;
    Made MakeNote(Allocator& allocator, const TextLiteral& text) noexcept;
    Made MakeNumberCell(Allocator& allocator, const Guid& id) noexcept;
    Made MakeToggleCell(Allocator& allocator, const Guid& id) noexcept;
    Made MakeAssetCell(Allocator& allocator, const Guid& id, PlantParameterType type) noexcept;
    Made MakeUnusedCell(Allocator& allocator, const Guid& id) noexcept;
    Result<void> KeepCell(const Guid& id, const WeakPtr<ui::NumericEntryBox>& number,
                          const WeakPtr<editor::InspectorAssetEntryBox>& asset) noexcept;
    Shown ReadShown(const Guid& id) const noexcept;
    bool CanEdit() const noexcept;

    Allocator& allocator_;
    PlantOverrideEditing* editing_ = nullptr;
    editor::InspectorRowUi rowUi_{};
    editor::InspectorRefreshRequest refresh_;
    Array<Cell> cells_;
};

} // namespace rocks::plant

#endif // ROCKS_WITH_EDITOR_DATA
