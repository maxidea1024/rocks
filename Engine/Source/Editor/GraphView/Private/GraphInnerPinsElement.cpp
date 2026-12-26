#include "GraphInnerPinsElement.h"

#include "GraphInnerPinCell.h"
#include "GraphPinValueEditor.h"
#include "GraphViewIcons.h"
#include "GraphViewLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <GraphView/GraphWireLook.h>
#include <Localization/Loc.h>
#include <UiCore/CubicSpline.h>
#include <UiCore/PaintList.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

using nodegraph::PinDirection;

// 성분의 이름이다(UE SConvertInnerPin::GetPinName — 번역하지 않는 기호).
constexpr TextLiteral InnerPinNames[MaxGraphInnerPins] = {Invariant("R"), Invariant("G"),
                                                          Invariant("B"), Invariant("A")};
// 노드 안 연결선이 끝에서 옆으로 나가는 정도다(Bezier — UE MakeSpline의 접선 100의 1/3).
constexpr float InnerWireReach = 100.0f / 3.0f;
// 오른쪽 누름과 연결선 놓기를 받는 핀 그림 둘레다.
constexpr float InnerPinSlack = 3.0f;

ui::Geometry InnerGeometry(const ui::Geometry& parent, const Box2<float>& box) noexcept {
    return parent.MakeChild(box.Size(), ui::AffineTransform2D{1, 0, 0, 1, box.min.x, box.min.y}, {},
                            {});
}

Box2<float> Grown(const Box2<float>& box, float by) noexcept {
    return Box2<float>({box.min.x - by, box.min.y - by}, {box.max.x + by, box.max.y + by});
}

bool Covers(const Box2<float>& box, Vec2 point) noexcept {
    return point.x >= box.min.x && point.x <= box.max.x && point.y >= box.min.y &&
           point.y <= box.max.y;
}

GraphNodePinValue InnerValue(float value, bool isEditable) noexcept {
    GraphNodePinValue shown;
    shown.info.kind = nodegraph::GraphPinValueKind::Float;
    shown.value.kind = nodegraph::GraphPinValueKind::Float;
    shown.value.components[0] = static_cast<double>(value);
    shown.stored = true;
    shown.editable = isEditable;
    return shown;
}

GraphPinValueCommit NotAccepted() noexcept {
    GraphPinValueCommit result;
    result.accepted = false;
    return result;
}

} // namespace

GraphPinValueCommit
GraphInnerPinsElement::ValueSink::CommitPinValue(Guid node, Name,
                                                 const nodegraph::GraphPinValue& value) noexcept {
    // 반영이 노드를 다시 채워 이 객체를 없앨 수 있다. 멤버는 먼저 꺼낸다.
    GraphInnerPinHost* const host = owner_.host_;
    const GraphInnerPinRef pin = pin_;
    const bool isTaken = host != nullptr &&
                         host->SetInnerPinValue(node, pin, static_cast<float>(value.components[0]));
    return isTaken ? GraphPinValueCommit{} : NotAccepted();
}

bool GraphInnerPinsElement::ValueSink::BeginPinValueInteraction(
    Guid, Name, nodegraph::GraphPinValueKind) noexcept {
    return false;
}

GraphPinValueCommit GraphInnerPinsElement::ValueSink::UpdatePinValueInteraction(
    Guid, Name, const nodegraph::GraphPinValue&) noexcept {
    return NotAccepted();
}

void GraphInnerPinsElement::ValueSink::EndPinValueInteraction(bool) noexcept {
}

bool GraphInnerPinsElement::ValueSink::ReturnPinValueFocus(uint32 user) noexcept {
    return owner_.sink_ != nullptr && owner_.sink_->ReturnPinValueFocus(user);
}

Result<GraphAssetField>
GraphInnerPinsElement::ValueSink::MakeAssetField(GraphAssetFieldArgs&&) noexcept {
    return Result<GraphAssetField>::Failure(ErrorCode::Unsupported);
}

GraphInnerPinsElement::GraphInnerPinsElement(Allocator& allocator,
                                             const GraphInnerPinsArgs& args) noexcept
    : Element(allocator), allocator_(allocator), content_(args.content), layout_(args.layout),
      shaper_(args.shaper), slots_(allocator) {
    SetVisibility(ui::Visibility::SelfHitTestInvisible);
}

