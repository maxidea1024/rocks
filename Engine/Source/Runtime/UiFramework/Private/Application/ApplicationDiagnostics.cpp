#include <UiFramework/Application/Application.h>

#include <UiCore/PaintList.h>
#include <UiCore/Style.h>
#include <UiCore/Styles/CoreStyles.h>

namespace rocks::ui {

namespace {

// 진단 강조 테두리 두께다(Docs/Design/UiToolkit 44.3절 — 창 픽셀, 요소 안쪽으로 그린다).
constexpr float DebugHighlightThickness = 2.0f;

// 진단 강조 층이다(44.3절). 호스트 Overlay의 전체 크기를 받고 입력을 받지 않는다. 그리기 때 대상의
// 지금 geometry 안쪽 가장자리에 테두리 네 변을 그리고 그 geometry를 기억한다(앱이 그리기 전에
// 바뀌었는지 묻는다).
class DebugHighlightLayer final : public Element {
    ROCKS_UI_ELEMENT(DebugHighlightLayer, Element)

public:
    DebugHighlightLayer(Allocator& allocator, const WeakPtr<Element>& target) noexcept
        : Element(allocator), target_(target) {
        SetVisibility(Visibility::HitTestInvisible);
    }

    Vec2 ComputeDesiredSize(float) const noexcept override {
        return {};
    }

