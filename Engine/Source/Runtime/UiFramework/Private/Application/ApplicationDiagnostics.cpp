#include <UiFramework/Application/Application.h>

#include <Core/Diagnostics/Log.h>
#include <UiCore/PaintList.h>
#include <UiCore/Style.h>
#include <UiCore/Styles/CoreStyles.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogInputPreprocessor{"UiFramework"};
// 전처리기 칸 배열의 빈 칸 번호다(등록 번호는 1부터 — 48.4절).
constexpr uint64 EmptyInputPreprocessorSlot = 0;

// 위치 번호가 칸 배열 크기를 넘치게 하지 않는지다(빈 칸과 항목 하나를 더해도 usize 안).
bool InputPreprocessorPriorityFits(usize priority, usize slots) noexcept {
    return priority == IndexNone || (slots < MaxSize - 1 && priority < MaxSize - slots - 1);
}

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

Result<uint64> Application::AddInputPreprocessor(InputPreprocessor&& preprocessor,
                                                 InputPreprocessorKey key) noexcept {
    if (!preprocessor.IsBound() || static_cast<usize>(key.stage) >= InputPreprocessorStageCount ||
        !InputPreprocessorPriorityFits(key.priority, inputPreprocessors_.Size() +
                                                         pendingInputPreprocessors_.Size())) {
        return Result<uint64>::Failure(ErrorCode::InvalidArgument);
    }

    const uint64 id = nextInputPreprocessor_;
    if (previewingInput_) {
        // 알림 중에는 칸 배열을 늘리지 않는다(실행 중인 delegate가 옮겨지지 않게). 순회가 끝나면
        // 넣는다(UE ProcessorsPendingAddition).
        auto stored = pendingInputPreprocessors_.TryPushBack({id, key, Move(preprocessor)});
        if (!stored) {
            return Result<uint64>::Failure(stored.Error());
        }
    } else if (auto inserted = InsertInputPreprocessor(id, key, preprocessor); !inserted) {
        return Result<uint64>::Failure(inserted.Error());
    }

    ++nextInputPreprocessor_;
    return Result<uint64>::Success(id);
}

void Application::RemoveInputPreprocessor(uint64 id) noexcept {
    // 0은 빈 칸 표지라 등록 번호가 아니다.
    if (id == EmptyInputPreprocessorSlot) {
        return;
    }

    // 아직 넣지 않은 미룬 등록이면 넣지 않는다.
    for (usize i = 0; i < pendingInputPreprocessors_.Size(); ++i) {
        if (pendingInputPreprocessors_[i].id == id) {
            (void)pendingInputPreprocessors_.TryRemoveAt(i);
            return;
        }
    }

    for (usize i = 0; i < inputPreprocessors_.Size(); ++i) {
        if (inputPreprocessors_[i].id != id) {
            continue;
        }

        // 알림 중이면 표시만 하고(이 사건부터 부르지 않는다) 알림이 끝난 뒤 지운다. 지우면 그
        // 구간의 뒤 칸이 당겨진다(UE TArray::Remove).
        if (previewingInput_) {
            inputPreprocessors_[i].removed = true;
        } else {
            (void)inputPreprocessors_.TryRemoveAt(i);
        }

        return;
    }
}

Result<void> Application::InsertInputPreprocessor(uint64 id, InputPreprocessorKey key,
                                                  InputPreprocessor& preprocessor) noexcept {
    const usize size = inputPreprocessors_.Size();
    usize begin = 0;
    while (begin < size && inputPreprocessors_[begin].stage < key.stage) {
        ++begin;
    }

    usize end = begin;
    while (end < size && inputPreprocessors_[end].stage == key.stage) {
        ++end;
    }

    // UE AddInternal: 위치가 없으면 구간 끝, 칸 수 이상이면 칸 수를 위치로 늘린 뒤(빈 칸) 그
    // 자리, 아니면 그 자리에 끼운다.
    const usize count = end - begin;
    usize padding = 0;
    usize position = end;
    if (key.priority != IndexNone) {
        if (!InputPreprocessorPriorityFits(key.priority, size)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (key.priority >= count) {
            padding = key.priority - count;
            position = end + padding;
        } else {
            position = begin + key.priority;
        }
    }

    // 크기를 먼저 확보하므로 아래 끼우기는 실패하지 않는다(반쯤 들어가지 않는다).
    if (auto reserved = inputPreprocessors_.TryEnsureCapacity(size + padding + 1); !reserved) {
        return reserved;
    }

    for (usize i = 0; i < padding; ++i) {
        (void)inputPreprocessors_.TryInsert(
            InputPreprocessorEntry{EmptyInputPreprocessorSlot, key.stage, {}, false}, end + i);
    }

    (void)inputPreprocessors_.TryInsert(
        InputPreprocessorEntry{id, key.stage, Move(preprocessor), false}, position);
    return Result<void>::Success();
}

void Application::FlushPendingInputPreprocessors() noexcept {
    usize done = 0;
    for (; done < pendingInputPreprocessors_.Size(); ++done) {
        PendingInputPreprocessor& pending = pendingInputPreprocessors_[done];
        auto inserted = InsertInputPreprocessor(pending.id, pending.key, pending.preprocessor);
        if (inserted) {
            continue;
        }

        // 위치가 맞지 않으면 다시 해도 같으므로 버린다. 그 밖(메모리)은 다음 사건 앞에서 다시
        // 넣는다(돌려준 번호가 조용히 사라지지 않게 — 48.4절).
        if (inserted.Error() == ErrorCode::InvalidArgument) {
            Log::Error(LogInputPreprocessor,
                       "Input preprocessor {Id} added while previewing input has a priority that "
                       "no longer fits and is dropped",
                       pending.id);
            continue;
        }

        Log::Error(LogInputPreprocessor,
                   "Input preprocessor {Id} added while previewing input could not be inserted "
                   "({Error}); it is retried before the next event",
                   pending.id, ErrorCodeName(inserted.Error()));
        break;
    }

    if (done > 0) {
        (void)pendingInputPreprocessors_.TryRemoveAt(0, done);
    }
}

bool Application::PreviewInput(const InputPreview& input) noexcept {
    if (previewingInput_) {
        return false;
    }

    // 앞 사건 뒤 넣지 못한 미룬 등록을 먼저 넣는다.
    if (!pendingInputPreprocessors_.IsEmpty()) {
        FlushPendingInputPreprocessors();
    }

    if (inputPreprocessors_.IsEmpty()) {
        return false;
    }

    previewingInput_ = true;
    bool consumed = false;
    for (usize i = 0; i < inputPreprocessors_.Size() && !consumed; ++i) {
        const InputPreprocessorEntry& entry = inputPreprocessors_[i];
        // 빈 칸과 이 사건 중 뗀 전처리기는 건너뛴다.
        if (entry.id != EmptyInputPreprocessorSlot && !entry.removed) {
            consumed = entry.preprocessor.Execute(input);
        }
    }

    previewingInput_ = false;
    for (usize i = inputPreprocessors_.Size(); i > 0; --i) {
        if (inputPreprocessors_[i - 1].removed) {
            (void)inputPreprocessors_.TryRemoveAt(i - 1);
        }
    }

    if (!pendingInputPreprocessors_.IsEmpty()) {
        FlushPendingInputPreprocessors();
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