GraphInnerPinsElement::~GraphInnerPinsElement() noexcept {
    Detach();
}

const GraphNodePinContent* GraphInnerPinsElement::PinOf(const Slot& slot) const noexcept {
    const Array<GraphNodePinContent>& pins =
        slot.pin.direction == PinDirection::Input ? content_.inputs : content_.outputs;
    return slot.row < pins.Size() ? &pins[slot.row] : nullptr;
}

const GraphInnerPinsElement::Slot*
GraphInnerPinsElement::FindSlot(const GraphInnerPinRef& pin) const noexcept {
    for (const Slot& slot : slots_) {
        if (slot.pin == pin) {
            return &slot;
        }
    }

    return nullptr;
}

bool GraphInnerPinsElement::HasSameSlots() const noexcept {
    usize index = 0;
    const Array<GraphNodePinContent>* const sides[] = {&content_.inputs, &content_.outputs};
    for (const Array<GraphNodePinContent>* side : sides) {
        for (usize row = 0; row < side->Size(); ++row) {
            const GraphNodePinContent& pin = (*side)[row];
            for (uint32 component = 0; component < pin.innerCount; ++component, ++index) {
                const GraphInnerPinRef ref{pin.key, pin.direction, static_cast<uint8>(component)};
                const bool isSame = index < slots_.Size() && slots_[index].pin == ref &&
                                    slots_[index].row == row &&
                                    (slots_[index].label.Get() != nullptr) == (pin.innerCount > 1);
                if (!isSame) {
                    return false;
                }
            }
        }
    }

    return index == slots_.Size();
}

Result<void> GraphInnerPinsElement::MakeSlots() noexcept {
    const Array<GraphNodePinContent>* const sides[] = {&content_.inputs, &content_.outputs};
    for (const Array<GraphNodePinContent>* side : sides) {
        for (usize row = 0; row < side->Size(); ++row) {
            const GraphNodePinContent& pin = (*side)[row];
            for (uint32 component = 0; component < pin.innerCount; ++component) {
                Slot slot;
                slot.pin = {pin.key, pin.direction, static_cast<uint8>(component)};
                slot.row = row;
                auto cell =
                    SharedPtr<GraphInnerPinCell>::TryMake(allocator_, allocator_, *this, slot.pin);
                auto sink = SharedPtr<ValueSink>::TryMake(allocator_, *this, slot.pin);
                if (!cell || !sink) {
                    return Result<void>::Failure(!cell ? cell.Error() : sink.Error());
                }

                slot.cell = cell.Value();
                slot.sink = sink.Value();
                if (auto added = TryAddChild(slot.cell); !added) {
                    slot.cell->Detach();
                    return added;
                }

                // 성분이 하나면 이름이 없다(UE와 같다).
                if (pin.innerCount > 1) {
                    auto label = ui::MakeStyledLabel(
                        allocator_, shaper_, Text(InnerPinNames[component]), style_.pinFont);
                    Result<void> added =
                        label ? TryAddChild(label.Value()) : Result<void>::Failure(label.Error());
                    if (!added) {
                        slot.cell->Detach();
                        (void)RemoveChild(*slot.cell);
                        return added;
                    }

                    slot.label = label.Value();
                    LinearColor color = style_.pinTextColor;
                    color.a = content_.disabled ? style_.disabledPinTextAlpha : color.a;
                    slot.label->SetColor(color);
                }

                if (auto pushed = slots_.TryPushBack(Move(slot)); !pushed) {
                    return pushed;
                }
            }
        }
    }

    return Result<void>::Success();
}

bool GraphInnerPinsElement::IsLinked(const GraphInnerPinRef& pin) const noexcept {
    for (const GraphInnerLink& link : content_.innerLinks) {
        if (link.Touches(pin)) {
            return true;
        }
    }

    return false;
}