    Result<void> Arrange(const Geometry& area) noexcept override {
        SetGeometry(area);
        return Result<void>::Success();
    }

    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override {
        const SharedPtr<Element> target = target_.Lock();
        if (!target) {
            return Result<void>::Success();
        }

        const Geometry& geometry = target->GetGeometry();
        painted_ = geometry;
        const Vec2 size = geometry.size;
        const float thickness =
            math::Min(DebugHighlightThickness, math::Min(size.x, size.y) * 0.5f);
        if (!(thickness > 0.0f)) {
            return Result<void>::Success();
        }

        const Brush brush =
            StyleBrush::Color(ThemeSlot::Select).Resolve(list.Theme(), list.ColorContext());
        // 위·아래·왼쪽·오른쪽 변이다(로컬 좌표 — 요소 변환을 따른다).
        const Vec2 offsets[] = {
            {0, 0}, {0, size.y - thickness}, {0, thickness}, {size.x - thickness, thickness}};
        const Vec2 sizes[] = {{size.x, thickness},
                              {size.x, thickness},
                              {thickness, size.y - 2 * thickness},
                              {thickness, size.y - 2 * thickness}};
        for (usize edge = 0; edge < 4; ++edge) {
            const Geometry part = geometry.MakeChild(
                sizes[edge], {1, 0, 0, 1, offsets[edge].x, offsets[edge].y}, {}, {});
            if (auto added = list.TryAddBrush(part, brush, LinearColor{1, 1, 1, 1}, layer);
                !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    // 마지막 그리기 뒤 대상 geometry가 바뀌었는지다.
    bool TargetMoved() const noexcept {
        const SharedPtr<Element> target = target_.Lock();
        return target && !(target->GetGeometry() == painted_);
    }

private:
    WeakPtr<Element> target_;
    mutable Geometry painted_{};
};

// 팝업 호스트가 층을 닫을 때 부른다(anchor 하위 트리 제거 등). 앱은 다음 그리기 전에 층이 붙어
// 있지 않은 것을 보고 강조를 지운다.
void CloseDebugHighlight(Element&) noexcept {
}

} // namespace

Result<uint64> Application::AddInputPreprocessor(InputPreprocessor&& preprocessor) noexcept {
    if (!preprocessor.IsBound()) {
        return Result<uint64>::Failure(ErrorCode::InvalidArgument);
    }

    // 알림 중에는 배열을 늘리지 않는다(실행 중인 delegate가 옮겨지지 않게).
    if (previewingInput_) {
        return Result<uint64>::Failure(ErrorCode::Busy);
    }

    const uint64 id = nextInputPreprocessor_++;
    auto stored = inputPreprocessors_.TryPushBack({id, Move(preprocessor), false});
    if (!stored) {
        return Result<uint64>::Failure(stored.Error());
    }

    return Result<uint64>::Success(id);
}

void Application::RemoveInputPreprocessor(uint64 id) noexcept {
    for (usize i = 0; i < inputPreprocessors_.Size(); ++i) {
        if (inputPreprocessors_[i].id != id) {
            continue;
        }

        // 알림 중이면 표시만 하고(이 사건부터 부르지 않는다) 알림이 끝난 뒤 지운다.
        if (previewingInput_) {
            inputPreprocessors_[i].removed = true;
        } else {
            (void)inputPreprocessors_.TryRemoveAt(i);
        }

        return;
    }
}

bool Application::PreviewInput(const InputPreview& input) noexcept {
    if (inputPreprocessors_.IsEmpty() || previewingInput_) {
        return false;
    }

    previewingInput_ = true;
    bool consumed = false;
    for (usize i = 0; i < inputPreprocessors_.Size() && !consumed; ++i) {
        if (!inputPreprocessors_[i].removed) {
            consumed = inputPreprocessors_[i].preprocessor.Execute(input);
        }
    }

    previewingInput_ = false;
    for (usize i = inputPreprocessors_.Size(); i > 0; --i) {
        if (inputPreprocessors_[i - 1].removed) {
            (void)inputPreprocessors_.TryRemoveAt(i - 1);
        }
    }

    return consumed;
}

Result<void> Application::SetDebugHighlight(const WeakPtr<Element>& target) noexcept {
    const SharedPtr<Element> element = target.Lock();
    if (!element) {
        ClearDebugHighlight();
        return Result<void>::Success();
    }

    if (debugHighlightLayer_ && debugHighlightTarget_.Lock().Get() == element.Get()) {
        return Result<void>::Success();
    }

    if (!root_ || !element->IsWithin(*root_)) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    ClearDebugHighlight();
    auto layer = SharedPtr<DebugHighlightLayer>::TryMake(allocator_, allocator_, target);
    if (!layer) {
        return Result<void>::Failure(layer.Error());
    }

    // 닫히지 않는 층이다(DismissPopups·숨은 탭에도 남는다 — 44.3절 2).
    const PopupRequest request{.layer = layer.Value(),
                               .anchor = element,
                               .close = &CloseDebugHighlight,
                               .keepWhileHidden = true,
                               .dismissible = false,
                               .countsAsMenu = false};
    if (auto attached = AttachToolTip(request); !attached) {
        return attached;
    }

    debugHighlightLayer_ = layer.Value();
    debugHighlightTarget_ = target;
    return Result<void>::Success();
}

void Application::ClearDebugHighlight() noexcept {
    SharedPtr<Element> layer = Move(debugHighlightLayer_);
    debugHighlightTarget_ = {};
    if (layer) {
        if (Element* parent = layer->Parent()) {
            (void)parent->RemoveChild(*layer);
        }
    }
}

SharedPtr<Element> Application::DebugHighlightTarget() const noexcept {
    return debugHighlightLayer_ ? debugHighlightTarget_.Lock() : SharedPtr<Element>{};
}

void Application::PruneDebugHighlight() noexcept {
    if (!debugHighlightLayer_) {
        return;
    }

    const SharedPtr<Element> target = debugHighlightTarget_.Lock();
    // 대상이 사라졌거나 루트에서 떨어졌거나 호스트가 층을 닫았으면 지운다.
    if (!target || !root_ || !target->IsWithin(*root_) ||
        debugHighlightLayer_->Parent() == nullptr) {
        ClearDebugHighlight();
    }
}

void Application::RepaintMovedDebugHighlight() noexcept {
    if (debugHighlightLayer_ &&
        StaticElementCast<DebugHighlightLayer>(*debugHighlightLayer_).TargetMoved()) {
        debugHighlightLayer_->InvalidatePaint();
    }
}

} // namespace rocks::ui
