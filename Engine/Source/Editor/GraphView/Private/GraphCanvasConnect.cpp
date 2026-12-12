#include "GraphConnectFeedback.h"
#include "GraphNodeLayer.h"
#include "GraphOverlayLayer.h"
#include "GraphViewIcons.h"
#include "GraphViewLog.h"
#include "GraphWireLayer.h"

#include <Core/Diagnostics/Log.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphNodeElement.h>
#include <Localization/Loc.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Popups/ToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

// 캔버스의 연결 drag다(Docs/Design/NodeGraph 11.4절 NG5d1 — UE SGraphPin::OnPinMouseDown·
// FDragConnection·SGraphPanel 미리보기 선). GraphCanvas.cpp·GraphCanvasGestures.cpp에서 나눈
// 함수들.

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

    return ConnectMessageText(static_cast<GraphConnectMessage>(connectMessages_[index]));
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

ui::PointerReply GraphCanvas::BeginConnect(const GraphPinRef& pin, Vec2 local) noexcept {
    connectPins_.Clear();
    if (auto pushed = connectPins_.TryPushBack(pin); !pushed) {
        Log::Warning(LogGraphView, "A graph canvas could not start a pin connection ({Error})",
                     ErrorCodeName(pushed.Error()));
        return {.handled = true};
    }

    leftGesture_ = LeftGesture::Connect;
    connectCursor_ = local;
    connectStale_ = false;
    connectCheckWarned_ = false;
    connectFeedbackWarned_ = false;
    // 끄는 동안은 hover 강조를 쓰지 않는다(미리보기 선과 흐림이 대신 알린다).
    SetHover({}, {});
    ApplyAllConnectDims();
    // 누른 자리는 시작 핀 자신이다(판정 없음 — 피드백 없음).
    UpdateConnectTarget(pin, true);
    InvalidateArrangement();
    InvalidatePaint();
    return {.handled = true, .capture = true};
}