bool GraphInnerPinsElement::ShowsValue(const Slot& slot) const noexcept {
    // 입력의 값은 바깥 핀이 비었을 때 쓰이고, 출력의 값은 안쪽 연결이 없을 때 쓰인다(UE
    // SConvertInnerPin::GetDefaultValueVisibility).
    const GraphNodePinContent* pin = PinOf(slot);
    return pin != nullptr &&
           (slot.pin.direction == PinDirection::Input ? !pin->connected : !IsLinked(slot.pin));
}

void GraphInnerPinsElement::RemoveEditor(Slot& slot) noexcept {
    if (slot.editor) {
        slot.editor->Detach();
        (void)RemoveChild(*slot.editor);
        slot.editor = {};
    }
}

Result<void> GraphInnerPinsElement::RefreshEditor(Slot& slot, ui::Platform platform) noexcept {
    if (!ShowsValue(slot)) {
        RemoveEditor(slot);
        return Result<void>::Success();
    }

    const GraphNodePinValue value =
        InnerValue(PinOf(slot)->innerValues[slot.pin.component], IsEditable());
    if (slot.editor) {
        slot.editor->SetSink(slot.sink.Get(), content_.node);
        return slot.editor->Refresh(value);
    }

    auto made = SharedPtr<GraphPinValueEditor>::TryMake(allocator_, allocator_, shaper_, platform);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    slot.editor = made.Value();
    slot.editor->SetSink(slot.sink.Get(), content_.node);
    Result<void> ready = slot.editor->Initialize(slot.pin.pin, value, style_);
    if (ready) {
        ready = TryAddChild(slot.editor);
    }

    if (!ready) {
        slot.editor->Detach();
        slot.editor = {};
    }

    return ready;
}

Result<void> GraphInnerPinsElement::Refresh(const GraphNodeStyle& style, GraphInnerPinHost* host,
                                            GraphPinValueSink* sink,
                                            ui::Platform platform) noexcept {
    style_ = style;
    const bool isSame = isAttached_ && HasSameSlots();
    if (!isSame) {
        Detach();
    }

    isAttached_ = true;
    host_ = host;
    sink_ = sink;
    if (host_ == nullptr) {
        CancelWire();
    }

    Result<void> result = isSame ? Result<void>::Success() : MakeSlots();
    for (Slot& slot : slots_) {
        if (result) {
            result = RefreshEditor(slot, platform);
        }
    }

    ApplyDetail();
    InvalidateLayout();
    return result;
}

void GraphInnerPinsElement::Detach() noexcept {
    wireFrom_.Reset();
    wireTo_.Reset();
    for (Slot& slot : slots_) {
        RemoveEditor(slot);
        slot.cell->Detach();
        (void)RemoveChild(*slot.cell);
        if (slot.label) {
            (void)RemoveChild(*slot.label);
        }
    }

    slots_.Clear();
    host_ = nullptr;
    sink_ = nullptr;
    isAttached_ = false;
}

void GraphInnerPinsElement::ApplyDetail() noexcept {
    // Hidden은 측정에 남는다. 배치는 배율과 무관하다.
    const bool hasText = detail_ > GraphDetail::Low;
    for (Slot& slot : slots_) {
        if (slot.label) {
            slot.label->SetVisibility(hasText ? ui::Visibility::HitTestInvisible
                                              : ui::Visibility::Hidden);
        }

        if (slot.editor) {
            slot.editor->SetVisibility(editorsShown_ ? ui::Visibility::Visible
                                                     : ui::Visibility::Hidden);
        }
    }
}

void GraphInnerPinsElement::SetDetail(GraphDetail detail) noexcept {
    if (detail_ != detail) {
        detail_ = detail;
        ApplyDetail();
        InvalidatePaint();
    }
}

void GraphInnerPinsElement::SetEditorsShown(bool shown) noexcept {
    editorsShown_ = shown;
    ApplyDetail();
}

void GraphInnerPinsElement::FlushEdits() noexcept {
    // 확정이 노드를 다시 채워 slots_를 바꿀 수 있다. 초점은 한 칸에만 있다.
    for (usize index = 0; index < slots_.Size(); ++index) {
        const SharedPtr<GraphPinValueEditor> editor = slots_[index].editor;
        if (editor) {
            editor->FlushEdit();
        }
    }
}

