#include "GraphPinValueEditor.h"
#include "GraphPinValueRead.h"

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <GraphView/GraphPinValueField.h>
#include <Localization/Loc.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace graph_pin_value_field {

constexpr TextLiteral ConnectedText = Loc("GraphView.PinValue.Connected", "Connected");

ui::Geometry MiddleOf(const ui::Geometry& parent, float y, Vec2 size) noexcept {
    return parent.MakeChild(size, ui::AffineTransform2D{1, 0, 0, 1, 0, y}, {}, {});
}

} // namespace graph_pin_value_field

GraphPinValueField::GraphPinValueField(Allocator& allocator) noexcept
    : Element(allocator), allocator_(allocator), writer_(allocator, this) {
}

GraphPinValueField::~GraphPinValueField() noexcept {
    Detach();
}

void GraphPinValueField::Detach() noexcept {
    if (editor_) {
        editor_->Detach();
    }

    writer_.End(false);
    args_.model.Reset();
    args_.assetField = {};
}

Result<void> GraphPinValueField::Initialize(GraphPinValueFieldArgs&& args) noexcept {
    if (connected_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!args.model || !args.shaper || !(args.fontSize > 0.0f)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto label = ui::MakePlainLabel(allocator_, args.shaper,
                                    Text(graph_pin_value_field::ConnectedText), args.fontSize);
    if (!label) {
        return Result<void>::Failure(label.Error());
    }

    label.Value()->SetColor(ui::ColorRef{ui::ColorSource::SubduedForeground});
    label.Value()->SetVisibility(ui::Visibility::Collapsed);
    if (auto added = TryAddChild(label.Value()); !added) {
        return added;
    }

    connected_ = Move(label.Value());
    args_ = Move(args);
    return Refresh();
}

Result<void> GraphPinValueField::Refresh() noexcept {
    if (!args_.model) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    GraphPinValueShown shown;
    if (auto read = args_.model->Read(); read) {
        // 닫힌 모델이면 읽지 못한다. 핀이 없는 것과 같다.
        if (auto filled = ReadGraphPinValue(allocator_, read.Value().View(), args_.place,
                                            args_.model->IsReadOnly(), shown);
            !filled) {
            return filled;
        }
    }

    connected_->SetVisibility(shown.isConnected ? ui::Visibility::HitTestInvisible
                                                : ui::Visibility::Collapsed);
    if (shown.isConnected || shown.value.info.kind == nodegraph::GraphPinValueKind::None) {
        DropEditor();
        InvalidateLayout();
        return Result<void>::Success();
    }

    if (editor_ && editor_->Reusable(args_.place.pin, shown.value.info)) {
        return editor_->Refresh(shown.value);
    }

    DropEditor();
    auto made = SharedPtr<GraphPinValueEditor>::TryMake(allocator_, allocator_, args_.shaper,
                                                        args_.platform);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    GraphNodeStyle style;
    style.pinValueFont.size = args_.fontSize;
    made.Value()->UseThemeLook();
    made.Value()->SetSink(this, args_.place.node);
    if (auto ready = made.Value()->Initialize(args_.place.pin, shown.value, style); !ready) {
        made.Value()->Detach();
        return ready;
    }

    if (auto added = TryAddChild(made.Value()); !added) {
        made.Value()->Detach();
        return added;
    }

    editor_ = Move(made.Value());
    InvalidateLayout();
    return Result<void>::Success();
}

void GraphPinValueField::DropEditor() noexcept {
    if (!editor_) {
        return;
    }

    editor_->Detach();
    (void)RemoveChild(*editor_);
    editor_ = {};
}

bool GraphPinValueField::ShowsConnected() const noexcept {
    return connected_ && connected_->GetVisibility() != ui::Visibility::Collapsed;
}

ui::Element* GraphPinValueField::ValueEditor() const noexcept {
    return editor_.Get();
}

Vec2 GraphPinValueField::ComputeDesiredSize(float) const noexcept {
    if (editor_) {
        return editor_->GetDesiredSize();
    }

    return ShowsConnected() ? connected_->GetDesiredSize() : Vec2{};
}

Result<void> GraphPinValueField::Arrange(const ui::Geometry& geometry) noexcept {
    using namespace graph_pin_value_field;
    SetGeometry(geometry);
    if (editor_) {
        // 칸은 폭을 채운다. 체크만 제 크기다(줄 전체를 누르는 자리로 만들지 않는다).
        const Vec2 desired = editor_->GetDesiredSize();
        const bool isCheck = editor_->Kind() == nodegraph::GraphPinValueKind::Bool;
        const float width = isCheck ? math::Min(desired.x, geometry.size.x) : geometry.size.x;
        const float height = desired.y;
        return editor_->ArrangeIfNeeded(
            MiddleOf(geometry, (geometry.size.y - height) * 0.5f, {width, height}));
    }

    if (!ShowsConnected()) {
        return Result<void>::Success();
    }

    const float height = connected_->GetDesiredSize().y;
    return connected_->ArrangeIfNeeded(
        MiddleOf(geometry, (geometry.size.y - height) * 0.5f, {geometry.size.x, height}));
}

GraphPinValueCommit
GraphPinValueField::CommitPinValue(Guid, Name, const nodegraph::GraphPinValue& value) noexcept {
    return writer_.Commit(args_.model, args_.place, value);
}

bool GraphPinValueField::BeginPinValueInteraction(Guid node, Name,
                                                  nodegraph::GraphPinValueKind kind) noexcept {
    return writer_.Begin(args_.model, node, kind);
}

GraphPinValueCommit
GraphPinValueField::UpdatePinValueInteraction(Guid, Name,
                                              const nodegraph::GraphPinValue& value) noexcept {
    return writer_.Update(args_.model, args_.place, value);
}

void GraphPinValueField::EndPinValueInteraction(bool commit) noexcept {
    writer_.End(commit);
}

bool GraphPinValueField::ReturnPinValueFocus(uint32) noexcept {
    // 돌아갈 캔버스가 없다. Esc는 글 칸이 스스로 되돌린다.
    return false;
}

Result<GraphAssetField> GraphPinValueField::MakeAssetField(GraphAssetFieldArgs&& args) noexcept {
    return args_.assetField.IsBound() ? args_.assetField.Execute(Move(args))
                                      : Result<GraphAssetField>::Success({});
}

} // namespace rocks::editor
