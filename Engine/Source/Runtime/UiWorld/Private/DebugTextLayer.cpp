#include <UiWorld/DebugTextLayer.h>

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

// 화면 줄이 시작하는 픽셀이다(UE FNavMeshDebugDrawDelegateHelper::DrawDebugLabels).
constexpr Vec2 DebugLineOrigin{10.0f, 70.0f};
// 그림자 거리다(UE FCanvasTextItem::EnableShadow).
constexpr float DebugShadowPixels = 1.0f;
constexpr LinearColor DebugShadowColor{0.0f, 0.0f, 0.0f, 1.0f};
// 글꼴 크기 단위(96 DPI 포인트)의 픽셀 수다.
constexpr float PixelsPerPoint = 96.0f / 72.0f;
// byte 하나가 차지할 수 있는 너비와 높이의 넉넉한 상한이다(em). 화면 왼쪽과 위로 벗어난 글자를
// 셰이핑하지 않고 거르는 데만 쓴다.
constexpr float MaxEmsPerByte = 4.0f;

} // namespace

bool DebugTextView::IsValid() const noexcept {
    return viewProjection.IsFinite() && rectMin.IsFinite() && rectSize.IsFinite() &&
           rectSize.x > 0.0f && rectSize.y > 0.0f && math::IsFinite(uiScale) && uiScale > 0.0f &&
           math::IsFinite(textScale) && textScale > 0.0f;
}

DebugTextLayer::DebugTextLayer(Allocator& allocator) noexcept
    : Element(allocator), allocator_(allocator), slots_(allocator), lookup_(allocator),
      requests_(allocator), items_(allocator), next_(allocator) {
    SetVisibility(Visibility::HitTestInvisible);
    SetClipToBounds(true);
}

DebugTextLayer::~DebugTextLayer() noexcept = default;

void DebugTextLayer::SetTextShaper(SharedPtr<TextShaper> shaper) noexcept {
    if (shaper.Get() == shaper_.Get()) {
        return;
    }

    Clear();
    slots_.Clear();
    blankFontSize_ = 0.0f;
    shaper_ = Move(shaper);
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
    blankFontSize_ = stale ? 0.0f : blankFontSize_;
    for (Slot& slot : slots_) {
        slot.used = false;
        slot.fontSize = stale ? 0.0f : slot.fontSize;
    }

    reshaped_ = false;
    ErrorCode failure = ErrorCode::None;
    auto shown = Gather(view, texts, batch);
    if (shown) {
        shown = MatchLabels();
    }

    if (shown) {
        shown = FillLabels(failure);
    }

    if (shown) {
        StackLines(view, failure);
        shown = Commit();
    }

    // 글은 이 호출 동안만 유효하다.
    requests_.Clear();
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

    if (items_.IsEmpty()) {
        return;
    }

    items_.Clear();
    InvalidatePaint();
}

uint64 DebugTextLayer::KeyOf(StringView text, float fontSize, float shadowOffset) noexcept {
    const uint64 sized = HashCombine(HashStringBytes(text), platform::BitCast<uint32>(fontSize));
    return HashCombine(sized, platform::BitCast<uint32>(shadowOffset));
}