float GraphInnerPinsElement::ValueWidth(const Slot& slot) const noexcept {
    float width = 0.0f;
    for (const Slot& other : slots_) {
        if (other.editor && other.row == slot.row && other.pin.direction == slot.pin.direction) {
            width = math::Max(width, other.editor->GetDesiredSize().x);
        }
    }

    return width;
}

float GraphInnerPinsElement::CellHeight(const Slot& slot) const noexcept {
    float height = style_.dataPinIconSize.y;
    for (const Slot& other : slots_) {
        if (other.row != slot.row || other.pin.direction != slot.pin.direction) {
            continue;
        }

        if (other.label) {
            height = math::Max(height, other.label->GetDesiredSize().y);
        }

        if (other.editor) {
            height = math::Max(height, other.editor->GetDesiredSize().y);
        }
    }

    return height + style_.innerPinPadding * 2.0f;
}

Vec2 GraphInnerPinsElement::RowSize(PinDirection direction, usize row) const noexcept {
    Vec2 size{};
    for (const Slot& slot : slots_) {
        if (slot.row != row || slot.pin.direction != direction) {
            continue;
        }

        float width = style_.dataPinIconSize.x + style_.innerWireSpace;
        if (slot.label) {
            width += slot.label->GetDesiredSize().x + style_.innerPinGap;
        }

        if (const float value = ValueWidth(slot); value > 0.0f) {
            width += value + style_.innerPinGap;
        }

        size.x = math::Max(size.x, width);
        size.y += CellHeight(slot);
    }

    return size;
}

Box2<float> GraphInnerPinsElement::CellBox(const Slot& slot) const noexcept {
    const Array<GraphPinRowLayout>& rows =
        slot.pin.direction == PinDirection::Input ? layout_.inputs : layout_.outputs;
    if (slot.row >= rows.Size()) {
        return {};
    }

    const Box2<float>& inner = rows[slot.row].inner;
    const float height = CellHeight(slot);
    const float top = inner.min.y + height * static_cast<float>(slot.pin.component);
    return Box2<float>({inner.min.x, top}, {inner.max.x, top + height});
}

Box2<float> GraphInnerPinsElement::IconBoxOf(const Slot& slot) const noexcept {
    const Box2<float> cell = CellBox(slot);
    const Vec2 icon = style_.dataPinIconSize;
    const float left = slot.pin.direction == PinDirection::Input
                           ? cell.max.x - style_.innerWireSpace - icon.x
                           : cell.min.x + style_.innerWireSpace;
    const float top = cell.Center().y - icon.y * 0.5f;
    return Box2<float>({left, top}, {left + icon.x, top + icon.y});
}

Optional<Box2<float>> GraphInnerPinsElement::IconBox(const GraphInnerPinRef& pin) const noexcept {
    const Slot* slot = FindSlot(pin);
    return slot != nullptr ? Optional<Box2<float>>(IconBoxOf(*slot)) : Optional<Box2<float>>();
}

GraphPinValueEditor*
GraphInnerPinsElement::ValueEditor(const GraphInnerPinRef& pin) const noexcept {
    const Slot* slot = FindSlot(pin);
    return slot != nullptr ? slot->editor.Get() : nullptr;
}

Vec2 GraphInnerPinsElement::ComputeDesiredSize(float) const noexcept {
    // 자리는 노드 배치가 정한다(RowSize).
    return {};
}

