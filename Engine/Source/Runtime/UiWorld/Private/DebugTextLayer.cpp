#include <UiWorld/DebugTextLayer.h>

#include "DebugLineLayout.h"

#include <Core/Hash/TypeHash.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector4.h>
#include <Core/Move.h>
#include <Localization/Text.h>
#include <Platform/PlatformMath.h>
#include <UiCore/PaintList.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

// 디버그 글자 Element다(Docs/Design/EngineRuntime 45.3절).
namespace rocks::ui {

namespace {

// 그림자 거리다(UE FCanvasTextItem::EnableShadow).
constexpr float DebugShadowPixels = 1.0f;
constexpr LinearColor DebugShadowColor{0.0f, 0.0f, 0.0f, 1.0f};
// 글꼴 크기 단위(96 DPI 포인트)의 픽셀 수다.
constexpr float PixelsPerPoint = 96.0f / 72.0f;
// byte 하나가 차지할 수 있는 너비와 높이의 넉넉한 상한이다(em). 화면 왼쪽과 위로 벗어난 글자를
// 셰이핑하지 않고 거르는 데만 쓴다.
constexpr float MaxEmsPerByte = 4.0f;
// 줄 아래 막대의 높이와 채우지 않은 몫의 색이다(UE FGameplayDebuggerCategory_EQS).
constexpr float DebugBarPixels = 2.0f;
constexpr Color DebugBarRest(26, 26, 26);

Brush SolidBrush() noexcept {
    Brush brush;
    brush.mode = BrushMode::Image;
    return brush;
}

} // namespace

bool DebugTextView::IsValid() const noexcept {
    return viewProjection.IsFinite() && rectMin.IsFinite() && rectSize.IsFinite() &&
           rectSize.x > 0.0f && rectSize.y > 0.0f && math::IsFinite(uiScale) && uiScale > 0.0f &&
           math::IsFinite(textScale) && textScale > 0.0f;
}

DebugTextLayer::DebugTextLayer(Allocator& allocator) noexcept
    : Element(allocator), allocator_(allocator), slots_(allocator), lookup_(allocator),
      requests_(allocator), items_(allocator), next_(allocator), fills_(allocator),
      nextFills_(allocator) {
    SetVisibility(Visibility::HitTestInvisible);
    SetClipToBounds(true);
}

DebugTextLayer::~DebugTextLayer() noexcept = default;

void DebugTextLayer::SetTextShaper(SharedPtr<TextShaper> shaper) noexcept {
    if (shaper.Get() == shaper_.Get()) {
        return;
    }

    DropLabels();
    shaper_ = Move(shaper);
}

void DebugTextLayer::SetFont(const FontStyle& font) noexcept {
    FontStyle next = font;
    next.size = font_.size;
    if (!next.SameShaping(font_)) {
        DropLabels();
    }

    font_ = next;
}

FontStyle DebugTextLayer::FontOf(float fontSize) const noexcept {
    FontStyle font = font_;
    font.size = fontSize;
    return font;
}

void DebugTextLayer::DropLabels() noexcept {
    Clear();
    slots_.Clear();
    lineFontSize_ = 0.0f;
}

Result<void> DebugTextLayer::Show(const DebugTextView& view, Span<const DebugTextEntry> texts,
                                  const DebugTextBatch& batch) noexcept {
    if (!view.IsValid() || !shaper_) {
        Clear();
        return Result<void>::Failure(view.IsValid() ? ErrorCode::NotReady
                                                    : ErrorCode::InvalidArgument);
    }

    // 글꼴 언어가 바뀌었으면 같은 글도 새 글리프로 다시 셰이핑한다.
    const uint64 generation = shaper_->ShapingGeneration();
    const bool stale = generation != generation_;
    generation_ = generation;
    lineFontSize_ = stale ? 0.0f : lineFontSize_;
    for (Slot& slot : slots_) {
        slot.used = false;
        slot.reshaped = false;
        slot.fontSize = stale ? 0.0f : slot.fontSize;
    }

    ErrorCode failure = ErrorCode::None;
    auto shown = Gather(view, texts, batch, failure);
    if (shown) {
        shown = MatchLabels();
    }

    if (shown) {
        shown = FillLabels(failure);
    }

    if (shown) {
        PlaceAbove(view);
        shown = StackLines(view, batch);
    }

    if (shown) {
        shown = Commit(view);
    }

    // 글은 이 호출 동안만 유효하다.
    requests_.Clear();
    nextFills_.Clear();
    if (!shown) {
        Clear();
        return shown;
    }

    TrimSlots();
    return failure == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(failure);
}

void DebugTextLayer::Clear() noexcept {
    for (Slot& slot : slots_) {
        slot.used = false;
    }

    if (!items_.IsEmpty() || !fills_.IsEmpty()) {
        items_.Clear();
        fills_.Clear();
        InvalidatePaint();
    }

    TrimSlots();
}

bool DebugTextLayer::HasPendingText() const noexcept {
    for (const Slot& slot : slots_) {
        if (slot.used && slot.label->IsTextPending()) {
            return true;
        }
    }

    return false;
}

uint64 DebugTextLayer::KeyOf(StringView text, float fontSize, float shadowOffset) noexcept {
    const uint64 sized = HashCombine(HashStringBytes(text), platform::BitCast<uint32>(fontSize));
    return HashCombine(sized, platform::BitCast<uint32>(shadowOffset));
}

Result<void> DebugTextLayer::Gather(const DebugTextView& view, Span<const DebugTextEntry> texts,
                                    const DebugTextBatch& batch, ErrorCode& failure) noexcept {
    requests_.Clear();
    // 픽셀 크기로 셰이핑한다. 셰이퍼는 글꼴 크기를 정수 픽셀로 맞추므로, UI 배율로 나눈 크기로
    // 셰이핑하면 글자 폭과 줄 높이가 화면의 픽셀과 어긋난다. UI 배율은 놓을 때 푼다.
    const float fontSize = NormalFontSize * view.textScale;
    for (const DebugTextEntry& entry : texts) {
        Request request;
        request.text = entry.text.View();
        request.color = LinearColor::FromSRGB(entry.color);
        request.fontSize = fontSize * entry.fontScale;
        request.shadowOffset = entry.drawShadow ? DebugShadowPixels * view.textScale : 0.0f;
        if (auto added = GatherLabel(view, entry.location, Move(request)); !added) {
            return added;
        }
    }

    for (const DebugTextLabel& label : batch.Labels()) {
        Request request;
        request.text = batch.TextOf(label);
        request.color = LinearColor::FromSRGB(label.color);
        request.fontSize = fontSize;
        request.above = label.anchor == DebugTextAnchor::BottomCenter;
        if (auto added = GatherLabel(view, label.location, Move(request)); !added) {
            return added;
        }
    }

    return batch.Lines().IsEmpty() ? Result<void>::Success()
                                   : GatherLines(view, batch, fontSize, failure);
}

Result<void> DebugTextLayer::GatherLines(const DebugTextView& view, const DebugTextBatch& batch,
                                         float fontSize, ErrorCode& failure) noexcept {
    // 화면 밖의 줄은 셰이핑하지 않는다. 높이를 잰 값으로 미리 센다.
    const float lineHeight = LineHeightOf(fontSize, failure);
    DebugLineLayout layout(view, batch, lineHeight);
    for (usize index = 0; index < batch.Lines().Size(); ++index) {
        const DebugTextLine& line = batch.Lines()[index];
        const bool visible = layout.Next(line).visible;
        layout.Advance(lineHeight);
        if (!visible) {
            continue;
        }

        for (const DebugTextRun& run : batch.RunsOf(line)) {
            Request request;
            request.text = batch.TextOf(run);
            request.color = LinearColor::FromSRGB(run.color);
            request.fontSize = fontSize;
            request.line = index;
            request.runX = run.x;
            if (auto added = requests_.TryPushBack(Move(request)); !added) {
                return Result<void>::Failure(added.Error());
            }
        }
    }

    return Result<void>::Success();
}

Result<void> DebugTextLayer::GatherLabel(const DebugTextView& view, const Vec3d& location,
                                         Request&& request) noexcept {
    const auto clip = view.viewProjection.TransformVector4({location.x, location.y, location.z, 1});
    if (request.text.IsEmpty() || !clip.IsFinite() || clip.w <= 0.0) {
        return Result<void>::Success();
    }

    const double x = view.rectMin.x + (clip.x / clip.w + 1.0) * 0.5 * view.rectSize.x;
    const double y = view.rectMin.y + (1.0 - clip.y / clip.w) * 0.5 * view.rectSize.y;
    const double reach = static_cast<double>(request.text.ByteCount() + 1) * MaxEmsPerByte *
                         PixelsPerPoint * request.fontSize;
    // 글자가 자리에서 오른쪽과 아래로 뻗는 거리다. 위에 가운데 맞추면 왼쪽과 위로도 뻗는다.
    const double after = request.above ? reach : 0.0;
    const double below = request.above ? 0.0 : reach;
    // 비교를 뒤집어 쓰면 NaN이 통과한다.
    const bool visible = x > view.rectMin.x - reach &&
                         x < view.rectMin.x + view.rectSize.x + after &&
                         y > view.rectMin.y - below && y < view.rectMin.y + view.rectSize.y + after;
    if (!visible) {
        return Result<void>::Success();
    }

    // double의 끝자리 오차로 한 픽셀 밀리지 않게 float로 줄인 뒤 올린다(UE CeilToFloat).
    request.position = Vec2(math::Ceil(static_cast<float>(x)), math::Ceil(static_cast<float>(y)));
    if (auto added = requests_.TryPushBack(Move(request)); !added) {
        return Result<void>::Failure(added.Error());
    }

    return Result<void>::Success();
}

Result<void> DebugTextLayer::MatchLabels() noexcept {
    lookup_.Clear();
    // 같은 글이 여럿이면 앞 칸부터 준다. 그대로인 화면에서 짝이 바뀌지 않는다.
    for (usize index = slots_.Size(); index > 0; --index) {
        Slot& slot = slots_[index - 1];
        if (slot.fontSize <= 0.0f) {
            continue;
        }

        const uint64 key = KeyOf(slot.label->GetText(), slot.fontSize, slot.shadowOffset);
        const usize* head = lookup_.Find(key);
        slot.next = head != nullptr ? *head : NoSlot;
        if (auto added = lookup_.InsertOrAssign(key, index - 1); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    for (Request& request : requests_) {
        usize* head = lookup_.Find(KeyOf(request.text, request.fontSize, request.shadowOffset));
        if (head == nullptr || *head == NoSlot) {
            continue;
        }

        Slot& slot = slots_[*head];
        // 해시만 같고 글이 다르면 새로 셰이핑한다.
        if (slot.label->GetText() == request.text && slot.fontSize == request.fontSize &&
            slot.shadowOffset == request.shadowOffset) {
            slot.used = true;
            request.slot = *head;
            *head = slot.next;
        }
    }

    return Result<void>::Success();
}

Result<void> DebugTextLayer::FillLabels(ErrorCode& failure) noexcept {
    usize spare = 0;
    for (Request& request : requests_) {
        if (request.slot != NoSlot || request.text.IsEmpty()) {
            continue;
        }

        while (spare < slots_.Size() && slots_[spare].used) {
            ++spare;
        }

        if (spare == slots_.Size()) {
            auto label = SharedPtr<TextLabel>::TryMake(allocator_, allocator_);
            if (!label) {
                return Result<void>::Failure(label.Error());
            }

            Slot slot;
            slot.label = Move(label.Value());
            if (auto added = slots_.TryPushBack(Move(slot)); !added) {
                return Result<void>::Failure(added.Error());
            }
        }

        Slot& slot = slots_[spare];
        if (auto shaped = ShapeSlot(slot, request); !shaped) {
            failure = failure == ErrorCode::None ? shaped.Error() : failure;
            continue;
        }

        slot.used = true;
        slot.reshaped = true;
        request.slot = spare;
    }

    return Result<void>::Success();
}

Result<void> DebugTextLayer::ShapeSlot(Slot& slot, const Request& request) noexcept {
    // 셰이핑하다 실패한 레이블은 다음에 짝을 찾지 않게 한다.
    slot.fontSize = 0.0f;
    if (request.text.ByteCount() > MaxTextSourceBytes || !request.text.IsValidUtf8() ||
        request.fontSize > MaxFontSize) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const float offset = request.shadowOffset;
    const LinearColor shadow = offset > 0.0f ? DebugShadowColor : LinearColor{0, 0, 0, 0};
    if (auto styled = slot.label->SetParagraphStyle({}, {offset, offset}, shadow); !styled) {
        return styled;
    }

    if (auto shaped = shaper_->ShapeStyled(*slot.label, request.text, FontOf(request.fontSize));
        !shaped) {
        return shaped;
    }

    slot.fontSize = request.fontSize;
    slot.shadowOffset = offset;
    return Result<void>::Success();
}

void DebugTextLayer::PlaceAbove(const DebugTextView& view) noexcept {
    const Vec2 rectMax = view.rectMin + view.rectSize;
    for (Request& request : requests_) {
        if (!request.above || request.slot == NoSlot) {
            continue;
        }

        const Vec2 size = slots_[request.slot].label->ComputeDesiredSize(1.0f);
        request.position = Vec2(math::Ceil(request.position.x - size.x * 0.5f),
                                math::Ceil(request.position.y - size.y));
        const bool visible =
            request.position.x < rectMax.x && request.position.x + size.x > view.rectMin.x &&
            request.position.y < rectMax.y && request.position.y + size.y > view.rectMin.y;
        if (!visible) {
            // 셰이핑은 두어 다음 프레임에 다시 쓴다.
            request.slot = NoSlot;
        }
    }
}

Result<void> DebugTextLayer::StackLines(const DebugTextView& view,
                                        const DebugTextBatch& batch) noexcept {
    nextFills_.Clear();
    usize first = 0;
    while (first < requests_.Size() && requests_[first].line == NoLine) {
        ++first;
    }

    DebugLineLayout layout(view, batch, lineHeight_);
    for (usize index = 0; index < batch.Lines().Size(); ++index) {
        // 미리 센 것보다 높은 줄이 있으면 여기서 넘친다.
        const DebugTextLine& line = batch.Lines()[index];
        const DebugLineLayout::Place place = layout.Next(line);
        const float height = PlaceRuns(view, index, first, place.position, place.visible);
        layout.Advance(height);
        if (!place.visible) {
            continue;
        }

        if (line.background.a != 0) {
            if (auto added =
                    AddFill(view, place.position, Vec2(place.width, height), line.background);
                !added) {
                return added;
            }
        }

        for (const DebugTextBar& bar : batch.BarsOf(line)) {
            const float thickness = DebugBarPixels * view.textScale;
            const float width = bar.width * view.textScale;
            const float filled = width * bar.fraction;
            const Vec2 at =
                place.position + Vec2(bar.x * view.textScale, math::Max(height - thickness, 0.0f));
            auto added = AddFill(view, at, Vec2(filled, thickness), bar.color);
            if (added) {
                added = AddFill(view, at + Vec2(filled, 0.0f), Vec2(width - filled, thickness),
                                DebugBarRest);
            }

            if (!added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

float DebugTextLayer::PlaceRuns(const DebugTextView& view, usize line, usize& first, Vec2 at,
                                bool visible) noexcept {
    const float right = view.rectMin.x + view.rectSize.x;
    // 빈 줄, 미리 거른 줄, 셰이핑하지 못한 줄도 한 줄의 높이다.
    float height = lineHeight_;
    float end = 0.0f;
    for (; first < requests_.Size() && requests_[first].line == line; ++first) {
        Request& request = requests_[first];
        if (request.slot == NoSlot) {
            continue;
        }

        Slot& slot = slots_[request.slot];
        const Vec2 size = slot.label->ComputeDesiredSize(1.0f);
        height = math::Max(height, size.y);
        if (!visible) {
            slot.used = false;
            request.slot = NoSlot;
            continue;
        }

        // 앞 조각과 겹치지 않는다. 글자가 흐려지지 않게 픽셀에 맞춘다.
        const float start = math::Ceil(math::Max(request.runX * view.textScale, end));
        request.position = at + Vec2(start, 0.0f);
        end = start + size.x;
        if (request.position.x >= right) {
            // 셰이핑은 두어 다음 프레임에 다시 쓴다.
            request.slot = NoSlot;
        }
    }

    return height;
}

Result<void> DebugTextLayer::AddFill(const DebugTextView& view, Vec2 position, Vec2 size,
                                     Color color) noexcept {
    size.x = math::Min(size.x, view.rectMin.x + view.rectSize.x - position.x);
    if (size.x <= 0.0f || size.y <= 0.0f) {
        return Result<void>::Success();
    }

    if (auto added = nextFills_.TryPushBack(
            Fill{position / view.uiScale, size / view.uiScale, LinearColor::FromSRGB(color)});
        !added) {
        return Result<void>::Failure(added.Error());
    }

    return Result<void>::Success();
}

float DebugTextLayer::LineHeightOf(float fontSize, ErrorCode& failure) noexcept {
    if (lineFontSize_ == fontSize) {
        return lineHeight_;
    }

    ui::TextLabel line(allocator_);
    auto measured = shaper_->ShapeEmptyLine(allocator_, line, FontOf(fontSize));
    if (measured && !line.IsTextPending()) {
        lineFontSize_ = fontSize;
        lineHeight_ = line.LineHeight();
        return lineHeight_;
    }

    // 다음 Show에서 다시 잰다(글꼴을 기다리는 것은 실패가 아니다).
    failure = failure == ErrorCode::None && !measured ? measured.Error() : failure;
    lineFontSize_ = 0.0f;
    lineHeight_ = fontSize * PixelsPerPoint;
    return lineHeight_;
}

Result<void> DebugTextLayer::Commit(const DebugTextView& view) noexcept {
    next_.Clear();
    bool changed = false;
    for (const Request& request : requests_) {
        if (request.slot == NoSlot) {
            continue;
        }

        Slot& slot = slots_[request.slot];
        const Vec2 position = request.position / view.uiScale;
        if (auto added = next_.TryPushBack(Item{slot.label.Get(), position, request.color});
            !added) {
            return Result<void>::Failure(added.Error());
        }

        slot.position = position;
        slot.label->SetColor(request.color);
        changed = changed || slot.reshaped;
    }

    const Box2<float> clip{view.rectMin / view.uiScale,
                           (view.rectMin + view.rectSize) / view.uiScale};
    const float pixelSize = 1.0f / view.uiScale;
    changed = changed || next_.Size() != items_.Size() || !(clip.min == clip_.min) ||
              !(clip.max == clip_.max) || pixelSize != pixelSize_;
    for (usize index = 0; !changed && index < next_.Size(); ++index) {
        changed = !(next_[index] == items_[index]);
    }

    changed = changed || !(nextFills_ == fills_);

    if (changed) {
        // 저장소를 돌려 쓴다(매 프레임 할당하지 않는다).
        Array<Item> previous = Move(items_);
        items_ = Move(next_);
        next_ = Move(previous);
        Array<Fill> previousFills = Move(fills_);
        fills_ = Move(nextFills_);
        nextFills_ = Move(previousFills);
        clip_ = clip;
        pixelSize_ = pixelSize;
        InvalidateArrangement();
        InvalidatePaint();
    }

    next_.Clear();
    return Result<void>::Success();
}

void DebugTextLayer::TrimSlots() noexcept {
    usize spare = 0;
    usize kept = 0;
    for (usize index = 0; index < slots_.Size(); ++index) {
        if (!slots_[index].used && ++spare > SpareLabels) {
            continue;
        }

        if (kept != index) {
            slots_[kept] = Move(slots_[index]);
        }

        ++kept;
    }

    // 범위가 목록 안이라 실패하지 않는다.
    (void)slots_.TryRemoveAt(kept, slots_.Size() - kept);
}

Vec2 DebugTextLayer::ComputeDesiredSize(float) const noexcept {
    return {};
}

Result<void> DebugTextLayer::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    // 레이블은 트리 밖이다. 직접 배치한다.
    for (const Slot& slot : slots_) {
        if (!slot.used) {
            continue;
        }

        const Geometry place = geometry.MakeChild(
            slot.label->ComputeDesiredSize(1.0f),
            {pixelSize_, 0, 0, pixelSize_, slot.position.x, slot.position.y}, {}, {});
        if (auto arranged = slot.label->Arrange(place); !arranged) {
            return arranged;
        }
    }

    return Result<void>::Success();
}

Result<void> DebugTextLayer::OnPaint(PaintList& list, int32 layer) const noexcept {
    if (items_.IsEmpty() && fills_.IsEmpty()) {
        return Result<void>::Success();
    }

    // 화면이 Element보다 작으면(분할 화면) 옆 화면으로 넘치지 않게 자른다.
    const Vec2 size = clip_.max - clip_.min;
    if (auto clipped = list.PushClip(
            GetGeometry().MakeChild(size, {1, 0, 0, 1, clip_.min.x, clip_.min.y}, {}, {}));
        !clipped) {
        return clipped;
    }

    Result<void> painted = Result<void>::Success();
    const Brush solid = SolidBrush();
    for (const Fill& fill : fills_) {
        painted =
            list.TryAddBrush(GetGeometry().MakeChild(
                                 fill.size, {1, 0, 0, 1, fill.position.x, fill.position.y}, {}, {}),
                             solid, fill.color, layer);
        if (!painted) {
            break;
        }
    }

    for (usize index = 0; painted && index < items_.Size(); ++index) {
        painted = items_[index].label->OnPaint(list, layer);
    }

    list.PopClip();
    return painted;
}

} // namespace rocks::ui
