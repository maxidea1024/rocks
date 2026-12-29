#include "GraphArrowLayer.h"
#include "GraphConnectFeedback.h"
#include "GraphNodeLayer.h"
#include "GraphOverlayLayer.h"
#include "GraphPinPressRules.h"
#include "GraphViewIcons.h"
#include "GraphViewLog.h"
#include "GraphWireLayer.h"

#include <Core/Diagnostics/Log.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphNodeElement.h>
#include <Localization/Loc.h>
#include <NodeGraphTools/GraphBreakLinks.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Popups/ToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

// 캔버스의 연결 drag다(Docs/Design/NodeGraph 11.4절 NG5d1·NG5d2 — UE SGraphPin::OnPinMouseDown·
// FDragConnection·SGraphPanel 미리보기 선·연결선 누름). GraphCanvas.cpp·GraphCanvasGestures.cpp에서
// 나눈 함수들.

namespace rocks::editor {

namespace {

// 피드백 줄의 아이콘과 문구 사이 간격이다(패널 px).
constexpr float GraphConnectFeedbackIconGap = 6.0f;
// 피드백 줄 사이 간격이다(패널 px).
constexpr float GraphConnectFeedbackRowGap = 4.0f;

nodegraph::ConnectEnd ConnectEndOf(const GraphPinRef& pin) noexcept {
    return nodegraph::ConnectEnd{nodegraph::PinRef{pin.node, pin.pin}, pin.direction};
}

ui::StyleBrush ConnectIconBrush(GraphConnectIcon icon) noexcept {
    switch (icon) {
    case GraphConnectIcon::Allowed:
        return ui::StyleBrush::Svg(ui::icons::Success, ui::icons::Icon16,
                                   ui::ThemeSlot::AccentGreen);
    case GraphConnectIcon::Conversion:
        return ui::StyleBrush::Svg(graph_icons::ConnectConversion, ui::icons::Icon16,
                                   ui::ThemeSlot::AccentBlue);
    case GraphConnectIcon::PlaceNode:
        return ui::StyleBrush::SvgForeground(graph_icons::PlaceNode, ui::icons::Icon16);
    case GraphConnectIcon::Denied:
        break;
    }

    return ui::StyleBrush::Svg(ui::icons::Error, ui::icons::Icon16, ui::ThemeSlot::AccentRed);
}

Text CreatePinLinkTitle() noexcept {
    return Text(Loc("GraphView.CreatePinLink", "Create Pin Link"));
}

// 간선의 건너편 핀이다(pin이 입력이면 출력 끝, 출력이면 입력 끝).
GraphPinRef OppositeConnectPin(const nodegraph::GraphEdge& edge,
                               nodegraph::PinDirection direction) noexcept {
    return direction == nodegraph::PinDirection::Input
               ? GraphPinRef{edge.fromNode, edge.fromPin, nodegraph::PinDirection::Output}
               : GraphPinRef{edge.toNode, edge.toPin, nodegraph::PinDirection::Input};
}

// 간선이 핀(노드·키·방향)에 닿는지다.
bool EdgeTouchesConnectPin(const nodegraph::GraphEdge& edge, const GraphPinRef& pin) noexcept {
    return pin.direction == nodegraph::PinDirection::Input
               ? edge.toNode == pin.node && edge.toPin == pin.pin
               : edge.fromNode == pin.node && edge.fromPin == pin.pin;
}

} // namespace

void GraphCanvas::SetOnConnectionDrop(ConnectionDropHandler&& handler) noexcept {
    onConnectionDrop_ = Move(handler);
    // 대상이 없을 때의 "새 노드" 줄이 처리기 유무로 바뀐다.
    if (leftGesture_ == LeftGesture::Connect) {
        UpdateConnectTarget(connectTarget_, true);
    }
}

Text GraphCanvas::ConnectFeedbackText(usize index) const noexcept {
    if (index >= connectMessages_.Size()) {
        return Text();
    }

    return index < connectTexts_.Size() ? connectTexts_[index].Clone() : Text();
}

bool GraphCanvas::IsPinDimmed(const GraphPinRef& pin) const noexcept {
    const PinSlot slot = FindPinSlot(pin);
    return slot.node != nullptr && slot.node->PinDimmed(pin.direction, slot.index);
}

usize GraphCanvas::PreviewWireCount() const noexcept {
    return wireLayer_.Get() != nullptr ? wireLayer_->PreviewWireCount() : 0;
}

Optional<GraphPreviewWire> GraphCanvas::PreviewWireAt(usize index) const noexcept {
    if (wireLayer_.Get() == nullptr || index >= wireLayer_->PreviewWireCount()) {
        return {};
    }

    return wireLayer_->PreviewWireAt(index);
}

bool GraphCanvas::IsConnectStart(const GraphPinRef& pin) const noexcept {
    for (const GraphPinRef& start : connectPins_) {
        if (start == pin) {
            return true;
        }
    }

    return false;
}

ui::PointerReply GraphCanvas::PressPin(const ui::PointerEvent& event, const GraphPinRef& pin,
                                       Vec2 local) noexcept {
    const bool readOnly = IsReadOnly();
    const GraphPointerModifiers modifiers{ControlDown(event.userId), ShiftDown(event.userId),
                                          AltDown(event.userId)};
    Array<nodegraph::GraphEdge> edges(allocator_);
    // 수식키가 있을 때만 간선을 본다(수식키 없는 누름은 간선과 상관없이 연결 drag다).
    if (!readOnly && (modifiers.control || modifiers.shift || modifiers.alt)) {
        if (auto collected = CollectPinEdges(pin, edges); !collected) {
            Log::Warning(LogGraphView, "A graph canvas could not read the links of a pin ({Error})",
                         ErrorCodeName(collected.Error()));
            return {.handled = true};
        }
    }

    const GraphPinPress press = PinPressFor(modifiers, !edges.IsEmpty(), readOnly);
    if (press == GraphPinPress::Ignore) {
        return {.handled = true};
    }

    if (press == GraphPinPress::BreakLinks) {
        // UE BreakPinLinks — 누를 때 끊고 drag하지 않는다.
        BreakEdges(edges.View(), Text(Loc("GraphView.BreakPinLinks", "Break Pin Links")));
        return {.handled = true};
    }

    RecordPress(event);
    if (press == GraphPinPress::Mark) {
        // 떼면 표시하고 끌면 연결을 복사한다(11.4.15절 GD-V129).
        pressPin_ = pin;
        leftGesture_ = LeftGesture::PinMark;
        return {.handled = true, .capture = true};
    }

    if (press == GraphPinPress::Connect) {
        const GraphPinRef pins[] = {pin};
        const ui::PointerReply reply = BeginConnect(Span<const GraphPinRef>(pins), pin, local);
        if (leftGesture_ == LeftGesture::Connect && RerouteDot(pin.node) != nullptr) {
            connectReroute_ = pin.node;
            connectOrigin_ = view_.PanelToGraph(local);
        }

        return reply;
    }

    // 옮기기는 간선의 건너편 핀들에서 끈다(UE 448–513행).
    Array<GraphPinRef> others(allocator_);
    if (auto collected = CollectOppositePins(edges.View(), pin.direction, others); !collected) {
        Log::Warning(LogGraphView, "A graph canvas could not start a pin connection ({Error})",
                     ErrorCodeName(collected.Error()));
        return {.handled = true};
    }

    return StartConnectMove(edges.View(), others.View(), pin,
                            Text(Loc("GraphView.MovePinLinks", "Move Pin Links")), local);
}

Result<void> GraphCanvas::CollectOppositePins(Span<const nodegraph::GraphEdge> edges,
                                              nodegraph::PinDirection direction,
                                              Array<GraphPinRef>& out) noexcept {
    out.Clear();
    for (const nodegraph::GraphEdge& edge : edges) {
        const GraphPinRef other = OppositeConnectPin(edge, direction);
        bool seen = false;
        for (const GraphPinRef& kept : out) {
            seen = seen || kept == other;
        }

        if (seen) {
            continue;
        }

        if (auto pushed = out.TryPushBack(other); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Optional<ui::PointerReply> GraphCanvas::PressWire(const ui::PointerEvent& event,
                                                  const GraphHit& hit, Vec2 local) noexcept {
    const bool readOnly = IsReadOnly();
    const GraphPointerModifiers modifiers{ControlDown(event.userId), ShiftDown(event.userId),
                                          AltDown(event.userId)};
    const GraphWirePress press = WirePressFor(modifiers, readOnly);
    if (press == GraphWirePress::Marquee) {
        return {};
    }

    if (press == GraphWirePress::Slice) {
        return BeginSlice(event, hit, local);
    }

    const nodegraph::GraphEdge edges[] = {hit.edge};

    // 커서에 가까운 끝(hit.direction)을 떼고 그 건너편 끝 핀에서 끈다(UE
    // OnMouseDownDisconnectClosestPinFromWire).
    const GraphPinRef pins[] = {OppositeConnectPin(hit.edge, hit.direction)};
    RecordPress(event);
    return StartConnectMove(Span<const nodegraph::GraphEdge>(edges), Span<const GraphPinRef>(pins),
                            {}, Text(Loc("GraphView.MovePinLink", "Move Pin Link")), local);
}

Result<void> GraphCanvas::CollectPinEdges(const GraphPinRef& pin,
                                          Array<nodegraph::GraphEdge>& out) noexcept {
    out.Clear();
    if (model_.Get() == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto read = model_->Read();
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    const nodegraph::Graph* graph = read.Value().View().FindGraph(graph_);
    if (graph == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    for (const nodegraph::GraphEdge& edge : graph->edges) {
        if (!EdgeTouchesConnectPin(edge, pin)) {
            continue;
        }

        if (auto pushed = out.TryPushBack(edge); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

bool GraphCanvas::BuildLinkBreaks(Span<const nodegraph::GraphEdge> edges,
                                  nodegraph::GraphCommandList& list) noexcept {
    auto read = model_->Read();
    if (!read) {
        Log::Warning(LogGraphView,
                     "A graph canvas could not read its model to break links ({Error})",
                     ErrorCodeName(read.Error()));
        return false;
    }

    if (auto built = nodegraph::BuildBreakLinkCommands(read.Value().View(), graph_, edges, list);
        !built) {
        Log::Warning(LogGraphView, "A graph canvas could not build a link break ({Error})",
                     ErrorCodeName(built.Error()));
        return false;
    }

    return true;
}

bool GraphCanvas::MoveKeepsLinkEnds(const SharedPtr<GraphViewModel>& model,
                                    Span<const Guid> nodes) noexcept {
    if (nodes.IsEmpty()) {
        return true;
    }

    auto read = model->Read();
    if (!read) {
        Log::Warning(LogGraphView,
                     "A graph canvas could not read its model to finish a link move ({Error})",
                     ErrorCodeName(read.Error()));
        return false;
    }

    const nodegraph::GraphReadView view = read.Value().View();
    for (const Guid& node : nodes) {
        if (!nodegraph::HasLinksAtBothEnds(view, graph_, node)) {
            return false;
        }
    }

    return true;
}

void GraphCanvas::BreakEdges(Span<const nodegraph::GraphEdge> edges, const Text& title) noexcept {
    if (model_.Get() == nullptr || edges.IsEmpty()) {
        return;
    }

    nodegraph::GraphCommandList list(allocator_);
    if (!BuildLinkBreaks(edges, list)) {
        return;
    }

    // Execute가 캔버스 모델을 바꿀 수 있어 지역으로 쥔다.
    const SharedPtr<GraphViewModel> model = model_;
    const GraphEditResult broken = model->Execute(list, title);
    if (!broken.IsSuccess()) {
        Log::Warning(LogGraphView,
                     "A graph canvas could not break pin links ({Error}, issue {Issue})",
                     ErrorCodeName(broken.error), static_cast<uint32>(broken.issue));
    }
}

ui::PointerReply GraphCanvas::StartConnectMove(Span<const nodegraph::GraphEdge> edges,
                                               Span<const GraphPinRef> pins,
                                               const Optional<GraphPinRef>& target,
                                               const Text& title, Vec2 local) noexcept {
    const SharedPtr<GraphViewModel> model = model_;
    if (model.Get() == nullptr) {
        return {.handled = true};
    }

    // 끊으면 한쪽 끝을 잃는 노드(상태 기계의 전이)다. 놓을 때 끝이 채워지지 않으면 옮기기를
    // 되돌린다 (NodeGraph 10.2절).
    Array<Guid> losing(allocator_);
    {
        auto read = model->Read();
        auto collected =
            read ? nodegraph::CollectNodesLosingEnds(read.Value().View(), graph_, edges, losing)
                 : Result<void>::Failure(read.Error());
        if (!collected) {
            Log::Warning(LogGraphView, "A graph canvas could not check a link move ({Error})",
                         ErrorCodeName(collected.Error()));
            return {.handled = true};
        }
    }

    nodegraph::GraphCommandList list(allocator_);
    for (const nodegraph::GraphEdge& edge : edges) {
        if (auto added = list.Disconnect(graph_, edge); !added) {
            Log::Warning(LogGraphView, "A graph canvas could not build a link move ({Error})",
                         ErrorCodeName(added.Error()));
            return {.handled = true};
        }
    }

    // 누를 때 bracket을 열고 끊는다(GD-V41 — 놓으면 잇기와 함께 undo 하나, 취소하면 되돌림).
    const GraphEditResult begun = model->BeginInteraction(title, this);
    if (!begun.IsSuccess()) {
        Log::Warning(LogGraphView,
                     "A graph canvas could not open a pin link move ({Error}, issue {Issue})",
                     ErrorCodeName(begun.error), static_cast<uint32>(begun.issue));
        return {.handled = true};
    }

    const GraphEditResult broken = model->UpdateInteraction(this, list);
    if (!broken.IsSuccess()) {
        Log::Warning(LogGraphView,
                     "A graph canvas could not break the links it moves ({Error}, issue {Issue})",
                     ErrorCodeName(broken.error), static_cast<uint32>(broken.issue));
        (void)CloseConnectMove(model, false);
        return {.handled = true};
    }

    // 끊기 통지 처리기가 캔버스 모델을 바꿨으면 그 모델에서 끌 수 없다 — 끊은 것을 되돌린다.
    if (model_.Get() != model.Get()) {
        Log::Warning(LogGraphView,
                     "A graph canvas model changed while it broke the links it moves; the move is "
                     "cancelled");
        (void)CloseConnectMove(model, false);
        return {.handled = true};
    }

    const ui::PointerReply reply = BeginConnect(pins, target, local);
    if (leftGesture_ != LeftGesture::Connect) {
        // 연결 drag를 시작하지 못했다(원인 로그는 BeginConnect) — 끊은 것을 되돌린다.
        (void)CloseConnectMove(model, false);
        return reply;
    }

    connectMove_ = true;
    connectMovePin_ = target;
    connectMoveNodes_ = Move(losing);
    // 끊기 통지는 연결 drag 앞이라 표지를 세우지 않았다 — 끊기로 핀 목록이 바뀌어(고아 핀 정리·
    // 간선을 보는 동적 핀) 시작 핀이 사라졌을 수 있어 다음 배치에서 다시 본다.
    connectStale_ = true;
    InvalidateArrangement();
    return reply;
}

bool GraphCanvas::CloseConnectMove(const SharedPtr<GraphViewModel>& model, bool commit) noexcept {
    if (model.Get() == nullptr || model->InteractionOwner() != this) {
        // 밖에서(셸·모델 닫힘) bracket이 닫혔다 — 끊은 것은 이미 되돌려졌다.
        Log::Info(LogGraphView,
                  "A graph canvas pin link move lost its interaction before it ended; nothing "
                  "changes");
        return false;
    }

    if (commit) {
        const GraphEditResult committed = model->CommitInteraction(this);
        if (committed.IsSuccess()) {
            return true;
        }

        Log::Warning(LogGraphView,
                     "A graph canvas could not commit its pin link move ({Error}, issue {Issue}); "
                     "cancelling it",
                     ErrorCodeName(committed.error), static_cast<uint32>(committed.issue));
        // 실패한 commit이 bracket을 열어 두면 되돌린다(열린 채 두면 모델이 계속 Busy다).
        if (model->InteractionOwner() != this) {
            return false;
        }
    }

    const GraphEditResult cancelled = model->CancelInteraction(this);
    if (!cancelled.IsSuccess()) {
        Log::Error(LogGraphView,
                   "A graph canvas could not cancel its pin link move ({Error}, issue {Issue})",
                   ErrorCodeName(cancelled.error), static_cast<uint32>(cancelled.issue));
    }

    return false;
}

ui::PointerReply GraphCanvas::BeginConnect(Span<const GraphPinRef> pins,
                                           const Optional<GraphPinRef>& target,
                                           Vec2 local) noexcept {
    connectPins_.Clear();
    if (auto appended = connectPins_.TryAppend(pins); !appended || connectPins_.IsEmpty()) {
        Log::Warning(LogGraphView, "A graph canvas could not start a pin connection ({Error})",
                     ErrorCodeName(appended ? ErrorCode::InvalidArgument : appended.Error()));
        connectPins_.Clear();
        return {.handled = true};
    }

    leftGesture_ = LeftGesture::Connect;
    connectCursor_ = local;
    connectStale_ = false;
    connectRefused_ = false;
    connectCheckWarned_ = false;
    connectFeedbackWarned_ = false;
    // 끄는 동안은 hover 강조를 쓰지 않는다(미리보기 선과 흐림이 대신 알린다).
    SetHover({}, {});
    ApplyAllConnectDims();
    // 처음 대상은 누른 핀이다(시작 핀 자신이면 판정 없음 — 피드백 없음, 옮기기·복사는 누른 핀
    // 판정, 연결선 누름은 대상 없음).
    UpdateConnectTarget(target, true);
    InvalidateArrangement();
    InvalidatePaint();
    return {.handled = true, .capture = true};
}

void GraphCanvas::MoveConnect(Vec2 local) noexcept {
    connectCursor_ = local;
    const GraphHit hit = HitTestGraph(local);
    const bool restarted = UpdateRerouteStart(local, hit);
    if (restarted) {
        ApplyAllConnectDims();
    }

    const bool refused = RefusesConnect(hit);
    const bool changed = refused != connectRefused_;
    connectRefused_ = refused;
    UpdateConnectTarget(ResolveConnectTarget(hit), restarted || changed);
    // 미리보기 선 끝과 피드백 자리는 배치가 정한다.
    InvalidateArrangement();
    InvalidatePaint();
}

Result<nodegraph::ConnectCheck> GraphCanvas::CheckConnectPins(const nodegraph::GraphReadView& view,
                                                              const GraphPinRef& start,
                                                              const GraphPinRef& other) noexcept {
    return nodegraph::CheckConnection(view, graph_, ConnectEndOf(start), ConnectEndOf(other),
                                      allocator_);
}

void GraphCanvas::UpdateConnectTarget(const Optional<GraphPinRef>& target, bool force) noexcept {
    if (!force && target == connectTarget_) {
        return;
    }

    connectTarget_ = target;
    UpdatePinCues(false);
    BuildFeedback(connectPins_.View(), target);
}

void GraphCanvas::BuildFeedback(Span<const GraphPinRef> starts,
                                const Optional<GraphPinRef>& target) noexcept {
    connectChecks_.Clear();
    const bool placesNode = CanPlaceNode() && !connectRefused_;
    Array<GraphConnectLine> lines(allocator_);
    Result<void> built = Result<void>::Success();
    // 도메인 거부 사유는 읽기 안에서 schema로 푼다(GD-V50 — 읽지 못하면 근사 문구).
    bool builtInRead = false;
    if (target && model_.Get() != nullptr) {
        auto read = model_->Read();
        if (!read) {
            if (!connectCheckWarned_) {
                connectCheckWarned_ = true;
                Log::Warning(LogGraphView,
                             "A graph canvas could not read its model to check a connection "
                             "({Error})",
                             ErrorCodeName(read.Error()));
            }
        } else {
            const nodegraph::GraphReadView view = read.Value().View();
            for (const GraphPinRef& start : starts) {
                // 시작 핀 자신은 판정하지 않는다(UE FDragConnection::HoverTargetChanged).
                if (start == *target) {
                    continue;
                }

                auto check = CheckConnectPins(view, start, *target);
                if (!check) {
                    if (!connectCheckWarned_) {
                        connectCheckWarned_ = true;
                        Log::Warning(LogGraphView,
                                     "A graph canvas could not check a pin connection ({Error})",
                                     ErrorCodeName(check.Error()));
                    }

                    continue;
                }

                if (auto pushed = connectChecks_.TryPushBack(check.Value()); !pushed) {
                    Log::Warning(LogGraphView,
                                 "A graph canvas could not keep a pin connection check ({Error})",
                                 ErrorCodeName(pushed.Error()));
                    break;
                }
            }

            const nodegraph::GraphSchema* schema =
                read.Value().Registry().FindSchema(read.Value().Document().domain);
            built = BuildConnectFeedback(connectChecks_.View(), true, placesNode, schema, lines);
            builtInRead = true;
        }
    }

    if (!builtInRead) {
        built = BuildConnectFeedback(connectChecks_.View(), static_cast<bool>(target), placesNode,
                                     nullptr, lines);
    }

    if (!built) {
        Log::Warning(LogGraphView,
                     "A graph canvas could not build its connection feedback ({Error})",
                     ErrorCodeName(built.Error()));
    }

    ShowConnectLines(lines);
}

void GraphCanvas::ShowConnectLines(Array<GraphConnectLine>& lines) noexcept {
    connectMessages_.Clear();
    connectTexts_.Clear();
    const bool reserved =
        connectMessages_.TryReserve(lines.Size()) && connectTexts_.TryReserve(lines.Size());
    if (!reserved) {
        Log::Warning(LogGraphView,
                     "A graph canvas could not keep its connection feedback (OutOfMemory)");
        connectMessages_.Clear();
        connectTexts_.Clear();
    } else {
        for (GraphConnectLine& line : lines) {
            (void)connectMessages_.TryPushBack(static_cast<uint8>(line.message));
            (void)connectTexts_.TryPushBack(Move(line.text));
        }
    }

    RebuildConnectFeedback();
}

void GraphCanvas::RebuildConnectFeedback() noexcept {
    if (overlayLayer_.Get() == nullptr) {
        return;
    }

    if (connectMessages_.IsEmpty()) {
        (void)overlayLayer_->SetFeedback({});
        return;
    }

    // 툴팁 한 모양(활성 테마 "ToolTip") 안에 줄마다 아이콘 16과 문구다(GD-V28).
    auto build = [this]() noexcept -> Result<SharedPtr<ui::Element>> {
        auto column = SharedPtr<ui::StackPanel>::TryMake(allocator_, allocator_,
                                                         ui::StackDirection::Vertical);
        if (!column) {
            return Result<SharedPtr<ui::Element>>::Failure(column.Error());
        }

        if (auto spaced = column.Value()->SetSpacing(GraphConnectFeedbackRowGap); !spaced) {
            return Result<SharedPtr<ui::Element>>::Failure(spaced.Error());
        }

        const float textSize = ui::ToolTipTextSize(*this);
        for (usize index = 0; index < connectMessages_.Size(); ++index) {
            const auto message = static_cast<GraphConnectMessage>(connectMessages_[index]);
            auto row = SharedPtr<ui::StackPanel>::TryMake(allocator_, allocator_,
                                                          ui::StackDirection::Horizontal);
            auto icon = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
            if (!row || !icon) {
                return Result<SharedPtr<ui::Element>>::Failure(!row ? row.Error() : icon.Error());
            }

            if (auto brushed =
                    icon.Value()->SetStyleBrush(ConnectIconBrush(ConnectMessageIcon(message)));
                !brushed) {
                return Result<SharedPtr<ui::Element>>::Failure(brushed.Error());
            }

            icon.Value()->SetDesiredSize(ui::icons::Icon16);
            auto label = ui::MakePlainLabel(allocator_, shaper_, connectTexts_[index], textSize);
            if (!label) {
                return Result<SharedPtr<ui::Element>>::Failure(label.Error());
            }

            ui::StackSlot iconSlot;
            iconSlot.alignment = ui::StackAlignment::Center;
            ui::StackSlot labelSlot;
            labelSlot.alignment = ui::StackAlignment::Center;
            labelSlot.before = GraphConnectFeedbackIconGap;
            Result<void> added = row.Value()->TryAddSlot(icon.Value(), iconSlot);
            if (added) {
                added = row.Value()->TryAddSlot(label.Value(), labelSlot);
            }

            if (added) {
                added = column.Value()->TryAddChild(row.Value());
            }

            if (!added) {
                return Result<SharedPtr<ui::Element>>::Failure(added.Error());
            }
        }

        auto tip = SharedPtr<ui::ToolTip>::TryMake(allocator_, allocator_);
        if (!tip) {
            return Result<SharedPtr<ui::Element>>::Failure(tip.Error());
        }

        if (auto constructed = tip.Value()->Construct({.content = column.Value()}); !constructed) {
            return Result<SharedPtr<ui::Element>>::Failure(constructed.Error());
        }

        tip.Value()->SetVisibility(ui::Visibility::HitTestInvisible);
        return Result<SharedPtr<ui::Element>>::Success(tip.Value());
    };

    auto box = build();
    Result<void> placed =
        box ? overlayLayer_->SetFeedback(box.Value()) : Result<void>::Failure(box.Error());
    if (!placed) {
        (void)overlayLayer_->SetFeedback({});
        if (!connectFeedbackWarned_) {
            connectFeedbackWarned_ = true;
            Log::Warning(LogGraphView,
                         "A graph canvas could not show its connection feedback ({Error}); the "
                         "drag continues without it",
                         ErrorCodeName(placed.Error()));
        }
    }
}

bool GraphCanvas::AcceptsConnect(const nodegraph::GraphReadView& view,
                                 const GraphPinRef& pin) noexcept {
    // 놓으면 이을 수 있는 것만 잇는다(UE는 시작 핀 하나라도 막으면 흐린다, 개선).
    for (const GraphPinRef& start : connectPins_) {
        auto check = CheckConnectPins(view, start, pin);
        if (!check) {
            if (!connectCheckWarned_) {
                connectCheckWarned_ = true;
                Log::Warning(LogGraphView,
                             "A graph canvas could not check a pin connection ({Error})",
                             ErrorCodeName(check.Error()));
            }

            return true;
        }

        if (check.Value().Allowed()) {
            return true;
        }
    }

    return false;
}

void GraphCanvas::ApplyConnectDims(const nodegraph::GraphReadView& view,
                                   GraphNodeElement& element) noexcept {
    element.ClearPinDimming();
    if (connectPins_.IsEmpty()) {
        return;
    }

    const GraphNodeContent& content = element.Content();
    if (content.form != GraphNodeForm::Box) {
        // 핀의 그림이 없다. 테두리 노드는 노드를 통째로 흐리게 하고, 연결 노드는 대상이 아니다.
        if (content.form == GraphNodeForm::Border) {
            ApplyBorderDim(view, element);
        }

        return;
    }

    const nodegraph::PinDirection directions[] = {nodegraph::PinDirection::Input,
                                                  nodegraph::PinDirection::Output};
    for (const nodegraph::PinDirection direction : directions) {
        const Array<GraphNodePinContent>& pins =
            direction == nodegraph::PinDirection::Input ? content.inputs : content.outputs;
        for (usize index = 0; index < pins.Size(); ++index) {
            const GraphPinRef pin{content.node, pins[index].key, direction};
            if (IsConnectStart(pin)) {
                continue;
            }

            if (!AcceptsConnect(view, pin)) {
                element.SetPinDimmed(direction, index, true);
            }
        }
    }
}

void GraphCanvas::ApplyAllConnectDims() noexcept {
    // 앞서 정한 것을 모두 낡게 한다. 0은 아직 정하지 않은 노드의 값이라 건너뛴다.
    ++connectDimEpoch_;
    if (connectDimEpoch_ == 0) {
        ++connectDimEpoch_;
    }

    // 화면에 있는 노드는 지금, 나중에 들어오는 노드는 배치에서 정한다.
    ApplyVisibleConnectDims();
    InvalidateArrangement();
}

void GraphCanvas::ApplyVisibleConnectDims() noexcept {
    if (leftGesture_ != LeftGesture::Connect || model_.Get() == nullptr ||
        nodeLayer_.Get() == nullptr) {
        return;
    }

    // 정할 노드가 있을 때만 모델을 읽는다.
    Array<Guid> pending(allocator_);
    Result<void> collected = Result<void>::Success();
    for (const SharedPtr<ui::Element>& child : nodeLayer_->VisibleNodes()) {
        const Guid id = static_cast<const GraphNodeElement&>(*child).Content().node;
        const NodeEntry* entry = nodes_.Find(id);
        if (entry != nullptr && entry->dimEpoch != connectDimEpoch_) {
            collected = pending.TryPushBack(id);
            if (!collected) {
                break;
            }
        }
    }

    if (collected && pending.IsEmpty()) {
        return;
    }

    if (collected) {
        // 놓을 때 지울 노드를 먼저 담는다.
        collected = connectDimmed_.TryReserve(connectDimmed_.Size() + pending.Size());
    }

    // 배치마다 불리므로 경고는 끌기마다 한 번이다.
    if (!collected) {
        if (!connectCheckWarned_) {
            connectCheckWarned_ = true;
            Log::Warning(LogGraphView, "A graph canvas could not dim pins ({Error})",
                         ErrorCodeName(collected.Error()));
        }

        return;
    }

    auto read = model_->Read();
    if (!read) {
        if (!connectCheckWarned_) {
            connectCheckWarned_ = true;
            Log::Warning(LogGraphView,
                         "A graph canvas could not read its model to dim pins ({Error})",
                         ErrorCodeName(read.Error()));
        }

        return;
    }

    const nodegraph::GraphReadView view = read.Value().View();
    for (const Guid& id : pending) {
        NodeEntry& entry = *nodes_.Find(id);
        if (entry.dimEpoch == 0) {
            (void)connectDimmed_.TryPushBack(id);
        }

        entry.dimEpoch = connectDimEpoch_;
        ApplyConnectDims(view, *entry.element);
        (void)entry.element->SetRenderOpacity(NodeOpacity(*entry.element));
    }
}

void GraphCanvas::DiscardConnect() noexcept {
    // 놓기가 닫지 않은 옮기기 bracket은 되돌린다(Esc·capture 상실·SetModel·시작 핀 사라짐 —
    // GD-V42).
    if (connectMove_) {
        connectMove_ = false;
        (void)CloseConnectMove(model_, false);
    }

    connectMovePin_.Reset();
    connectMoveNodes_.Clear();
    connectReroute_.Reset();

    const bool had = !connectPins_.IsEmpty() || connectTarget_ || !connectMessages_.IsEmpty();
    connectPins_.Clear();
    connectTarget_.Reset();
    connectChecks_.Clear();
    connectMessages_.Clear();
    connectTexts_.Clear();
    connectStale_ = false;
    connectRefused_ = false;
    if (markTarget_) {
        // 핀 표시의 판정 상자도 함께 사라지므로 핀 툴팁을 되돌린다.
        markTarget_.Reset();
        UpdateToolTip();
    }

    if (!had) {
        return;
    }

    UpdatePinCues(false);
    for (const Guid& id : connectDimmed_) {
        if (NodeEntry* entry = nodes_.Find(id)) {
            entry->element->ClearPinDimming();
            (void)entry->element->SetRenderOpacity(NodeOpacity(*entry->element));
            entry->dimEpoch = 0;
        }
    }

    connectDimmed_.Clear();
    if (wireLayer_.Get() != nullptr) {
        (void)wireLayer_->SetPreviewWires({});
    }

    if (arrowLayer_.Get() != nullptr) {
        (void)arrowLayer_->SetPreviews({});
    }

    if (overlayLayer_.Get() != nullptr) {
        (void)overlayLayer_->SetFeedback({});
    }
}

void GraphCanvas::EndConnect(Vec2 local) noexcept {
    connectCursor_ = local;
    // 옮기기 bracket은 여기서 직접 닫는다(ResetLeftGesture가 되돌리지 않게 표지를 먼저 내린다).
    const bool moving = connectMove_;
    const Optional<GraphPinRef> movedFrom = connectMovePin_;
    const Array<Guid> movedNodes = Move(connectMoveNodes_);
    connectMoveNodes_ = Array<Guid>(allocator_);
    connectMove_ = false;
    // 처리기·Execute가 캔버스의 모델을 바꿀 수 있어 지역으로 쥔다(처리기 자신을 바꾸는 것은
    // Delegate 계약상 Fatal이다).
    const SharedPtr<GraphViewModel> model = model_;
    if (moving && (model.Get() == nullptr || model->InteractionOwner() != this)) {
        Log::Info(LogGraphView,
                  "A graph canvas pin link move was cancelled outside the canvas; the drop is "
                  "ignored");
        ResetLeftGesture();
        return;
    }

    const auto finishMove = [&](bool commit) noexcept {
        if (moving) {
            (void)CloseConnectMove(model, commit);
        }
    };

    const GraphHit hit = HitTestGraph(local);
    (void)UpdateRerouteStart(local, hit);
    const Optional<GraphPinRef> dropped = ResolveConnectTarget(hit);
    // 시작 핀은 상태를 비운 뒤에도 쓰므로 복사한다(처리기·명령이 캔버스를 바꿀 수 있다).
    Array<GraphPinRef> pins(allocator_);
    if (auto copied = pins.TryAppend(connectPins_.View()); !copied) {
        Log::Warning(LogGraphView, "A graph canvas could not finish a pin connection ({Error})",
                     ErrorCodeName(copied.Error()));
        ResetLeftGesture();
        finishMove(false);
        return;
    }

    if (!dropped) {
        // 핀 밖이다: drop 처리기가 있으면 처리기, 없으면 끈 핀으로 노드 생성 메뉴다(NG5e).
        // 옮기기는 끊기를 commit한 뒤 부른다(GD-V41 — UE도 끊긴 뒤 메뉴).
        const Vec2 graphPoint = view_.PanelToGraph(local);
        const bool stale = connectStale_;
        const bool refused = RefusesConnect(hit);
        ResetLeftGesture();
        if (refused) {
            // 이을 핀이 없는 노드 위다. 빈 곳이 아니므로 메뉴도 끊기도 없다(GD-V168).
            finishMove(false);
            return;
        }

        if (moving && !MoveKeepsLinkEnds(model, movedNodes.View())) {
            Log::Info(LogGraphView,
                      "A graph canvas pin link move ended away from a pin; the node needs both "
                      "ends, so the move is cancelled");
            (void)CloseConnectMove(model, false);
            return;
        }

        // commit이 실패해 되돌렸으면 메뉴를 띄우지 않는다(원래 간선 + 새 연결이 되지 않게).
        if (moving && !CloseConnectMove(model, true)) {
            Log::Info(LogGraphView,
                      "A graph canvas pin link move did not commit; the drop is ignored");
            return;
        }

        if (!CanPlaceNode()) {
            return;
        }

        // 바깥 변경 뒤 아직 배치하지 않았으면 사라진 시작 핀을 모델로 거른다.
        if (stale && !KeepLiveConnectPins(model, pins)) {
            return;
        }

        // 처리기가 있으면 그것(호스트 대체), 없으면 노드 생성 메뉴다(11.4.7절 GD-V49).
        if (onConnectionDrop_.IsBound()) {
            onConnectionDrop_.Execute(graphPoint, pins.View());
            return;
        }

        (void)OpenActionMenu(graphPoint, pins.View(), pressUser_);
        return;
    }

    const GraphPinRef target = *dropped;
    nodegraph::GraphCommandList list(allocator_);
    usize connections = 0;
    bool checkFailed = false;
    if (model.Get() != nullptr) {
        auto read = model->Read();
        if (!read) {
            Log::Warning(LogGraphView,
                         "A graph canvas could not read its model to connect pins ({Error})",
                         ErrorCodeName(read.Error()));
            ResetLeftGesture();
            finishMove(false);
            return;
        }

        // 놓는 순간 다시 판정한다(끄는 동안의 판정은 표시용이다).
        const nodegraph::GraphReadView view = read.Value().View();
        for (const GraphPinRef& start : pins) {
            if (start == target) {
                continue;
            }

            auto check = CheckConnectPins(view, start, target);
            if (!check) {
                Log::Warning(LogGraphView,
                             "A graph canvas could not check a pin connection ({Error})",
                             ErrorCodeName(check.Error()));
                checkFailed = true;
                continue;
            }

            if (!check.Value().Allowed()) {
                continue;
            }

            if (auto added = list.Connect(graph_, check.Value().edge); !added) {
                Log::Warning(LogGraphView,
                             "A graph canvas could not build a pin connection ({Error})",
                             ErrorCodeName(added.Error()));
                ResetLeftGesture();
                finishMove(false);
                return;
            }

            ++connections;
        }
    }

    ResetLeftGesture();
    if (moving) {
        // 판정 오류는 거부와 다르다 — 고른 것은 옮기기라 끊기만 남기지 않고 되돌린다(GD-V41).
        if (checkFailed) {
            Log::Info(LogGraphView,
                      "A graph canvas pin link move could not check its drop; the move is "
                      "cancelled");
            (void)CloseConnectMove(model, false);
            return;
        }

        // 누른 핀에 그대로 놓아 모두 다시 이으면 바뀐 것이 없다 — undo를 남기지 않는다(GD-V41).
        if (movedFrom && target == *movedFrom && connections == pins.Size()) {
            (void)CloseConnectMove(model, false);
            return;
        }

        // 끊긴 상태에 잇기를 더해 undo 하나로 닫는다. 이을 것이 없으면 끊기만 남는다(UE). 잇기
        // 갱신이 실패하면 끊기만 남기지 않고 전부 되돌린다(GD-V41).
        if (connections > 0) {
            const GraphEditResult updated = model->UpdateInteraction(this, list);
            if (!updated.IsSuccess()) {
                Log::Warning(LogGraphView,
                             "A graph canvas could not reconnect the links it moves ({Error}, "
                             "issue {Issue}); the move is cancelled",
                             ErrorCodeName(updated.error), static_cast<uint32>(updated.issue));
                (void)CloseConnectMove(model, false);
                return;
            }
        }

        if (!MoveKeepsLinkEnds(model, movedNodes.View())) {
            Log::Info(LogGraphView,
                      "A graph canvas pin link move left a node without both ends; the move is "
                      "cancelled");
            (void)CloseConnectMove(model, false);
            return;
        }

        (void)CloseConnectMove(model, true);
        return;
    }

    if (connections == 0) {
        // 이을 것이 없다(자기 핀·막힌 연결 — 피드백이 이미 알렸다).
        return;
    }

    const GraphEditResult connected = model->Execute(list, CreatePinLinkTitle());
    if (!connected.IsSuccess()) {
        Log::Warning(LogGraphView, "A graph canvas could not connect pins ({Error}, issue {Issue})",
                     ErrorCodeName(connected.error), static_cast<uint32>(connected.issue));
    }
}

bool GraphCanvas::KeepLiveConnectPins(const SharedPtr<GraphViewModel>& model,
                                      Array<GraphPinRef>& pins) noexcept {
    if (model.Get() == nullptr) {
        return false;
    }

    auto read = model->Read();
    if (!read) {
        Log::Warning(LogGraphView,
                     "A graph canvas could not read its model to finish a pin connection ({Error})",
                     ErrorCodeName(read.Error()));
        return false;
    }

    const nodegraph::GraphReadView view = read.Value().View();
    const nodegraph::Graph* graph = view.FindGraph(graph_);
    nodegraph::PinList found(allocator_);
    usize kept = 0;
    for (usize index = 0; graph != nullptr && index < pins.Size(); ++index) {
        const GraphPinRef pin = pins[index];
        const nodegraph::GraphNode* node = view.FindNode(*graph, pin.node);
        if (node == nullptr || !view.CollectPins(*graph, *node, found)) {
            continue;
        }

        const nodegraph::PinDescriptor* descriptor = found.Find(pin.pin);
        if (descriptor == nullptr || descriptor->direction != pin.direction) {
            continue;
        }

        pins[kept++] = pin;
    }

    (void)pins.TryResize(kept);
    if (kept == 0) {
        Log::Info(LogGraphView,
                  "A graph canvas pin connection lost its start pins to an outside change; the "
                  "drop is ignored");
        return false;
    }

    return true;
}

void GraphCanvas::RevalidateConnect() noexcept {
    connectStale_ = false;
    // 노드 Element는 이번 배치에서 이미 맞췄다 — 사라진 시작 핀을 뺀다.
    usize kept = 0;
    for (usize index = 0; index < connectPins_.Size(); ++index) {
        if (FindPinSlot(connectPins_[index]).node == nullptr) {
            continue;
        }

        connectPins_[kept++] = connectPins_[index];
    }

    if (kept == 0) {
        Log::Info(LogGraphView,
                  "A graph canvas pin connection lost its start pins to an outside change; the "
                  "drag ends");
        ResetLeftGesture();
        leftGesture_ = LeftGesture::Ended;
        return;
    }

    (void)connectPins_.TryResize(kept);
    Optional<GraphPinRef> target = connectTarget_;
    if (target && FindPinSlot(*target).node == nullptr) {
        target.Reset();
    }

    ApplyAllConnectDims();
    UpdateConnectTarget(target, true);
}

GraphWireLook GraphCanvas::ConnectStartLook(const GraphPinRef& pin) const noexcept {
    const GraphVisualRegistry& visuals = Visuals();
    // 재경유에서 끄는 선은 거슬러 처음 나온 핀의 색이다(GD-V122).
    const bool reroute = RerouteDot(pin.node) != nullptr;
    const PinSlot slot = reroute ? ResolveRerouteSource(pin.node) : FindPinSlot(pin);
    if (slot.node == nullptr || slot.node->Content().issue != GraphNodeIssue::None) {
        return ComputeWireLook(visuals.DefaultPinColor(nodesDomain_), nodegraph::PinKind::Data,
                               false, false);
    }

    const GraphNodeContent& content = slot.node->Content();
    const GraphNodePinContent& row = pin.direction == nodegraph::PinDirection::Input && !reroute
                                         ? content.inputs[slot.index]
                                         : content.outputs[slot.index];
    // 끌기 중에는 시작 핀으로 판정한다(시작 핀이 입력이어도 — UE DetermineWiringStyle 미리보기).
    return ComputeWireLook(
        visuals.WireColor(nodesDomain_, row.kind, row.type, nodegraph::UnresolvedPinType), row.kind,
        false, false, row.inactive);
}

void GraphCanvas::PlaceWirePreview() noexcept {
    Array<GraphPreviewWire> previews(allocator_);
    if (auto reserved = previews.TryReserve(connectPins_.Size()); !reserved) {
        Log::Warning(LogGraphView,
                     "A graph canvas could not place its connection preview ({Error})",
                     ErrorCodeName(reserved.Error()));
        return;
    }

    for (const GraphPinRef& pin : connectPins_) {
        const Optional<Vec2> endpoint = PinEndpoint(pin);
        if (!endpoint) {
            continue;
        }

        // 늘 출력 → 입력 방향이다: 출력 핀이면 핀 → 커서, 입력 핀이면 커서 → 핀(GD-V27).
        const bool output = pin.direction == nodegraph::PinDirection::Output;
        (void)previews.TryPushBack(GraphPreviewWire{output ? *endpoint : connectCursor_,
                                                    output ? connectCursor_ : *endpoint,
                                                    ConnectStartLook(pin)});
    }

    if (auto set = wireLayer_->SetPreviewWires(previews.View()); !set) {
        Log::Warning(LogGraphView,
                     "A graph canvas could not place its connection preview ({Error})",
                     ErrorCodeName(set.Error()));
    }
}

void GraphCanvas::PlaceConnectPreview() noexcept {
    if (leftGesture_ != LeftGesture::Connect || wireLayer_.Get() == nullptr) {
        return;
    }

    if (!PlaceArrowPreview()) {
        PlaceWirePreview();
    }

    if (overlayLayer_.Get() != nullptr && !connectPins_.IsEmpty()) {
        overlayLayer_->SetFeedbackAnchor(connectCursor_, connectPins_[0].direction ==
                                                             nodegraph::PinDirection::Input);
    }
}

} // namespace rocks::editor