Result<void> GraphInnerPinsElement::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    for (const Slot& slot : slots_) {
        const Box2<float> cell = CellBox(slot);
        const Box2<float> icon = IconBoxOf(slot);
        const bool isInput = slot.pin.direction == PinDirection::Input;
        if (auto placed = slot.cell->Arrange(InnerGeometry(geometry, cell)); !placed) {
            return placed;
        }

        // 바깥쪽부터 이름, 값, 그림이다. 출력은 그림, 이름, 값이다(UE와 같다).
        const float value = ValueWidth(slot);
        const float valueSpace = value > 0.0f ? value + style_.innerPinGap : 0.0f;
        const float middle = cell.Center().y;
        float nameWidth = 0.0f;
        if (slot.label) {
            const Vec2 size = slot.label->GetDesiredSize();
            nameWidth = size.x + style_.innerPinGap;
            const float left = isInput ? icon.min.x - valueSpace - style_.innerPinGap - size.x
                                       : icon.max.x + style_.innerPinGap;
            const Vec2 origin{left, middle - size.y * 0.5f};
            if (auto placed = slot.label->Arrange(
                    InnerGeometry(geometry, Box2<float>(origin, origin + size)));
                !placed) {
                return placed;
            }
        }

        if (slot.editor) {
            const Vec2 size{value, slot.editor->GetDesiredSize().y};
            const float left = isInput ? icon.min.x - style_.innerPinGap - value
                                       : icon.max.x + style_.innerPinGap + nameWidth;
            const Vec2 origin{left, middle - size.y * 0.5f};
            if (auto placed = slot.editor->Arrange(
                    InnerGeometry(geometry, Box2<float>(origin, origin + size)));
                !placed) {
                return placed;
            }
        }
    }

    return Result<void>::Success();
}

Optional<Vec2> GraphInnerPinsElement::ToLocal(Vec2 windowPoint) const noexcept {
    ui::AffineTransform2D inverse;
    return GetGeometry().render.TryInverse(inverse) ? Optional<Vec2>(inverse.Apply(windowPoint))
                                                    : Optional<Vec2>();
}

bool GraphInnerPinsElement::IsOnIcon(const GraphInnerPinRef& pin, Vec2 windowPoint) const noexcept {
    const Optional<Vec2> local = ToLocal(windowPoint);
    const Slot* slot = FindSlot(pin);
    return local && slot != nullptr && Covers(Grown(IconBoxOf(*slot), InnerPinSlack), *local);
}

const GraphInnerPinsElement::Slot*
GraphInnerPinsElement::DropTarget(Vec2 windowPoint) const noexcept {
    const Optional<Vec2> local = ToLocal(windowPoint);
    if (!local || !wireFrom_) {
        return nullptr;
    }

    for (const Slot& slot : slots_) {
        if (slot.pin.direction != wireFrom_->direction && Covers(CellBox(slot), *local)) {
            return &slot;
        }
    }

    return nullptr;
}

void GraphInnerPinsElement::BeginWire(const GraphInnerPinRef& pin, Vec2 windowPoint) noexcept {
    wireFrom_ = pin;
    MoveWire(windowPoint);
}

void GraphInnerPinsElement::MoveWire(Vec2 windowPoint) noexcept {
    if (const Optional<Vec2> local = ToLocal(windowPoint)) {
        wirePoint_ = *local;
    }

    const Slot* target = DropTarget(windowPoint);
    wireTo_ =
        target != nullptr ? Optional<GraphInnerPinRef>(target->pin) : Optional<GraphInnerPinRef>();
    InvalidatePaint();
}

void GraphInnerPinsElement::EndWire(Vec2 windowPoint) noexcept {
    const Slot* target = DropTarget(windowPoint);
    const Optional<GraphInnerPinRef> from = wireFrom_;
    const Optional<GraphInnerPinRef> to =
        target != nullptr ? Optional<GraphInnerPinRef>(target->pin) : Optional<GraphInnerPinRef>();
    CancelWire();
    if (!from || !to || host_ == nullptr) {
        return;
    }

    const bool isForward = from->direction == PinDirection::Input;
    const GraphInnerPinRef& input = isForward ? *from : *to;
    const GraphInnerPinRef& output = isForward ? *to : *from;
    const GraphInnerLink link{input.pin, input.component, output.pin, output.component};
    for (const GraphInnerLink& existing : content_.innerLinks) {
        if (existing == link) {
            return;
        }
    }

    host_->ConnectInnerPins(content_.node, link);
}

void GraphInnerPinsElement::CancelWire() noexcept {
    if (wireFrom_) {
        wireFrom_.Reset();
        wireTo_.Reset();
        InvalidatePaint();
    }
}

void GraphInnerPinsElement::Break(const GraphInnerPinRef& pin) noexcept {
    if (host_ != nullptr && IsLinked(pin)) {
        host_->BreakInnerPin(content_.node, pin);
    }
}