void GraphCanvas::MoveConnect(Vec2 local) noexcept {
    connectCursor_ = local;
    const GraphHit hit = HitTestGraph(local);
    Optional<GraphPinRef> target;
    if (hit.kind == GraphHitKind::Pin) {
        target = GraphPinRef{hit.node, hit.pin, hit.direction};
    }

    UpdateConnectTarget(target, false);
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
    connectChecks_.Clear();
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
            for (const GraphPinRef& start : connectPins_) {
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
        }
    }

    Array<GraphConnectMessage> messages(allocator_);
    if (auto built = BuildConnectFeedback(connectChecks_.View(), static_cast<bool>(target),
                                          onConnectionDrop_.IsBound(), messages);
        !built) {
        Log::Warning(LogGraphView,
                     "A graph canvas could not build its connection feedback ({Error})",
                     ErrorCodeName(built.Error()));
    }

    connectMessages_.Clear();
    if (auto reserved = connectMessages_.TryReserve(messages.Size()); !reserved) {
        Log::Warning(LogGraphView,
                     "A graph canvas could not keep its connection feedback ({Error})",
                     ErrorCodeName(reserved.Error()));
    } else {
        for (const GraphConnectMessage message : messages) {
            (void)connectMessages_.TryPushBack(static_cast<uint8>(message));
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
        for (const uint8 value : connectMessages_) {
            const auto message = static_cast<GraphConnectMessage>(value);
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
            auto label =
                ui::MakePlainLabel(allocator_, shaper_, ConnectMessageText(message), textSize);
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

void GraphCanvas::ApplyConnectDims(const nodegraph::GraphReadView& view,
                                   GraphNodeElement& element) noexcept {
    element.ClearPinDimming();
    if (connectPins_.IsEmpty()) {
        return;
    }

    const GraphNodeContent& content = element.Content();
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

            // 시작 핀 가운데 하나라도 이을 수 있으면 흐리지 않는다(놓으면 그것만 잇는다 — UE는 시작
            // 핀 하나라도 막으면 흐린다, 개선).
            bool connectable = false;
            for (const GraphPinRef& start : connectPins_) {
                auto check = CheckConnectPins(view, start, pin);
                if (!check) {
                    if (!connectCheckWarned_) {
                        connectCheckWarned_ = true;
                        Log::Warning(LogGraphView,
                                     "A graph canvas could not check a pin connection ({Error})",
                                     ErrorCodeName(check.Error()));
                    }

                    // 판정하지 못한 핀은 흐리지 않는다(놓을 때 다시 판정한다).
                    connectable = true;
                    break;
                }

                if (check.Value().Allowed()) {
                    connectable = true;
                    break;
                }
            }

            if (!connectable) {
                element.SetPinDimmed(direction, index, true);
            }
        }
    }
}

void GraphCanvas::ApplyAllConnectDims() noexcept {
    if (model_.Get() == nullptr || nodeLayer_.Get() == nullptr) {
        return;
    }

    auto read = model_->Read();
    if (!read) {
        Log::Warning(LogGraphView, "A graph canvas could not read its model to dim pins ({Error})",
                     ErrorCodeName(read.Error()));
        return;
    }

    const nodegraph::GraphReadView view = read.Value().View();
    nodes_.ForEach([&](const Guid& id, NodeEntry& entry) noexcept {
        (void)id;
        if (entry.element.Get() != nullptr) {
            ApplyConnectDims(view, *entry.element);
        }
    });
}

void GraphCanvas::DiscardConnect() noexcept {
    const bool had = !connectPins_.IsEmpty() || connectTarget_ || !connectMessages_.IsEmpty();
    connectPins_.Clear();
    connectTarget_.Reset();
    connectChecks_.Clear();
    connectMessages_.Clear();
    connectStale_ = false;
    if (!had) {
        return;
    }

    nodes_.ForEach([](const Guid& id, NodeEntry& entry) noexcept {
        (void)id;
        if (entry.element.Get() != nullptr) {
            entry.element->ClearPinDimming();
        }
    });

    if (wireLayer_.Get() != nullptr) {
        (void)wireLayer_->SetPreviewWires({});
    }

    if (overlayLayer_.Get() != nullptr) {
        (void)overlayLayer_->SetFeedback({});
    }
}

void GraphCanvas::EndConnect(Vec2 local) noexcept {
    connectCursor_ = local;
    const GraphHit hit = HitTestGraph(local);
    // 시작 핀은 상태를 비운 뒤에도 쓰므로 복사한다(처리기·명령이 캔버스를 바꿀 수 있다).
    Array<GraphPinRef> pins(allocator_);
    if (auto copied = pins.TryAppend(connectPins_.View()); !copied) {
        Log::Warning(LogGraphView, "A graph canvas could not finish a pin connection ({Error})",
                     ErrorCodeName(copied.Error()));
        ResetLeftGesture();
        return;
    }

    // 처리기·Execute가 캔버스의 모델을 바꿀 수 있어 지역으로 쥔다(처리기 자신을 바꾸는 것은
    // Delegate 계약상 Fatal이다).
    const SharedPtr<GraphViewModel> model = model_;
    if (hit.kind != GraphHitKind::Pin) {
        // 핀 밖이다: drop 처리기(노드 메뉴 — NG5e)다. 처리기가 없으면 아무것도 하지 않는다.
        const Vec2 graphPoint = view_.PanelToGraph(local);
        const bool stale = connectStale_;
        ResetLeftGesture();
        if (!onConnectionDrop_.IsBound()) {
            return;
        }

        // 바깥 변경 뒤 아직 배치하지 않았으면 사라진 시작 핀을 모델로 거른다.
        if (stale && !KeepLiveConnectPins(model, pins)) {
            return;
        }

        onConnectionDrop_.Execute(graphPoint, pins.View());
        return;
    }

    const GraphPinRef target{hit.node, hit.pin, hit.direction};
    nodegraph::GraphCommandList list(allocator_);
    usize connections = 0;
    if (model.Get() != nullptr) {
        auto read = model->Read();
        if (!read) {
            Log::Warning(LogGraphView,
                         "A graph canvas could not read its model to connect pins ({Error})",
                         ErrorCodeName(read.Error()));
            ResetLeftGesture();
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
                return;
            }

            ++connections;
        }
    }

    ResetLeftGesture();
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
    const PinSlot slot = FindPinSlot(pin);
    if (slot.node == nullptr || slot.node->Content().issue != GraphNodeIssue::None) {
        return ComputeWireLook(visuals.DefaultPinColor(nodesDomain_), nodegraph::PinKind::Data,
                               false, false);
    }

    const GraphNodeContent& content = slot.node->Content();
    const GraphNodePinContent& row = pin.direction == nodegraph::PinDirection::Input
                                         ? content.inputs[slot.index]
                                         : content.outputs[slot.index];
    return ComputeWireLook(visuals.WireColor(nodesDomain_, row.kind, row.type), row.kind, false,
                           false);
}

void GraphCanvas::PlaceConnectPreview() noexcept {
    if (leftGesture_ != LeftGesture::Connect || wireLayer_.Get() == nullptr) {
        return;
    }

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

    if (overlayLayer_.Get() != nullptr && !connectPins_.IsEmpty()) {
        overlayLayer_->SetFeedbackAnchor(connectCursor_, connectPins_[0].direction ==
                                                             nodegraph::PinDirection::Input);
    }
}

} // namespace rocks::editor
