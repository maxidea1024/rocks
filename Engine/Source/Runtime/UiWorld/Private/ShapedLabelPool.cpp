#include <UiWorld/ShapedLabelPool.h>

#include <Base/InitializerList.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Platform/PlatformMath.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

// 셰이핑한 레이블의 저장소다(Docs/Design/ScreenCanvas 5.1절).
namespace rocks::ui {

namespace {

uint64 CombineColor(uint64 key, const LinearColor& color) noexcept {
    for (const float part : {color.r, color.g, color.b, color.a}) {
        key = HashCombine(key, platform::BitCast<uint32>(part));
    }

    return key;
}

} // namespace

ShapedLabelPool::ShapedLabelPool(Allocator& allocator, LabelSharing sharing) noexcept
    : allocator_(allocator), sharing_(sharing), slots_(allocator), lookup_(allocator) {
}

ShapedLabelPool::~ShapedLabelPool() noexcept = default;

void ShapedLabelPool::SetTextShaper(SharedPtr<TextShaper> shaper) noexcept {
    if (shaper.Get() != shaper_.Get()) {
        Clear();
        shaper_ = Move(shaper);
    }
}

const SharedPtr<TextShaper>& ShapedLabelPool::Shaper() const noexcept {
    return shaper_;
}

uint64 ShapedLabelPool::KeyOf(StringView text, const Style& style) noexcept {
    // Style이 견주는 값을 모두 넣는다. 빠진 값만 다른 두 양식은 같은 키를 두고 서로 밀어내 매
    // 프레임 다시 셰이핑한다.
    const FontStyle& font = style.font;
    uint64 key = HashStringBytes(text);
    key = HashCombine(key, platform::BitCast<uint32>(font.size));
    key = HashCombine(key, platform::BitCast<uint32>(style.wrapWidth));
    key = HashCombine(key, platform::BitCast<uint32>(style.shadowOffset.x));
    key = HashCombine(key, platform::BitCast<uint32>(style.shadowOffset.y));
    key = HashCombine(key, static_cast<uint64>(font.typeface));
    key = HashCombine(key, platform::BitCast<uint32>(font.letterSpacing));
    key = HashCombine(key, platform::BitCast<uint32>(font.skew));
    key = CombineColor(key, style.shadowColor);
    const FontOutline& outline = font.outline;
    key = HashCombine(key, platform::BitCast<uint32>(outline.size));
    key = HashCombine(key, (outline.mitered ? 1u : 0u) | (outline.separateFillAlpha ? 2u : 0u) |
                               (outline.applyToDropShadows ? 4u : 0u));
    key = HashCombine(key, static_cast<uint64>(outline.color.source));
    key = HashCombine(key, static_cast<uint64>(outline.color.slot));
    key = CombineColor(key, outline.color.value);
    key = HashCombine(key, platform::BitCast<uint32>(outline.color.saturationScale));
    key = HashCombine(key, platform::BitCast<uint32>(outline.color.valueScale));
    return HashCombine(HashCombine(key, font.font.id.high), font.font.id.low);
}

Result<void> ShapedLabelPool::Begin() noexcept {
    // 글꼴 언어가 바뀌었으면 같은 글도 새 글리프로 다시 셰이핑한다.
    const uint64 generation = shaper_ ? shaper_->ShapingGeneration() : 0;
    stale_ = generation != generation_;
    generation_ = generation;
    lookup_.Clear();
    spare_ = 0;
    for (Slot& slot : slots_) {
        slot.recent = slot.used;
        slot.used = false;
        slot.shaped = false;
        slot.valid = slot.valid && !stale_;
    }

    // 같은 글이 여럿이면 앞 칸부터 준다. 그대로인 화면에서 짝이 바뀌지 않는다.
    for (usize index = slots_.Size(); index > 0; --index) {
        Slot& slot = slots_[index - 1];
        if (!slot.valid) {
            continue;
        }

        const uint64 key = KeyOf(slot.label->GetText(), slot.style);
        const usize* const head = lookup_.Find(key);
        slot.next = head != nullptr ? *head : None;
        if (auto added = lookup_.InsertOrAssign(key, index - 1); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    return Result<void>::Success();
}

bool ShapedLabelPool::WasStale() const noexcept {
    return stale_;
}

usize ShapedLabelPool::Take(StringView text, const Style& style) noexcept {
    usize* const head = lookup_.Find(KeyOf(text, style));
    if (head == nullptr || *head == None) {
        return None;
    }

    const usize found = *head;
    Slot& slot = slots_[found];
    // 해시만 같고 글이나 양식이 다르면 새로 셰이핑한다. 찾은 뒤에 Shape가 다른 글로 바꾼 칸도
    // 여기서 걸린다.
    const bool shared = sharing_ == LabelSharing::PerFrame;
    if ((slot.used && !shared) || !slot.valid || !(slot.style == style) ||
        !(slot.label->GetText() == text)) {
        return None;
    }

    slot.used = true;
    if (!shared) {
        *head = slot.next;
    }

    return found;
}

Result<usize> ShapedLabelPool::Shape(StringView text, const Style& style) noexcept {
    if (!shaper_) {
        return Result<usize>::Failure(ErrorCode::NotReady);
    }

    // 글을 하나씩 얻는 쪽은 앞 프레임의 글이 뒤에 다시 나올 수 있으므로 그 레이블을 남긴다.
    const bool shared = sharing_ == LabelSharing::PerFrame;
    while (spare_ < slots_.Size() &&
           (slots_[spare_].used || (shared && slots_[spare_].recent && slots_[spare_].valid))) {
        ++spare_;
    }

    if (spare_ == slots_.Size()) {
        auto label = SharedPtr<TextLabel>::TryMake(allocator_, allocator_);
        if (!label) {
            return Result<usize>::Failure(label.Error());
        }

        Slot slot;
        slot.label = Move(label.Value());
        if (auto added = slots_.TryPushBack(Move(slot)); !added) {
            return Result<usize>::Failure(added.Error());
        }
    }

    Slot& slot = slots_[spare_];
    if (auto shaped = ShapeSlot(slot, text, style); !shaped) {
        return Result<usize>::Failure(shaped.Error());
    }

    if (shared) {
        if (auto added = lookup_.InsertOrAssign(KeyOf(text, style), spare_); !added) {
            slot.valid = false;
            return Result<usize>::Failure(added.Error());
        }
    }

    slot.used = true;
    slot.shaped = true;
    return Result<usize>::Success(spare_);
}

Result<void> ShapedLabelPool::ShapeSlot(Slot& slot, StringView text, const Style& style) noexcept {
    // 셰이핑하다 실패한 레이블은 다음에 찾아지지 않게 한다.
    slot.valid = false;
    if (text.ByteCount() > MaxTextSourceBytes || !text.IsValidUtf8() ||
        style.font.size > MaxFontSize) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const Vec2 offset = style.shadowOffset;
    const LinearColor shadow = offset == Vec2{} ? LinearColor{0, 0, 0, 0} : style.shadowColor;
    if (auto styled = slot.label->SetParagraphStyle({}, offset, shadow); !styled) {
        return styled;
    }

    if (auto wrapped = slot.label->SetWrapping(style.wrapWidth, text::TextAlignment::Left);
        !wrapped) {
        return wrapped;
    }

    // 셰이핑은 외곽선을 건드리지 않는다.
    if (auto outlined = slot.label->SetOutline(style.font.outline); !outlined) {
        return outlined;
    }

    if (auto shaped = shaper_->ShapeStyled(*slot.label, text, style.font); !shaped) {
        return shaped;
    }

    slot.style = style;
    slot.valid = true;
    return Result<void>::Success();
}

void ShapedLabelPool::Release(usize slot) noexcept {
    slots_[slot].used = false;
    spare_ = math::Min(spare_, slot);
}

TextLabel& ShapedLabelPool::LabelAt(usize slot) const noexcept {
    return *slots_[slot].label;
}

bool ShapedLabelPool::WasShaped(usize slot) const noexcept {
    return slots_[slot].shaped;
}

bool ShapedLabelPool::HasPendingText() const noexcept {
    for (const Slot& slot : slots_) {
        if (slot.used && slot.label->IsTextPending()) {
            return true;
        }
    }

    return false;
}

usize ShapedLabelPool::LabelCount() const noexcept {
    return slots_.Size();
}

void ShapedLabelPool::Trim() noexcept {
    // 칸을 당기면 찾는 목록이 어긋난다. 다음 Begin이 다시 만든다.
    lookup_.Clear();
    spare_ = 0;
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

void ShapedLabelPool::ReleaseAll() noexcept {
    spare_ = 0;
    for (Slot& slot : slots_) {
        slot.used = false;
    }
}

void ShapedLabelPool::Clear() noexcept {
    lookup_.Clear();
    slots_.Clear();
    spare_ = 0;
}

} // namespace rocks::ui