Result<void> DebugTextLayer::Gather(const DebugTextView& view, Span<const DebugTextEntry> texts,
                                    const DebugTextBatch& batch) noexcept {
    requests_.Clear();
    // 글자 픽셀 하나의 Element 좌표다.
    const float unit = view.textScale / view.uiScale;
    const float fontSize = NormalFontSize * unit;
    for (const DebugTextEntry& entry : texts) {
        Request request;
        request.text = entry.text.View();
        request.color = LinearColor::FromSRGB(entry.color);
        request.fontSize = fontSize * entry.fontScale;
        request.shadowOffset = entry.drawShadow ? DebugShadowPixels * unit : 0.0f;
        if (auto added = GatherLabel(view, entry.location, Move(request)); !added) {
            return added;
        }
    }

    for (const DebugTextLabel& label : batch.Labels()) {
        Request request;
        request.text = batch.TextOf(label);
        request.color = LinearColor::FromSRGB(label.color);
        request.fontSize = fontSize;
        if (auto added = GatherLabel(view, label.location, Move(request)); !added) {
            return added;
        }
    }

    // 줄 높이는 글꼴 크기보다 작지 않다. 화면에 들어갈 수 없는 줄은 셰이핑하지 않는다.
    const float bottom = view.rectSize.y / view.uiScale;
    float top = DebugLineOrigin.y * unit;
    for (const DebugTextLine& line : batch.Lines()) {
        if (top >= bottom) {
            break;
        }

        top += fontSize;
        Request request;
        request.text = batch.TextOf(line);
        request.color = LinearColor::FromSRGB(line.color);
        request.fontSize = fontSize;
        request.line = true;
        if (auto added = requests_.TryPushBack(Move(request)); !added) {
            return Result<void>::Failure(added.Error());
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
                         PixelsPerPoint * request.fontSize * view.uiScale;
    // 비교를 뒤집어 쓰면 NaN이 통과한다.
    const bool visible = x > view.rectMin.x - reach && x < view.rectMin.x + view.rectSize.x &&
                         y > view.rectMin.y - reach && y < view.rectMin.y + view.rectSize.y;
    if (!visible) {
        return Result<void>::Success();
    }

    // double의 끝자리 오차로 한 픽셀 밀리지 않게 float로 줄인 뒤 올린다(UE CeilToFloat).
    request.position =
        Vec2(math::Ceil(static_cast<float>(x)), math::Ceil(static_cast<float>(y))) / view.uiScale;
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
        request.slot = spare;
        reshaped_ = true;
    }

    return Result<void>::Success();
}

Result<void> DebugTextLayer::ShapeSlot(Slot& slot, const Request& request) noexcept {
    // 셰이핑하다 실패한 레이블은 다음에 짝을 찾지 않게 한다.
    slot.fontSize = 0.0f;
    if (request.text.ByteCount() > MaxTextSourceBytes || !request.text.ValidateUtf8()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const float offset = request.shadowOffset;
    const LinearColor shadow = offset > 0.0f ? DebugShadowColor : LinearColor{0, 0, 0, 0};
    if (auto styled = slot.label->SetParagraphStyle({}, {offset, offset}, shadow); !styled) {
        return styled;
    }

    if (auto shaped = slot.label->ShapeValue(*shaper_, request.text, request.fontSize); !shaped) {
        return shaped;
    }

    slot.fontSize = request.fontSize;
    slot.shadowOffset = offset;
    return Result<void>::Success();
}

void DebugTextLayer::StackLines(const DebugTextView& view, ErrorCode& failure) noexcept {
    const float unit = view.textScale / view.uiScale;
    const Vec2 origin = view.rectMin / view.uiScale;
    const float bottom = origin.y + view.rectSize.y / view.uiScale;
    Vec2 at = origin + DebugLineOrigin * unit;
    for (Request& request : requests_) {
        if (!request.line) {
            continue;
        }

        if (request.text.IsEmpty()) {
            const auto height = BlankLineHeight(request.fontSize);
            if (!height && failure == ErrorCode::None) {
                failure = height.Error();
            }

            at.y += height ? height.Value() : request.fontSize;
            continue;
        }

        if (request.slot == NoSlot) {
            continue;
        }

        Slot& slot = slots_[request.slot];
        if (at.y >= bottom) {
            slot.used = false;
            request.slot = NoSlot;
            continue;
        }

        request.position = at;
        at.y += slot.label->ComputeDesiredSize(1.0f).y;
    }
}

Result<float> DebugTextLayer::BlankLineHeight(float fontSize) noexcept {
    if (blankFontSize_ != fontSize) {
        auto measured = shaper_->MeasureLineHeight(allocator_, fontSize);
        if (!measured) {
            return measured;
        }

        blankFontSize_ = fontSize;
        blankHeight_ = measured.Value();
    }

    return Result<float>::Success(blankHeight_);
}

Result<void> DebugTextLayer::Commit() noexcept {
    next_.Clear();
    for (const Request& request : requests_) {
        if (request.slot == NoSlot) {
            continue;
        }

        Slot& slot = slots_[request.slot];
        if (auto added = next_.TryPushBack(Item{slot.label.Get(), request.position, request.color});
            !added) {
            return Result<void>::Failure(added.Error());
        }

        slot.position = request.position;
        slot.label->SetColor(request.color);
    }

    bool changed = reshaped_ || next_.Size() != items_.Size();
    for (usize index = 0; !changed && index < next_.Size(); ++index) {
        changed = !(next_[index] == items_[index]);
    }

    if (changed) {
        // 저장소를 돌려 쓴다(매 프레임 할당하지 않는다).
        Array<Item> previous = Move(items_);
        items_ = Move(next_);
        next_ = Move(previous);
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

        const Geometry place =
            geometry.MakeChild(slot.label->ComputeDesiredSize(1.0f),
                               {1, 0, 0, 1, slot.position.x, slot.position.y}, {}, {});
        if (auto arranged = slot.label->Arrange(place); !arranged) {
            return arranged;
        }
    }

    return Result<void>::Success();
}

Result<void> DebugTextLayer::OnPaint(PaintList& list, int32 layer) const noexcept {
    for (const Item& item : items_) {
        if (auto painted = item.label->OnPaint(list, layer); !painted) {
            return painted;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::ui
