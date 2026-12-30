#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Rect.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <GraphView/GraphInnerPinHost.h>
#include <GraphView/GraphNodeContent.h>
#include <GraphView/GraphNodeLayout.h>
#include <GraphView/GraphNodeStyle.h>
#include <GraphView/GraphPinValueSink.h>
#include <GraphView/GraphZoomLevels.h>
#include <UiCore/Element.h>
#include <UiFramework/Application/Platform.h>

namespace rocks::ui {

class TextLabel;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class GraphInnerPinCell;
class GraphPinValueEditor;

// 노드 Element가 안쪽 핀에 주는 것이다.
struct GraphInnerPinsArgs {
    const GraphNodeContent& content;
    const GraphNodeLayout& layout;
    SharedPtr<ui::TextShaper> shaper;
};

// 노드 하나의 안쪽 핀 모두다(Docs/Design/NodeGraph 11.4.19절 — UE SGraphNodeMaterialConvert):
// 성분의 칸, 이름, 값 칸과 그 사이의 연결선이다. 노드 상자 전체에 놓이고 자신은 적중하지 않는다.
// 자리는 노드 배치의 핀 줄(GraphPinRowLayout::inner)을 따른다. args의 content와 layout은 노드
// Element의 것이라 Detach 전까지 살아야 한다.
//
// 연결선 끌기의 상태도 여기에 있다. 노드의 핀이 바뀌면 끌기는 끝난다.
class GraphInnerPinsElement final : public ui::Element {
    ROCKS_UI_ELEMENT(GraphInnerPinsElement, Element)

public:
    GraphInnerPinsElement(Allocator& allocator, const GraphInnerPinsArgs& args) noexcept;
    ~GraphInnerPinsElement() noexcept override;

    // 노드의 새 내용에 맞춘다. 같은 핀이면 칸과 값 칸을 다시 쓴다. host가 null이면 고칠 수 없다.
    // 오류: 이름 셰이핑, 할당 실패(일부만 만들어진 채일 수 있다).
    Result<void> Refresh(const GraphNodeStyle& style, GraphInnerPinHost* host,
                         GraphPinValueSink* sink, ui::Platform platform) noexcept;
    // 없애기 전에 부른다. 칸과 값 칸을 끊고 비운다.
    void Detach() noexcept;

    // 그 줄의 안쪽 핀이 차지할 크기다(자식을 측정한 뒤 — 없으면 0).
    Vec2 RowSize(nodegraph::PinDirection direction, usize row) const noexcept;

    void SetDetail(GraphDetail detail) noexcept;
    void SetEditorsShown(bool shown) noexcept;
    void FlushEdits() noexcept;

    bool IsEditable() const noexcept {
        return host_ != nullptr;
    }

    // 아래는 칸이 부른다. 점은 창 좌표다.
    bool IsOnIcon(const GraphInnerPinRef& pin, Vec2 windowPoint) const noexcept;
    void BeginWire(const GraphInnerPinRef& pin, Vec2 windowPoint) noexcept;
    void MoveWire(Vec2 windowPoint) noexcept;
    void EndWire(Vec2 windowPoint) noexcept;
    void CancelWire() noexcept;
    void Break(const GraphInnerPinRef& pin) noexcept;
    void OpenMenu(const GraphInnerPinRef& pin, Vec2 windowPoint, uint32 user) noexcept;
    Result<void> PaintCell(const GraphInnerPinCell& cell, ui::PaintList& list,
                           int32 layer) const noexcept;

    bool IsWiring() const noexcept {
        return static_cast<bool>(wireFrom_);
    }

    // 핀 그림의 상자다(노드 로컬). 없으면 비었다.
    Optional<Box2<float>> IconBox(const GraphInnerPinRef& pin) const noexcept;
    // 보이는 값 칸이다(없으면 null).
    GraphPinValueEditor* ValueEditor(const GraphInnerPinRef& pin) const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    Result<void> OnPaint(ui::PaintList& list, int32 layer) const noexcept override;

private:
    // 값 칸 하나의 반영 곳이다. 어느 안쪽 핀인지 기억한다.
    class ValueSink final : public GraphPinValueSink {
    public:
        ValueSink(GraphInnerPinsElement& owner, const GraphInnerPinRef& pin) noexcept
            : owner_(owner), pin_(pin) {
        }

        GraphPinValueCommit CommitPinValue(Guid node, Name pin,
                                           const nodegraph::GraphPinValue& value) noexcept override;
        bool BeginPinValueInteraction(Guid node, Name pin,
                                      nodegraph::GraphPinValueKind kind) noexcept override;
        GraphPinValueCommit
        UpdatePinValueInteraction(Guid node, Name pin,
                                  const nodegraph::GraphPinValue& value) noexcept override;
        void EndPinValueInteraction(bool commit) noexcept override;
        bool ReturnPinValueFocus(uint32 user) noexcept override;
        Result<GraphAssetField> MakeAssetField(GraphAssetFieldArgs&& args) noexcept override;

    private:
        GraphInnerPinsElement& owner_;
        GraphInnerPinRef pin_;
    };

    struct Slot {
        GraphInnerPinRef pin;
        // 노드 내용의 핀 줄이다.
        usize row = 0;
        SharedPtr<GraphInnerPinCell> cell;
        SharedPtr<ui::TextLabel> label;
        SharedPtr<ValueSink> sink;
        SharedPtr<GraphPinValueEditor> editor;
    };

    const GraphNodePinContent* PinOf(const Slot& slot) const noexcept;
    const Slot* FindSlot(const GraphInnerPinRef& pin) const noexcept;
    bool HasSameSlots() const noexcept;
    Result<void> MakeSlots() noexcept;
    Result<void> RefreshEditor(Slot& slot, ui::Platform platform) noexcept;
    void RemoveEditor(Slot& slot) noexcept;
    bool IsLinked(const GraphInnerPinRef& pin) const noexcept;
    bool ShowsValue(const Slot& slot) const noexcept;
    void ApplyDetail() noexcept;
    // 칸의 상자다(노드 로컬).
    Box2<float> CellBox(const Slot& slot) const noexcept;
    Box2<float> IconBoxOf(const Slot& slot) const noexcept;
    float CellHeight(const Slot& slot) const noexcept;
    // 같은 줄에서 가장 넓은 값 칸이다.
    float ValueWidth(const Slot& slot) const noexcept;
    Optional<Vec2> ToLocal(Vec2 windowPoint) const noexcept;
    // 끄는 연결선을 놓을 수 있는 안쪽 핀이다.
    const Slot* DropTarget(Vec2 windowPoint) const noexcept;
    Result<void> PaintWire(ui::PaintList& list, int32 layer, Vec2 start, Vec2 end,
                           LinearColor color) const noexcept;

    Allocator& allocator_;
    const GraphNodeContent& content_;
    const GraphNodeLayout& layout_;
    SharedPtr<ui::TextShaper> shaper_;
    GraphNodeStyle style_;
    GraphInnerPinHost* host_ = nullptr;
    GraphPinValueSink* sink_ = nullptr;
    GraphDetail detail_ = GraphDetail::Default;
    bool editorsShown_ = true;
    bool isAttached_ = true;
    Array<Slot> slots_;
    Optional<GraphInnerPinRef> wireFrom_;
    Optional<GraphInnerPinRef> wireTo_;
    // 끄는 끝이다(노드 로컬).
    Vec2 wirePoint_{};
};

} // namespace rocks::editor
