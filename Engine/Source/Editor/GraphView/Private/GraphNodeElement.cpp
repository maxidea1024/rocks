#include "GraphInnerPinsElement.h"
#include "GraphNodeBoundsSink.h"
#include "GraphNodePaintTools.h"
#include "GraphPinValueEditor.h"
#include "GraphViewIcons.h"
#include "GraphViewLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <GraphView/GraphDomainVisuals.h>
#include <GraphView/GraphNodeElement.h>
#include <Localization/Loc.h>
#include <UiCore/PaintList.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiFramework/Controls/Image.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiCore/WholePixels.h>

namespace rocks::editor {

namespace {

Text DisabledText() noexcept {
    return Text(Loc("GraphView.Node.Disabled", "Disabled"));
}

} // namespace

GraphNodeElement::GraphNodeElement(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept
    : Element(allocator), allocator_(allocator),
      shaper_(static_cast<SharedPtr<ui::TextShaper>&&>(shaper)), content_(allocator),
      pinDims_(allocator), layout_(allocator), pinLabels_(allocator), editors_(allocator) {
    // 포인터는 캔버스가 받는다(자식 레이블도 — 오류 툴팁 레이블, 진단 그림, 값 편집기만 예외).
    SetVisibility(ui::Visibility::SelfHitTestInvisible);
}

GraphNodeElement::~GraphNodeElement() noexcept {
    // 편집기 콜백이 sink(캔버스)를 부르지 않게 먼저 끊는다(GD-V54 수명).
    for (const SharedPtr<GraphPinValueEditor>& editor : editors_) {
        if (editor) {
            editor->Detach();
        }
    }

    if (innerPins_) {
        innerPins_->Detach();
    }
}

void GraphNodeElement::SetPinValueHost(GraphPinValueSink* sink, ui::Platform platform) noexcept {
    pinValueSink_ = sink;
    platform_ = platform;
}

ui::Element* GraphNodeElement::PinValueEditorAt(usize index) const noexcept {
    return index < editors_.Size() ? editors_[index].Get() : nullptr;
}

void GraphNodeElement::FlushPinValueEdits() noexcept {
    for (const SharedPtr<GraphPinValueEditor>& editor : editors_) {
        if (editor) {
            editor->FlushEdit();
        }
    }

    if (const SharedPtr<GraphInnerPinsElement> inner = innerPins_) {
        inner->FlushEdits();
    }
}

void GraphNodeElement::SetInnerPinHost(GraphInnerPinHost* host) noexcept {
    innerPinHost_ = host;
}

Optional<Box2<float>> GraphNodeElement::InnerPinBox(const GraphInnerPinRef& pin) const noexcept {
    return innerPins_ ? innerPins_->IconBox(pin) : Optional<Box2<float>>();
}

ui::Element* GraphNodeElement::InnerPinValueEditor(const GraphInnerPinRef& pin) const noexcept {
    return innerPins_ ? innerPins_->ValueEditor(pin) : nullptr;
}

Result<void> GraphNodeElement::ReconcileInnerPins() noexcept {
    bool hasInner = false;
    for (const GraphNodePinContent& pin : content_.inputs) {
        hasInner = hasInner || pin.innerCount > 0;
    }

    for (const GraphNodePinContent& pin : content_.outputs) {
        hasInner = hasInner || pin.innerCount > 0;
    }

    if (!hasInner) {
        if (innerPins_) {
            innerPins_->Detach();
            (void)RemoveChild(*innerPins_);
            innerPins_ = {};
        }

        return Result<void>::Success();
    }

    if (!innerPins_) {
        auto made = SharedPtr<GraphInnerPinsElement>::TryMake(
            allocator_, allocator_, GraphInnerPinsArgs{content_, layout_, shaper_});
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        if (auto added = TryAddChild(made.Value()); !added) {
            return added;
        }

        innerPins_ = made.Value();
        innerPins_->SetDetail(detail_);
        innerPins_->SetEditorsShown(editorsShown_);
    }

    return innerPins_->Refresh(style_, content_.innerEditable ? innerPinHost_ : nullptr,
                               pinValueSink_, platform_);
}

void GraphNodeElement::DetachPinValueEditors() noexcept {
    for (const SharedPtr<GraphPinValueEditor>& editor : editors_) {
        if (editor) {
            editor->Detach();
        }
    }

    if (innerPins_) {
        innerPins_->Detach();
    }

    pinValueSink_ = nullptr;
    innerPinHost_ = nullptr;
}

void GraphNodeElement::RemoveEditor(GraphPinValueEditor& editor) noexcept {
    if (editor.Busy()) {
        // 핀이 연결되거나 사라지면 편집 중 글은 버린다(GD-V56).
        Log::Info(LogGraphView, "Graph node {Node} dropped an unfinished pin value edit",
                  content_.node);
    }

    editor.Detach();
    (void)RemoveChild(editor);
}

Result<void> GraphNodeElement::ReconcileEditors() noexcept {
    Array<SharedPtr<GraphPinValueEditor>> previous(
        static_cast<Array<SharedPtr<GraphPinValueEditor>>&&>(editors_));
    editors_ = Array<SharedPtr<GraphPinValueEditor>>(allocator_);
    Result<void> result = Result<void>::Success();
    if (auto reserved = editors_.TryReserve(content_.inputs.Size()); !reserved) {
        result = Move(reserved);
    }

    for (usize index = 0; result && index < content_.inputs.Size(); ++index) {
        const GraphNodePinContent& pin = content_.inputs[index];
        SharedPtr<GraphPinValueEditor> kept;
        if (pin.value.info.kind != nodegraph::GraphPinValueKind::None) {
            for (SharedPtr<GraphPinValueEditor>& candidate : previous) {
                if (candidate && candidate->Reusable(pin.key, pin.value.info)) {
                    kept = static_cast<SharedPtr<GraphPinValueEditor>&&>(candidate);
                    candidate = {};
                    break;
                }
            }

            if (kept) {
                kept->SetSink(pinValueSink_, content_.node);
                result = kept->Refresh(pin.value);
            } else {
                auto made = SharedPtr<GraphPinValueEditor>::TryMake(allocator_, allocator_, shaper_,
                                                                    platform_);
                if (!made) {
                    result = Result<void>::Failure(made.Error());
                    break;
                }

                kept = made.Value();
                kept->SetSink(pinValueSink_, content_.node);
                result = kept->Initialize(pin.key, pin.value, style_);
                if (result) {
                    result = TryAddChild(kept);
                }

                if (!result) {
                    kept->Detach();
                    kept = {};
                }
            }
        }

        (void)editors_.TryPushBack(static_cast<SharedPtr<GraphPinValueEditor>&&>(kept));
    }

    for (const SharedPtr<GraphPinValueEditor>& stale : previous) {
        if (stale) {
            RemoveEditor(*stale);
        }
    }

    return result;
}

Result<SharedPtr<ui::TextLabel>> GraphNodeElement::MakeLabel(const Text& text,
                                                             const ui::FontStyle& font,
                                                             LinearColor color) noexcept {
    auto made = ui::MakeStyledLabel(allocator_, shaper_, text, font);
    if (!made) {
        return made;
    }

    made.Value()->SetColor(color);
    made.Value()->SetVisibility(ui::Visibility::HitTestInvisible);
    if (auto added = TryAddChild(made.Value()); !added) {
        return Result<SharedPtr<ui::TextLabel>>::Failure(added.Error());
    }

    return made;
}

Result<void> GraphNodeElement::MakeNestedIssue() noexcept {
    if (content_.nestedIssueCount == 0 || content_.reroute) {
        return Result<void>::Success();
    }

    auto made = SharedPtr<ui::Image>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    // 제목 바탕이 어두워 띠의 바탕색을 그림 색으로 쓴다(띠의 글자색은 경고에서 검다).
    const bool error = content_.nestedIssueSeverity == nodegraph::GraphDiagnosticSeverity::Error;
    const float size =
        content_.form == GraphNodeForm::Link ? style_.linkBadgeSize : style_.nestedIssueIconSize;
    auto ready = made.Value()->SetBrush(
        ui::Brush::Vector(error ? ui::icons::Error : ui::icons::Warning, Vec2{size, size},
                          error ? style_.errorRowColor : style_.warningRowColor));
    if (ready) {
        ready = ui::SetTextToolTip(
            *made.Value(), allocator_, shaper_,
            Loc("GraphView.Node.NestedIssues",
                "{Count, plural, one {# problem inside} other {# problems inside}}")
                .Format({{"Count", content_.nestedIssueCount}}));
    }

    if (ready) {
        ready = TryAddChild(made.Value());
    }

    if (ready) {
        nestedIssue_ = made.Value();
    }

    return ready;
}

void GraphNodeElement::RemoveLabels() noexcept {
    // 레이블만 뗀다(값 편집기는 ReconcileEditors가 다시 쓴다 — 초점·팝업 유지).
    auto remove = [this](const SharedPtr<ui::TextLabel>& label) noexcept {
        if (label) {
            (void)RemoveChild(*label);
        }
    };

    remove(titleLabel_);
    remove(titleDetailsLabel_);
    for (const SharedPtr<ui::TextLabel>& label : pinLabels_) {
        remove(label);
    }

    remove(addInputLabel_);
    remove(addOutputLabel_);
    remove(bannerLabel_);
    remove(errorLabel_);
    remove(bubbleLabel_);
    if (nestedIssue_) {
        (void)RemoveChild(*nestedIssue_);
    }

    titleLabel_ = {};
    titleDetailsLabel_ = {};
    pinLabels_.Clear();
    addInputLabel_ = {};
    addOutputLabel_ = {};
    bannerLabel_ = {};
    errorLabel_ = {};
    bubbleLabel_ = {};
    nestedIssue_ = {};
}

Result<void> GraphNodeElement::SetContent(GraphNodeContent&& content,
                                          const GraphNodeStyle& style) noexcept {
    content_ = static_cast<GraphNodeContent&&>(content);
    style_ = style;
    ++fillRevision_;
    pinDims_.Clear();
    nodeDimmed_ = false;
    for (GraphAdvancedArrowState& state : buttonStates_) {
        state = GraphAdvancedArrowState::Normal;
    }

    rerouteColor_ = content_.reroute ? content_.outputs[0].color : LinearColor{};
    rerouteInactive_ = content_.reroute && content_.outputs[0].inactive;
    RemoveLabels();
    InvalidateLayout();
    // 편집기를 먼저 맞춘다(레이블 실패로 일찍 돌아가도 편집기 칸이 새 핀 줄과 맞게).
    auto editors = ReconcileEditors();
    if (auto inner = ReconcileInnerPins(); editors && !inner) {
        editors = Move(inner);
    }

    ApplyEditorsShown();
    if (!editors) {
        ApplyDetail();
        return editors;
    }

    const bool disabled = content_.disabled;
    if (!content_.title.IsEmpty() && content_.ShowsTitle()) {
        auto made = MakeLabel(content_.title, style_.titleFont, TitleTextColor());
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        titleLabel_ = made.Value();
    }

    if (!content_.titleDetails.IsEmpty() && content_.ShowsTitle()) {
        auto made = MakeLabel(content_.titleDetails, style_.titleDetailsFont, TitleDetailsColor());
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        titleDetailsLabel_ = made.Value();
    }

    if (auto reserved = pinLabels_.TryReserve(content_.inputs.Size() + content_.outputs.Size());
        !reserved) {
        return reserved;
    }

    auto addPins = [&](const Array<GraphNodePinContent>& pins) noexcept -> Result<void> {
        for (const GraphNodePinContent& pin : pins) {
            SharedPtr<ui::TextLabel> label;
            if (!pin.name.IsEmpty()) {
                LinearColor color = pin.orphan     ? GraphErrorColor
                                    : pin.inactive ? style_.inactivePinColor
                                                   : style_.pinTextColor;
                if (disabled) {
                    color.a = pin.orphan ? style_.disabledOrphanPinTextAlpha
                                         : style_.disabledPinTextAlpha;
                }

                auto made = MakeLabel(pin.name, style_.pinFont, color);
                if (!made) {
                    return Result<void>::Failure(made.Error());
                }

                label = made.Value();
            }

            (void)pinLabels_.TryPushBack(static_cast<SharedPtr<ui::TextLabel>&&>(label));
        }

        return Result<void>::Success();
    };

    if (auto added = addPins(content_.inputs); !added) {
        return added;
    }

    if (auto added = addPins(content_.outputs); !added) {
        return added;
    }

    if (auto added = MakeAddPinLabels(); !added) {
        return added;
    }

    if (content_.disabledBanner && content_.ShowsTitle()) {
        auto made = MakeLabel(DisabledText(), style_.pinFont, style_.pinTextColor);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        bannerLabel_ = made.Value();
    }

    // 오류 줄: 핀 목록 문제가 진단 표지보다 앞선다(표지 문구는 툴팁으로 남는다).
    Text issue;
    if (content_.issue == GraphNodeIssue::UnknownType) {
        issue = Loc("GraphView.Node.UnknownType", "Unknown node type {Type}")
                    .Format({{"Type", content_.typeText}});
    } else if (content_.issue == GraphNodeIssue::PinsFailed) {
        issue = Text(Loc("GraphView.Node.PinsFailed", "Pins could not be computed"));
    } else if (content_.marked) {
        issue = content_.markSeverity == nodegraph::GraphDiagnosticSeverity::Error
                    ? Text(Loc("GraphView.Node.ErrorMark", "ERROR!"))
                    : Text(Loc("GraphView.Node.WarningMark", "WARNING!"));
    }

    if (!issue.IsEmpty()) {
        // 경고 줄(노랑)은 어두운 글자다(GD-V34 — 줄 색 고르기와 같은 조건).
        auto made = MakeLabel(issue, style_.issueFont,
                              IssueIsWarning() ? style_.warningTextColor : style_.errorTextColor);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        errorLabel_ = made.Value();
        if (content_.marked && !content_.markMessage.IsEmpty()) {
            // 표지 문구는 툴팁으로 본다(UE ErrorReporting ToolTip) — 이 레이블만 적중한다.
            errorLabel_->SetVisibility(ui::Visibility::Visible);
            if (auto tip =
                    ui::SetTextToolTip(*errorLabel_, allocator_, shaper_, content_.markMessage);
                !tip) {
                return tip;
            }
        }
    }

    if (!content_.bubble.IsEmpty()) {
        auto made = MakeLabel(content_.bubble, style_.bubbleFont, style_.bubbleTextColor);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        bubbleLabel_ = made.Value();
    }

    if (auto made = MakeNestedIssue(); !made) {
        return made;
    }

    ApplyDetail();
    return Result<void>::Success();
}

void GraphNodeElement::SetDetail(GraphDetail detail) noexcept {
    if (detail == detail_) {
        return;
    }

    detail_ = detail;
    ApplyDetail();
    InvalidatePaint();
}

void GraphNodeElement::SetEditorsShown(bool shown) noexcept {
    if (shown == editorsShown_) {
        return;
    }

    editorsShown_ = shown;
    ApplyEditorsShown();
}

void GraphNodeElement::ApplyEditorsShown() noexcept {
    for (const SharedPtr<GraphPinValueEditor>& editor : editors_) {
        if (editor) {
            editor->SetVisibility(editorsShown_ ? ui::Visibility::Visible : ui::Visibility::Hidden);
        }
    }

    if (innerPins_) {
        innerPins_->SetEditorsShown(editorsShown_);
    }
}

void GraphNodeElement::SetSelected(bool selected) noexcept {
    if (selected == selected_) {
        return;
    }

    selected_ = selected;
    // 고른 노드는 층이 뒤에 그린다(그리는 차례가 바뀐다).
    if (Element* parent = Parent(); parent != nullptr) {
        parent->InvalidateArrangement();
    }

    InvalidatePaint();
}

void GraphNodeElement::SetHovered(bool hovered) noexcept {
    if (hovered == hovered_) {
        return;
    }

    hovered_ = hovered;
    InvalidatePaint();
}

void GraphNodeElement::SetAdvancedArrowState(GraphAdvancedArrowState state) noexcept {
    SetButtonState(GraphNodeButton::AdvancedPins, state);
}

void GraphNodeElement::SetButtonState(GraphNodeButton button,
                                      GraphAdvancedArrowState state) noexcept {
    GraphAdvancedArrowState& current = buttonStates_[static_cast<usize>(button)];
    if (state == current) {
        return;
    }

    current = state;
    const SharedPtr<ui::TextLabel>* label = button == GraphNodeButton::AddInput ? &addInputLabel_
                                            : button == GraphNodeButton::AddOutput
                                                ? &addOutputLabel_
                                                : nullptr;
    if (label != nullptr && *label) {
        (*label)->SetColor(ui::ColorRef::Specified(AddPinTextColor(button)));
    }

    InvalidatePaint();
}

GraphAdvancedArrowState GraphNodeElement::ButtonState(GraphNodeButton button) const noexcept {
    return buttonStates_[static_cast<usize>(button)];
}

LinearColor GraphNodeElement::AddPinTextColor(GraphNodeButton button) const noexcept {
    // 바탕이 깔리면 아이콘처럼 흰색이다(PaintButtonIcon).
    LinearColor color = ButtonState(button) != GraphAdvancedArrowState::Normal
                            ? style_.advancedArrowActiveIconColor
                            : style_.pinTextColor;
    if (content_.disabled) {
        color.a = style_.disabledPinTextAlpha;
    }

    return color;
}

Result<void> GraphNodeElement::MakeAddPinLabels() noexcept {
    const auto make = [this](GraphNodeControl control, GraphNodeButton button, const Text& text,
                             SharedPtr<ui::TextLabel>& out) noexcept {
        if (control == GraphNodeControl::None) {
            return Result<void>::Success();
        }

        auto made = MakeLabel(text, style_.pinFont, AddPinTextColor(button));
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        out = made.Value();
        return Result<void>::Success();
    };
    if (auto made = make(content_.controls.addInput, GraphNodeButton::AddInput,
                         Text(Loc("GraphView.Node.AddInput", "Add Input")), addInputLabel_);
        !made) {
        return made;
    }

    return make(content_.controls.addOutput, GraphNodeButton::AddOutput,
                Text(Loc("GraphView.Node.AddOutput", "Add Output")), addOutputLabel_);
}

LinearColor GraphNodeElement::TitleTextColor() const noexcept {
    const LinearColor color = previewed_ ? style_.previewedTitleTextColor : style_.titleTextColor;
    return content_.disabled ? WithAlpha(color, style_.disabledTitleTextAlpha) : color;
}

LinearColor GraphNodeElement::TitleDetailsColor() const noexcept {
    const LinearColor color = TitleTextColor();
    return WithAlpha(color, color.a * style_.titleDetailsTextAlpha);
}

void GraphNodeElement::SetPreviewed(bool previewed) noexcept {
    if (previewed == previewed_) {
        return;
    }

    previewed_ = previewed;
    if (titleLabel_) {
        titleLabel_->SetColor(ui::ColorRef::Specified(TitleTextColor()));
    }

    if (titleDetailsLabel_) {
        titleDetailsLabel_->SetColor(ui::ColorRef::Specified(TitleDetailsColor()));
    }

    InvalidatePaint();
}

Result<void> GraphNodeElement::SetBody(const SharedPtr<ui::Element>& body) noexcept {
    if (body.Get() == body_.Get()) {
        return Result<void>::Success();
    }

    if (body_) {
        (void)RemoveChild(*body_);
        body_ = {};
    }

    if (!body) {
        return Result<void>::Success();
    }

    if (auto added = TryAddChild(body); !added) {
        return added;
    }

    body_ = body;
    return Result<void>::Success();
}

Result<void> GraphNodeElement::SetLiveContent(const SharedPtr<ui::Element>& content) noexcept {
    if (content.Get() == liveContent_.Get()) {
        return Result<void>::Success();
    }

    if (liveContent_) {
        (void)RemoveChild(*liveContent_);
        liveContent_ = {};
    }

    if (!content) {
        return Result<void>::Success();
    }

    if (auto added = TryAddChild(content); !added) {
        return added;
    }

    liveContent_ = content;
    ApplyDetail();
    return Result<void>::Success();
}

void GraphNodeElement::SetPinCues(const Optional<GraphPinRef>& hovered,
                                  const Optional<GraphPinRef>& marked) noexcept {
    if (hovered == hoveredPinCue_ && marked == markedPinCue_) {
        return;
    }

    hoveredPinCue_ = hovered;
    markedPinCue_ = marked;
    InvalidatePaint();
}

void GraphNodeElement::SetRerouteColor(LinearColor color, bool inactive) noexcept {
    if (color == rerouteColor_ && inactive == rerouteInactive_) {
        return;
    }

    rerouteColor_ = color;
    rerouteInactive_ = inactive;
    InvalidatePaint();
}

Optional<usize> GraphNodeElement::PinDimSlot(nodegraph::PinDirection direction,
                                             usize index) const noexcept {
    if (direction == nodegraph::PinDirection::Input) {
        return index < content_.inputs.Size() ? Optional<usize>(index) : Optional<usize>();
    }

    return index < content_.outputs.Size() ? Optional<usize>(content_.inputs.Size() + index)
                                           : Optional<usize>();
}

void GraphNodeElement::SetPinDimmed(nodegraph::PinDirection direction, usize index,
                                    bool dimmed) noexcept {
    const Optional<usize> slot = PinDimSlot(direction, index);
    if (!slot) {
        return;
    }

    if (*slot >= pinDims_.Size()) {
        if (!dimmed) {
            return;
        }

        if (auto grown = pinDims_.TryResize(content_.inputs.Size() + content_.outputs.Size());
            !grown) {
            Log::Warning(LogGraphView, "A graph node could not dim its pin ({Error})",
                         ErrorCodeName(grown.Error()));
            return;
        }
    }

    if (pinDims_[*slot] == dimmed) {
        return;
    }

    pinDims_[*slot] = dimmed;
    InvalidatePaint();
}

void GraphNodeElement::ClearPinDimming() noexcept {
    nodeDimmed_ = false;
    if (pinDims_.IsEmpty()) {
        return;
    }

    pinDims_.Clear();
    InvalidatePaint();
}

bool GraphNodeElement::PinDimmed(nodegraph::PinDirection direction, usize index) const noexcept {
    const Optional<usize> slot = PinDimSlot(direction, index);
    return slot && *slot < pinDims_.Size() && pinDims_[*slot];
}

void GraphNodeElement::SetGraphPosition(Vec2 position) noexcept {
    if (position == graphPosition_) {
        return;
    }

    graphPosition_ = position;
    if (boundsSink_ != nullptr) {
        boundsSink_->NoteNodeBounds(boundsKey_);
    }

    if (Element* parent = Parent(); parent != nullptr) {
        parent->InvalidateArrangement();
    }
}

void GraphNodeElement::SetBoundsSink(GraphNodeBoundsSink* sink, uint32 key) noexcept {
    boundsSink_ = sink;
    boundsKey_ = key;
}

void GraphNodeElement::ApplyDetail() noexcept {
    if (innerPins_) {
        innerPins_->SetDetail(detail_);
    }

    // Hidden은 측정에 남는다 — 배치는 LOD와 무관하다(GD-V6).
    const ui::Visibility shown = ui::Visibility::HitTestInvisible;
    const ui::Visibility hidden = ui::Visibility::Hidden;
    if (titleLabel_) {
        titleLabel_->SetVisibility(detail_ == GraphDetail::Lowest ? hidden : shown);
    }

    // 설명 줄은 핀 이름처럼 작은 글자라 같은 등급에서 숨긴다.
    const bool pinNames = detail_ > GraphDetail::Low;
    if (titleDetailsLabel_) {
        titleDetailsLabel_->SetVisibility(pinNames ? shown : hidden);
    }

    for (const SharedPtr<ui::TextLabel>& label : pinLabels_) {
        if (label) {
            label->SetVisibility(pinNames ? shown : hidden);
        }
    }

    const SharedPtr<ui::TextLabel>* const addLabels[] = {&addInputLabel_, &addOutputLabel_};
    for (const SharedPtr<ui::TextLabel>* added : addLabels) {
        if (const SharedPtr<ui::TextLabel>& label = *added) {
            label->SetVisibility(pinNames ? shown : hidden);
        }
    }

    // 띠·오류 글자는 모든 등급에서 그린다(GD-V7 — Lowest는 제목 글자만 막대로 바꾼다). 진단 문구
    // tooltip이 있는 오류 레이블만 적중한다(GD-V19 예외).
    if (bannerLabel_) {
        bannerLabel_->SetVisibility(shown);
    }

    if (errorLabel_) {
        const bool tip = content_.marked && !content_.markMessage.IsEmpty();
        errorLabel_->SetVisibility(tip ? ui::Visibility::Visible : shown);
    }

    if (bubbleLabel_) {
        bubbleLabel_->SetVisibility(BubbleShown() ? shown : hidden);
    }

    // 자리가 없는 동안에는 놓이지 않으므로 숨긴다.
    if (liveContent_) {
        const bool hasRoom = content_.liveSize.y > 0.0f;
        liveContent_->SetVisibility(
            hasRoom && detail_ >= GraphDetail::Medium ? ui::Visibility::Visible : hidden);
    }

    // 제목의 다른 그림처럼 Lowest에서는 숨긴다.
    if (nestedIssue_) {
        nestedIssue_->SetVisibility(detail_ == GraphDetail::Lowest ? hidden
                                                                   : ui::Visibility::Visible);
    }
}

bool GraphNodeElement::HasBubble() const noexcept {
    return bubbleLabel_ && content_.bubbleVisible;
}

bool GraphNodeElement::BubbleShown() const noexcept {
    return HasBubble() && detail_ >= GraphDetail::Medium;
}

bool GraphNodeElement::IssueIsWarning() const noexcept {
    return content_.issue == GraphNodeIssue::None && content_.marked &&
           content_.markSeverity != nodegraph::GraphDiagnosticSeverity::Error;
}

GraphMargin GraphNodeElement::PaintOverhang() const noexcept {
    GraphMargin overhang{};
    if (HasBubble()) {
        const Vec2 text = bubbleLabel_->GetDesiredSize();
        const float pad = style_.bubblePadding * 2.0f;
        overhang.top = style_.bubbleGap + pad + text.y;
        overhang.right = math::Max(text.x + pad - layout_.size.x, 0.0f);
    }

    if (layout_.hasError) {
        overhang.left = math::Max(-layout_.error.min.x, 0.0f);
        overhang.right = math::Max(overhang.right, layout_.error.max.x - layout_.size.x);
        overhang.bottom = math::Max(layout_.error.max.y - layout_.size.y, 0.0f);
    }

    return overhang;
}

Vec2 GraphNodeElement::LabelSize(const SharedPtr<ui::TextLabel>& label) const noexcept {
    return label ? label->GetDesiredSize() : Vec2{};
}

Vec2 GraphNodeElement::ComputeDesiredSize(float) const noexcept {
    const Vec2 size = MeasureLayout();
    if (boundsSink_ != nullptr) {
        boundsSink_->NoteNodeBounds(boundsKey_);
    }

    return size;
}

Vec2 GraphNodeElement::MeasureLayout() const noexcept {
    const usize inputCount = content_.inputs.Size();
    const usize outputCount = content_.outputs.Size();
    Array<GraphPinRowInput> inputs(allocator_);
    Array<GraphPinRowInput> outputs(allocator_);
    if (!inputs.TryReserve(inputCount) || !outputs.TryReserve(outputCount)) {
        Log::Warning(LogGraphView, "A graph node could not reserve its pin rows (OutOfMemory)");
        layout_.size = {};
        return {};
    }

    for (usize index = 0; index < inputCount; ++index) {
        GraphPinRowInput row;
        row.kind = content_.inputs[index].kind;
        if (index < pinLabels_.Size()) {
            row.labelSize = LabelSize(pinLabels_[index]);
        }

        if (index < editors_.Size() && editors_[index]) {
            row.editorSize = editors_[index]->GetDesiredSize();
        }

        row.innerSize =
            innerPins_ ? innerPins_->RowSize(nodegraph::PinDirection::Input, index) : Vec2{};
        (void)inputs.TryPushBack(row);
    }

    for (usize index = 0; index < outputCount; ++index) {
        GraphPinRowInput row;
        row.kind = content_.outputs[index].kind;
        if (inputCount + index < pinLabels_.Size()) {
            row.labelSize = LabelSize(pinLabels_[inputCount + index]);
        }

        row.innerSize =
            innerPins_ ? innerPins_->RowSize(nodegraph::PinDirection::Output, index) : Vec2{};
        (void)outputs.TryPushBack(row);
    }

    GraphNodeLayoutInput input;
    input.titleSize = LabelSize(titleLabel_);
    input.titleDetailsSize = LabelSize(titleDetailsLabel_);
    input.inputs = inputs.View();
    input.outputs = outputs.View();
    input.bannerSize = LabelSize(bannerLabel_);
    if (errorLabel_) {
        // 아이콘 + 간격 + 글자, 줄 높이는 최소 issueRowHeight다(MEG8).
        const Vec2 text = LabelSize(errorLabel_);
        const GraphMargin& pad = style_.issuePadding;
        const float icon = style_.issueIconSize;
        input.errorSize = {
            pad.left + icon + style_.pinLabelGap + text.x + pad.right,
            math::Max(style_.issueRowHeight, pad.top + math::Max(text.y, icon) + pad.bottom)};
    }

    input.advancedArrow = content_.advancedArrow;
    input.bodyArrow = content_.bodyArrow;
    input.previewButton = content_.previewButton;
    input.menuButton = content_.controls.title != GraphNodeControl::None;
    input.nestedIssue = static_cast<bool>(nestedIssue_);
    input.addInputSize = LabelSize(addInputLabel_);
    input.addOutputSize = LabelSize(addOutputLabel_);
    input.bodySize = content_.bodyShown ? content_.bodySize : Vec2{};
    input.liveSize = content_.liveSize;
    input.reroute = content_.reroute;
    input.form = content_.form;
    input.cornerRadius = content_.cornerRadius;
    input.icon = !content_.presentation.icon.IsNull();
    if (auto laid = ComputeGraphNodeLayout(style_, input, layout_); !laid) {
        Log::Warning(LogGraphView, "A graph node could not lay out its content ({Error})",
                     ErrorCodeName(laid.Error()));
        layout_.size = {};
        return {};
    }

    return layout_.size;
}

Result<void> GraphNodeElement::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    auto place = [&](const SharedPtr<ui::TextLabel>& label, Vec2 origin) noexcept -> Result<void> {
        if (!label) {
            return Result<void>::Success();
        }

        const Vec2 size = label->GetDesiredSize();
        return label->Arrange(BoxGeometry(geometry, Box2<float>(origin, origin + size)));
    };

    if (auto placed = place(titleLabel_, layout_.titleText.min); !placed) {
        return placed;
    }

    if (auto placed = place(titleDetailsLabel_, layout_.titleDetails.min); !placed) {
        return placed;
    }

    const usize inputCount = layout_.inputs.Size();
    for (usize index = 0; index < pinLabels_.Size(); ++index) {
        const GraphPinRowLayout* row = nullptr;
        if (index < inputCount) {
            row = &layout_.inputs[index];
        } else if (index - inputCount < layout_.outputs.Size()) {
            row = &layout_.outputs[index - inputCount];
        }

        if (row == nullptr) {
            continue;
        }

        if (auto placed = place(pinLabels_[index], row->label.min); !placed) {
            return placed;
        }
    }

    for (usize index = 0; index < editors_.Size() && index < inputCount; ++index) {
        if (editors_[index]) {
            if (auto placed =
                    editors_[index]->Arrange(BoxGeometry(geometry, layout_.inputs[index].editor));
                !placed) {
                return placed;
            }
        }
    }

    if (innerPins_) {
        // 노드 상자 전체에 놓는다. 칸은 배치의 inner 상자를 따른다.
        if (auto placed = innerPins_->Arrange(BoxGeometry(geometry, Box2<float>({}, layout_.size)));
            !placed) {
            return placed;
        }
    }

    if (auto placed = place(addInputLabel_, layout_.addInput.label.min); !placed) {
        return placed;
    }

    if (auto placed = place(addOutputLabel_, layout_.addOutput.label.min); !placed) {
        return placed;
    }

    if (body_ && layout_.hasBody) {
        if (auto placed = body_->Arrange(BoxGeometry(geometry, layout_.body)); !placed) {
            return placed;
        }
    }

    if (liveContent_ && layout_.hasLive) {
        if (auto placed = liveContent_->Arrange(BoxGeometry(geometry, layout_.live)); !placed) {
            return placed;
        }
    }

    if (nestedIssue_ && layout_.hasNestedIssue) {
        if (auto placed = nestedIssue_->Arrange(BoxGeometry(geometry, layout_.nestedIssue));
            !placed) {
            return placed;
        }
    }

    if (bannerLabel_ && layout_.hasBanner) {
        const Vec2 text = bannerLabel_->GetDesiredSize();
        const Vec2 center = layout_.banner.Center();
        if (auto placed = place(bannerLabel_, center - text * 0.5f); !placed) {
            return placed;
        }
    }

    if (errorLabel_ && layout_.hasError) {
        const Vec2 text = errorLabel_->GetDesiredSize();
        const Vec2 origin{layout_.error.min.x + style_.issuePadding.left + style_.issueIconSize +
                              style_.pinLabelGap,
                          layout_.error.Center().y - text.y * 0.5f};
        if (auto placed = place(errorLabel_, origin); !placed) {
            return placed;
        }
    }

    if (bubbleLabel_) {
        // 말풍선은 노드 위에 붙는다(UE SCommentBubble — 노드 상자 밖).
        const Vec2 text = bubbleLabel_->GetDesiredSize();
        const Vec2 origin{style_.bubblePadding, -style_.bubbleGap - style_.bubblePadding - text.y};
        if (auto placed = place(bubbleLabel_, origin); !placed) {
            return placed;
        }
    }

    return Result<void>::Success();
}

Result<void> GraphNodeElement::PaintPin(ui::PaintList& list, int32 layer,
                                        const ui::Geometry& geometry,
                                        const GraphNodePinContent& pin,
                                        const GraphPinRowLayout& row, bool dimmed) const noexcept {
    return PaintPinIcon(list, layer, geometry, pin.kind, pin.connected,
                        pin.inactive ? style_.inactivePinColor : pin.color, row.icon, dimmed);
}

Result<void> GraphNodeElement::PaintPinIcon(ui::PaintList& list, int32 layer,
                                            const ui::Geometry& geometry, nodegraph::PinKind kind,
                                            bool connected, LinearColor base,
                                            const Box2<float>& icon, bool dimmed) const noexcept {
    LinearColor color = content_.disabled ? WithAlpha(base, style_.disabledPinIconAlpha) : base;
    if (dimmed) {
        // 연결 drag의 이을 수 없는 핀이다(GD-V29 — 곱하기).
        color =
            LinearColor{color.r * GraphIncompatiblePinTint.r, color.g * GraphIncompatiblePinTint.g,
                        color.b * GraphIncompatiblePinTint.b, color.a * GraphIncompatiblePinTint.a};
    }

    // 핀 그림 아이콘(흰색)을 그림 상자에 핀 색으로 칠한다(11.4.10절 ME0b). 데이터 고리는 상자에
    // 꼭 맞아 연결선 끝점(입력 상자 왼쪽·출력 상자 오른쪽)이 고리 가장자리에 닿는다.
    const bool flow = kind == nodegraph::PinKind::Flow;
    const ui::VectorImageKey key =
        flow ? (connected ? graph_icons::PinFlowConnected : graph_icons::PinFlow)
             : (connected ? graph_icons::PinDataConnected : graph_icons::PinData);
    ui::StyleBrush brush = ui::StyleBrush::SvgForeground(key, icon.Size());
    brush.fill = ui::ColorRef::Specified(color);
    return list.TryAddBrush(BoxGeometry(geometry, icon),
                            brush.Resolve(list.Theme(), list.ColorContext()),
                            LinearColor{1, 1, 1, 1}, layer);
}

Result<void> GraphNodeElement::PaintPinCues(ui::PaintList& list, int32 layer,
                                            const ui::Geometry& geometry) const noexcept {
    // 표시한 핀 위에 포인터가 있으면 진한 바탕 하나만 칠한다.
    const bool same = hoveredPinCue_ && markedPinCue_ && *hoveredPinCue_ == *markedPinCue_;
    const Optional<GraphPinRef> cues[] = {same ? Optional<GraphPinRef>() : hoveredPinCue_,
                                          markedPinCue_};
    const LinearColor colors[] = {style_.hoveredPinColor, style_.markedPinColor};
    for (usize cue = 0; cue < sizeof(cues) / sizeof(cues[0]); ++cue) {
        if (!cues[cue] || !(cues[cue]->node == content_.node)) {
            continue;
        }

        const bool input = cues[cue]->direction == nodegraph::PinDirection::Input;
        const Array<GraphNodePinContent>& pins = input ? content_.inputs : content_.outputs;
        const Array<GraphPinRowLayout>& rows = input ? layout_.inputs : layout_.outputs;
        for (usize index = 0; index < pins.Size() && index < rows.Size(); ++index) {
            if (!(pins[index].key == cues[cue]->pin)) {
                continue;
            }

            Box2<float> box = rows[index].widget;
            float radius = style_.pinCueRadius;
            if (content_.reroute) {
                const Vec2 grown{style_.pinCueRadius, style_.pinCueRadius};
                box = Box2<float>(rows[index].icon.min - grown, rows[index].icon.max + grown);
                radius = box.Size().y * 0.5f;
            }

            if (auto painted = list.TryAddBrush(BoxGeometry(geometry, box),
                                                FillBrush(Vec4{radius, radius, radius, radius}),
                                                colors[cue], layer);
                !painted) {
                return painted;
            }

            break;
        }
    }

    return Result<void>::Success();
}

Result<void> GraphNodeElement::PaintReroute(ui::PaintList& list, int32 layer,
                                            const ui::Geometry& geometry) const noexcept {
    if (layout_.outputs.IsEmpty()) {
        return Result<void>::Success();
    }

    const bool connected = content_.inputs[0].connected || content_.outputs[0].connected;
    const bool dimmed = PinDimmed(nodegraph::PinDirection::Input, 0) &&
                        PinDimmed(nodegraph::PinDirection::Output, 0);
    return PaintPinIcon(list, layer, geometry, content_.outputs[0].kind, connected, RerouteColor(),
                        layout_.outputs[0].icon, dimmed);
}

Result<void> GraphNodeElement::PaintIssueRow(ui::PaintList& list, int32 layer,
                                             const ui::Geometry& geometry) const noexcept {
    // 핀 목록 문제·오류 표지는 빨강, 경고 표지는 노랑이다.
    if (!layout_.hasError) {
        return Result<void>::Success();
    }

    const LinearColor row = IssueIsWarning() ? style_.warningRowColor : style_.errorRowColor;
    // 맨 아래 줄이면 본문처럼 아래 모서리를 둥글게 한다(GD-V34).
    // 재경유 점과 연결 노드는 본문이 없어 네 모서리가 모두 둥글다.
    const float radius = BodyCornerRadius();
    const float top = content_.ShowsTitle() ? 0.0f : radius;
    const Vec4 corners = layout_.hasAdvancedArrow ? Vec4{} : Vec4{top, top, radius, radius};
    if (auto painted =
            list.TryAddBrush(BoxGeometry(geometry, layout_.error), FillBrush(corners), row, layer);
        !painted) {
        return painted;
    }

    // 앞 아이콘은 공용 알림 아이콘을 줄 글자색으로 칠한다(MEG8 — UE Icons.Error·Warning).
    const bool warning = IssueIsWarning();
    const float iconSize = style_.issueIconSize;
    ui::StyleBrush iconBrush = ui::StyleBrush::SvgForeground(
        warning ? ui::icons::Warning : ui::icons::Error, Vec2{iconSize, iconSize});
    iconBrush.fill =
        ui::ColorRef::Specified(warning ? style_.warningTextColor : style_.errorTextColor);
    const Vec2 iconMin{layout_.error.min.x + style_.issuePadding.left,
                       layout_.error.Center().y - iconSize * 0.5f};
    if (auto painted = list.TryAddBrush(
            BoxGeometry(geometry, Box2<float>(iconMin, iconMin + Vec2{iconSize, iconSize})),
            iconBrush.Resolve(list.Theme(), list.ColorContext()), LinearColor{1, 1, 1, 1}, layer);
        !painted) {
        return painted;
    }

    return Result<void>::Success();
}

Result<void> GraphNodeElement::PaintArrowButton(ui::PaintList& list, int32 layer,
                                                const ui::Geometry& geometry,
                                                const Box2<float>& box, bool open,
                                                GraphAdvancedArrowState state) const noexcept {
    return PaintButton(list, layer, geometry, box,
                       open ? ui::icons::ChevronUp : ui::icons::ChevronDown, false, state);
}

Result<void> GraphNodeElement::PaintButton(ui::PaintList& list, int32 layer,
                                           const ui::Geometry& geometry, const Box2<float>& box,
                                           const ui::VectorImageKey& icon, bool lit,
                                           GraphAdvancedArrowState state) const noexcept {
    if (auto painted = PaintButtonFill(list, layer, geometry, box, state); !painted) {
        return painted;
    }

    const float iconSize = style_.advancedArrowIconSize;
    const Vec2 iconMin = box.Center() - Vec2{iconSize, iconSize} * 0.5f;
    return PaintButtonIcon(list, layer, geometry,
                           Box2<float>(iconMin, iconMin + Vec2{iconSize, iconSize}), icon, lit,
                           state);
}

Result<void> GraphNodeElement::PaintAddPin(ui::PaintList& list, int32 layer,
                                           const ui::Geometry& geometry,
                                           const GraphAddPinLayout& button,
                                           GraphAdvancedArrowState state) const noexcept {
    // 핀 이름처럼 Low 이하에서는 그리지 않는다(자리는 남는다).
    if (!button.isShown || detail_ <= GraphDetail::Low) {
        return Result<void>::Success();
    }

    if (auto painted = PaintButtonFill(list, layer, geometry, button.box, state); !painted) {
        return painted;
    }

    return PaintButtonIcon(list, layer, geometry, button.icon, ui::icons::PlusCircle, false, state);
}

Result<void> GraphNodeElement::PaintButtonFill(ui::PaintList& list, int32 layer,
                                               const ui::Geometry& geometry, const Box2<float>& box,
                                               GraphAdvancedArrowState state) const noexcept {
    // 단추 바탕은 아이콘 아래 층이다(11.4.11절 ME0c — UE RoundedSelection_16x).
    if (state != GraphAdvancedArrowState::Normal) {
        const LinearColor fill = state == GraphAdvancedArrowState::Pressed
                                     ? style_.advancedArrowPressedColor
                                     : style_.advancedArrowHoverColor;
        const float radius = style_.advancedArrowHoverRadius;
        if (auto painted =
                list.TryAddBrush(BoxGeometry(geometry, box),
                                 FillBrush(Vec4{radius, radius, radius, radius}), fill, layer);
            !painted) {
            return painted;
        }
    }

    return Result<void>::Success();
}

Result<void> GraphNodeElement::PaintButtonIcon(ui::PaintList& list, int32 layer,
                                               const ui::Geometry& geometry, const Box2<float>& box,
                                               const ui::VectorImageKey& icon, bool lit,
                                               GraphAdvancedArrowState state) const noexcept {
    ui::StyleBrush image = ui::StyleBrush::SvgForeground(icon, box.Size());
    // 바탕이 깔리면(hover·누름) 흰색으로 올린다(11.4.11절 ME0c — 밝은 바탕 위 대비).
    const LinearColor iconColor = lit || state != GraphAdvancedArrowState::Normal
                                      ? style_.advancedArrowActiveIconColor
                                      : style_.pinTextColor;
    image.fill = ui::ColorRef::Specified(
        content_.disabled ? WithAlpha(iconColor, style_.disabledPinTextAlpha) : iconColor);
    return list.TryAddBrush(BoxGeometry(geometry, box),
                            image.Resolve(list.Theme(), list.ColorContext()),
                            LinearColor{1, 1, 1, 1}, layer);
}

Result<void> GraphNodeElement::OnPaint(ui::PaintList& list, int32 layer) const noexcept {
    const ui::Geometry& geometry = GetGeometry();
    const Vec2 size = layout_.size;
    if (size.x <= 0.0f || size.y <= 0.0f) {
        return Result<void>::Success();
    }

    const bool disabled = content_.disabled;
    const float radius = layout_.cornerRadius;
    const Vec4 allCorners = AllCorners(radius);

    // 선택 노드는 노드 층의 공통 그림자 대신 자기 그림자와 선택 테두리를 그린다(NG5c — 선택 노드가
    // 위에 그려지므로 그림자도 함께 위로 온다). 그림자·테두리는 LowestDetail에서도 그린다(GD-V17).
    // 재경유 점은 본문이 없어 그림자도 없다(GD-V121).
    if (selected_ && content_.ShowsTitle() && style_.shadowSize > 0.0f) {
        ui::PaintBoxShadow shadow;
        shadow.blur = style_.shadowSize;
        shadow.color = style_.shadowColor;
        if (auto painted = list.TryAddBoxShadow(BoxGeometry(geometry, Box2<float>({0, 0}, size)),
                                                allCorners, shadow, layer);
            !painted) {
            return painted;
        }
    }

    if (hovered_ && !selected_ && style_.hoverOutlineWidth > 0.0f) {
        // hover 테두리는 본문 바로 바깥이다(MEG6 — 안쪽으로 그려지는 외곽선이라 두께만큼 넓힌다).
        const float spread = style_.hoverOutlineWidth;
        const ui::Brush outline =
            OutlineBrush(radius + spread, style_.hoverOutlineColor, style_.hoverOutlineWidth);
        if (auto painted = list.TryAddBrush(
                BoxGeometry(geometry,
                            Box2<float>({-spread, -spread}, {size.x + spread, size.y + spread})),
                outline, LinearColor{1, 1, 1, 1}, layer);
            !painted) {
            return painted;
        }
    }

    if (selected_) {
        // 외곽선은 상자 안쪽으로 그려지므로 상자를 간격 + 두께만큼 넓힌다.
        const float spread = style_.selectionOutlineGap + style_.selectionOutlineWidth;
        const ui::Brush outline =
            OutlineBrush(radius + spread, style_.selectionColor, style_.selectionOutlineWidth);
        if (auto painted = list.TryAddBrush(
                BoxGeometry(geometry,
                            Box2<float>({-spread, -spread}, {size.x + spread, size.y + spread})),
                outline, LinearColor{1, 1, 1, 1}, layer);
            !painted) {
            return painted;
        }
    }

    // 말풍선 바탕(노드 위).
    if (BubbleShown()) {
        const Vec2 text = bubbleLabel_->GetDesiredSize();
        const float pad = style_.bubblePadding;
        const Box2<float> bubble({0.0f, -style_.bubbleGap - pad * 2.0f - text.y},
                                 {text.x + pad * 2.0f, -style_.bubbleGap});
        const float corner = style_.bubbleCornerRadius;
        const ui::Brush brush =
            ui::Brush::RoundedBox(style_.bubbleColor, Vec4{corner, corner, corner, corner},
                                  style_.bubbleBorderColor, style_.bubbleBorderWidth);
        if (auto painted = list.TryAddBrush(BoxGeometry(geometry, bubble), brush,
                                            LinearColor{1, 1, 1, 1}, layer);
            !painted) {
            return painted;
        }
    }

    if (content_.reroute) {
        if (auto painted = PaintPinCues(list, layer, geometry); !painted) {
            return painted;
        }

        if (auto painted = PaintReroute(list, layer, geometry); !painted) {
            return painted;
        }

        return PaintIssueRow(list, layer, geometry);
    }

    if (content_.form == GraphNodeForm::Border) {
        return PaintBorderNode(list, layer, geometry);
    }

    if (content_.form == GraphNodeForm::Link) {
        return PaintLinkNode(list, layer, geometry);
    }

    // 본문은 노드 전체 모양(네 모서리 둥긂)을 겹치지 않는 영역으로 잘라 칠한다(MEG2·MEG3 — 제목
    // 칸, 핀 영역의 입력 열·출력 열, 그 밖의 본문). 같은 모양의 조각이라 어느 영역이든 바깥
    // 모서리가 본문 반경을 따르고, 겹치지 않으므로 비활성 알파가 영역마다 같다.
    const ui::Geometry bodyGeometry = BoxGeometry(geometry, Box2<float>({0, 0}, size));
    const ui::Brush bodyBrush = FillBrush(allCorners);
    const auto fill = [&](const Box2<float>& region, LinearColor color) noexcept -> Result<void> {
        if (!(region.max.x > region.min.x) || !(region.max.y > region.min.y)) {
            return Result<void>::Success();
        }

        return list.TryAddBrushRegion(bodyGeometry, bodyBrush, color, layer, region);
    };
    const auto faded = [&](LinearColor color) noexcept {
        return disabled ? WithAlpha(color, style_.disabledBodyAlpha) : color;
    };
    const Box2<float>& title = layout_.title;
    const Box2<float>& pins = layout_.pinArea;
    const float split = math::Clamp(layout_.columnSplit, 0.0f, size.x);
    const float pinsTop = math::Max(pins.min.y, title.max.y);
    const float pinsBottom = math::Max(pins.max.y, pinsTop);
    const Box2<float> regions[] = {
        title,
        Box2<float>({0.0f, title.max.y}, {size.x, pinsTop}),
        Box2<float>({0.0f, pinsTop}, {split, pinsBottom}),
        Box2<float>({split, pinsTop}, {size.x, pinsBottom}),
        Box2<float>({0.0f, pinsBottom}, size),
    };
    const LinearColor colors[] = {
        previewed_ ? style_.previewedTitleColor : style_.titleBackgroundColor,
        style_.bodyColor,
        style_.bodyColor,
        style_.outputColumnColor,
        style_.bodyColor,
    };
    for (usize index = 0; index < sizeof(regions) / sizeof(regions[0]); ++index) {
        if (auto painted = fill(regions[index], faded(colors[index])); !painted) {
            return painted;
        }
    }

    // 열 구분선(MEG2 — 두 열이 다 있을 때만).
    if (split > 0.0f && split < size.x && pinsBottom > pinsTop &&
        style_.columnDividerWidth > 0.0f) {
        const float half = style_.columnDividerWidth * 0.5f;
        if (auto painted = fill(Box2<float>({split - half, pinsTop}, {split + half, pinsBottom}),
                                faded(style_.columnDividerColor));
            !painted) {
            return painted;
        }
    }

    // 제목 칸 아래 구분선이다(MEG3 — 위 가장자리 띠는 테두리 뒤에 그린다).
    if (style_.titleDividerWidth > 0.0f) {
        const float width =
            math::Min(ui::WholePixels(geometry, style_.titleDividerWidth), title.Size().y);
        const Box2<float> divider({title.min.x, title.max.y - width}, title.max);
        if (auto painted = fill(divider, faded(style_.titleDividerColor)); !painted) {
            return painted;
        }
    }

    if (auto painted = PaintPinCues(list, layer, geometry); !painted) {
        return painted;
    }

    // 핀 그림.
    for (usize index = 0; index < content_.inputs.Size() && index < layout_.inputs.Size();
         ++index) {
        if (auto painted =
                PaintPin(list, layer, geometry, content_.inputs[index], layout_.inputs[index],
                         PinDimmed(nodegraph::PinDirection::Input, index));
            !painted) {
            return painted;
        }
    }

    for (usize index = 0; index < content_.outputs.Size() && index < layout_.outputs.Size();
         ++index) {
        if (auto painted =
                PaintPin(list, layer, geometry, content_.outputs[index], layout_.outputs[index],
                         PinDimmed(nodegraph::PinDirection::Output, index));
            !painted) {
            return painted;
        }
    }

    // 비활성 띠: 맨 아래 줄(오류 줄·고급 화살표 줄 없음)이면 본문 아래 모서리를 따라 둥글게 한다 —
    // 띠는 좌우 여백만큼 안쪽이라 반경도 그만큼 줄인다(GD-V34).
    if (layout_.hasBanner) {
        const float bannerRadius = math::Max(radius - style_.bannerHorizontalPadding, 0.0f);
        const Vec4 bannerCorners = layout_.hasError || layout_.hasAdvancedArrow
                                       ? Vec4{}
                                       : Vec4{0.0f, 0.0f, bannerRadius, bannerRadius};
        if (auto painted =
                list.TryAddBrush(BoxGeometry(geometry, layout_.banner), FillBrush(bannerCorners),
                                 style_.disabledBannerColor, layer);
            !painted) {
            return painted;
        }
    }

    if (auto painted = PaintIssueRow(list, layer, geometry); !painted) {
        return painted;
    }

    // 테두리는 제목 칸·아래 줄 위에 그린다(안쪽으로 그려지는 외곽선 — GD-V31).
    if (style_.bodyBorderWidth > 0.0f) {
        const LinearColor border = disabled
                                       ? WithAlpha(style_.bodyBorderColor, style_.disabledBodyAlpha)
                                       : style_.bodyBorderColor;
        const ui::Brush outline = ui::Brush::RoundedBox(LinearColor{0, 0, 0, 0}, allCorners, border,
                                                        style_.bodyBorderWidth);
        if (auto painted = list.TryAddBrush(BoxGeometry(geometry, Box2<float>({0, 0}, size)),
                                            outline, LinearColor{1, 1, 1, 1}, layer);
            !painted) {
            return painted;
        }
    }

    // 제목 칸 위 가장자리의 도메인 제목색 띠다(MEG3 — 그라데이션 없음, Lowest도 같은 칸이 글자
    // 대신이다). 본문 모양의 조각이라 위 모서리 곡선을 따른다. 테두리보다 나중에 그린다 — 테두리가
    // 띠의 첫 픽셀을 덮으면 축소 화면의 1픽셀 띠가 통째로 가려진다.
    if (style_.titleStripeHeight > 0.0f) {
        const LinearColor stripe =
            disabled ? WithAlpha(content_.titleColor, style_.disabledTitleTextAlpha)
                     : content_.titleColor;
        const float height = ui::WholePixels(geometry, style_.titleStripeHeight);
        const Box2<float> band(title.min,
                               {title.max.x, title.min.y + math::Min(height, title.Size().y)});
        if (auto painted = fill(band, stripe); !painted) {
            return painted;
        }
    }

    // 고급 핀 화살표: 접혀 있으면 아래, 펼쳤으면 위 chevron 아이콘이다(UE SGraphNode::
    // GetAdvancedViewArrow — Icons.ChevronDown·ChevronUp, 11.4.10절 ME0b). 줄 가운데에 둔다.
    if (layout_.hasAdvancedArrow) {
        if (auto painted =
                PaintArrowButton(list, layer, geometry, layout_.advancedArrow,
                                 content_.showAdvanced, ButtonState(GraphNodeButton::AdvancedPins));
            !painted) {
            return painted;
        }
    }

    // 제목의 접는 화살표다(11.4.17절 — UE SGraphNodeMaterialBase::CreateTitleRightWidget). 제목
    // 글자처럼 Lowest에서는 그리지 않는다.
    if (layout_.hasBodyArrow && detail_ != GraphDetail::Lowest) {
        if (auto painted = PaintArrowButton(list, layer, geometry, layout_.bodyArrow,
                                            content_.bodyShown, ButtonState(GraphNodeButton::Body));
            !painted) {
            return painted;
        }
    }

    // 눈 단추다(GD-V144).
    if (layout_.hasPreviewButton && detail_ != GraphDetail::Lowest) {
        if (auto painted =
                PaintButton(list, layer, geometry, layout_.previewButton, graph_icons::PreviewNode,
                            previewed_, ButtonState(GraphNodeButton::Preview));
            !painted) {
            return painted;
        }
    }

    // 편집기가 둔 단추다(11.4.18절).
    if (layout_.hasMenuButton && detail_ != GraphDetail::Lowest) {
        if (auto painted = PaintButton(list, layer, geometry, layout_.menuButton, ui::icons::Menu,
                                       previewed_, ButtonState(GraphNodeButton::Menu));
            !painted) {
            return painted;
        }
    }

    if (auto painted = PaintAddPin(list, layer, geometry, layout_.addInput,
                                   ButtonState(GraphNodeButton::AddInput));
        !painted) {
        return painted;
    }

    if (auto painted = PaintAddPin(list, layer, geometry, layout_.addOutput,
                                   ButtonState(GraphNodeButton::AddOutput));
        !painted) {
        return painted;
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