void GraphInnerPinsElement::OpenMenu(const GraphInnerPinRef& pin, Vec2 windowPoint,
                                     uint32 user) noexcept {
    if (host_ != nullptr) {
        host_->OpenInnerPinMenu(content_.node, pin, windowPoint, user);
    }
}

Result<void> GraphInnerPinsElement::PaintCell(const GraphInnerPinCell& cell, ui::PaintList& list,
                                              int32 layer) const noexcept {
    const Slot* slot = FindSlot(cell.Pin());
    const GraphNodePinContent* pin = slot != nullptr ? PinOf(*slot) : nullptr;
    if (pin == nullptr) {
        return Result<void>::Success();
    }

    const ui::Geometry& geometry = GetGeometry();
    const Box2<float> icon = IconBoxOf(*slot);
    const bool isEnd = (wireFrom_ && *wireFrom_ == slot->pin) || (wireTo_ && *wireTo_ == slot->pin);
    if (isEnd || (cell.IsHovered() && IsEditable() && !IsWiring())) {
        const Box2<float> box = Grown(icon, InnerPinSlack);
        const float radius = style_.pinCueRadius;
        if (auto painted = list.TryAddBrush(
                InnerGeometry(geometry, box),
                ui::Brush::RoundedBox(LinearColor{1, 1, 1, 1}, Vec4{radius, radius, radius, radius},
                                      LinearColor{0, 0, 0, 0}, 0.0f),
                isEnd ? style_.markedPinColor : style_.hoveredPinColor, layer);
            !painted) {
            return painted;
        }
    }

    LinearColor color = pin->color;
    color.a *= content_.disabled ? style_.disabledPinIconAlpha : 1.0f;
    ui::StyleBrush brush = ui::StyleBrush::SvgForeground(
        IsLinked(slot->pin) ? graph_icons::PinDataConnected : graph_icons::PinData, icon.Size());
    brush.fill = ui::ColorRef::Specified(color);
    return list.TryAddBrush(InnerGeometry(geometry, icon),
                            brush.Resolve(list.Theme(), list.ColorContext()),
                            LinearColor{1, 1, 1, 1}, layer);
}

Result<void> GraphInnerPinsElement::PaintWire(ui::PaintList& list, int32 layer, Vec2 start,
                                              Vec2 end, LinearColor color) const noexcept {
    color.a *= content_.disabled ? style_.disabledPinIconAlpha : 1.0f;
    const Vec2 reach{InnerWireReach, 0.0f};
    return list.TryAddSpline(GetGeometry(), ui::CubicSpline{start, start + reach, end - reach, end},
                             {.color = color, .thickness = GraphDataWireThickness}, layer);
}

Result<void> GraphInnerPinsElement::OnPaint(ui::PaintList& list, int32 layer) const noexcept {
    // 작게 보일 때는 연결선을 그리지 않는다(UE LowDetail).
    if (detail_ <= GraphDetail::Low) {
        return Result<void>::Success();
    }

    for (const GraphInnerLink& link : content_.innerLinks) {
        const Slot* input = FindSlot({link.input, PinDirection::Input, link.inputComponent});
        const Slot* output = FindSlot({link.output, PinDirection::Output, link.outputComponent});
        if (input == nullptr || output == nullptr) {
            continue;
        }

        const Box2<float> from = IconBoxOf(*input);
        const Box2<float> to = IconBoxOf(*output);
        if (auto painted = PaintWire(list, layer, {from.max.x, from.Center().y},
                                     {to.min.x, to.Center().y}, PinOf(*input)->color);
            !painted) {
            return painted;
        }
    }

    const Slot* from = wireFrom_ ? FindSlot(*wireFrom_) : nullptr;
    if (from == nullptr) {
        return Result<void>::Success();
    }

    const Box2<float> icon = IconBoxOf(*from);
    const bool isForward = from->pin.direction == PinDirection::Input;
    const Vec2 pinned{isForward ? icon.max.x : icon.min.x, icon.Center().y};
    return PaintWire(list, layer, isForward ? pinned : wirePoint_, isForward ? wirePoint_ : pinned,
                     PinOf(*from)->color);
}

} // namespace rocks::editor
