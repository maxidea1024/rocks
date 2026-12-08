#include <SoundGraph/SoundGraphParameterValue.h>

#include <Core/Move.h>
#include <Platform/PlatformMath.h>

// SoundGraph Clip·String·배열 파라미터 값 소유자다(Docs/Design/AudioSystem 3.57.31절).
namespace rocks::soundgraph {

namespace {

using Made = SoundGraphParameterValue::Made;

Result<SharedPtr<SoundGraphParameterValue>> MakeParameterHolder(Allocator& allocator) noexcept {
    return SharedPtr<SoundGraphParameterValue>::TryMake(allocator, allocator);
}

const SoundGraphString* ParameterElementString(const SoundValue& value) noexcept {
    return value.stringValue;
}

bool SameParameterText(const SoundGraphString* left, const SoundGraphString* right) noexcept {
    const StringView leftText = left != nullptr ? left->text.View() : StringView();
    const StringView rightText = right != nullptr ? right->text.View() : StringView();
    return leftText == rightText;
}

const SoundPcm* ParameterClipPcm(const SoundGraphClip* clip) noexcept {
    return clip != nullptr ? clip->pcm.Get() : nullptr;
}

} // namespace

SoundGraphParameterValue::SoundGraphParameterValue(Allocator& allocator) noexcept
    : text_(allocator), array_(allocator), clips_(allocator), strings_(allocator),
      banks_(allocator) {
}

Made SoundGraphParameterValue::MakeClip(Allocator& allocator, SoundGraphClip clip) noexcept {
    auto made = MakeParameterHolder(allocator);
    if (!made) {
        return Made::Failure(made.Error());
    }

    SoundGraphParameterValue& holder = *made.Value().Get();
    holder.value_ = SoundValue::Of(SoundPinType::Clip);
    if (clip.pcm) {
        holder.clip_ = Move(clip);
        holder.value_.clipValue = &holder.clip_;
    }

    return Made::Success(SharedPtr<const SoundGraphParameterValue>(Move(made.Value())));
}

Made SoundGraphParameterValue::MakeString(Allocator& allocator, StringView text) noexcept {
    auto made = MakeParameterHolder(allocator);
    if (!made) {
        return Made::Failure(made.Error());
    }

    SoundGraphParameterValue& holder = *made.Value().Get();
    if (auto assigned = holder.text_.text.TryAssign(text); !assigned) {
        return Made::Failure(assigned.Error());
    }

    holder.value_ = SoundValue::Of(SoundPinType::String);
    holder.value_.stringValue = &holder.text_;
    return Made::Success(SharedPtr<const SoundGraphParameterValue>(Move(made.Value())));
}

Made SoundGraphParameterValue::MakeScalarArray(Allocator& allocator, SoundPinType arrayType,
                                               Span<const SoundValue> elements) noexcept {
    const SoundPinType element = SoundArrayElementType(arrayType);
    if (!IsSoundArrayType(arrayType) || element == SoundPinType::Clip ||
        element == SoundPinType::String || element == SoundPinType::WaveTableBank) {
        return Made::Failure(ErrorCode::InvalidArgument);
    }

    auto made = MakeParameterHolder(allocator);
    if (!made) {
        return Made::Failure(made.Error());
    }

    SoundGraphParameterValue& holder = *made.Value().Get();
    holder.array_.type = arrayType;
    if (auto filled = FillSoundGraphArray(holder.array_, elements); !filled) {
        return Made::Failure(filled.Error());
    }

    holder.value_ = SoundValue::Of(arrayType);
    holder.value_.arrayValue = &holder.array_;
    return Made::Success(SharedPtr<const SoundGraphParameterValue>(Move(made.Value())));
}

Made SoundGraphParameterValue::MakeStringArray(Allocator& allocator,
                                               Span<const StringView> texts) noexcept {
    if (texts.Size() > MaxSoundGraphArray) {
        return Made::Failure(ErrorCode::CapacityExceeded);
    }

    auto made = MakeParameterHolder(allocator);
    if (!made) {
        return Made::Failure(made.Error());
    }

    SoundGraphParameterValue& holder = *made.Value().Get();
    Array<SoundValue> elements(allocator);
    // 원소 주소가 바뀌지 않게 먼저 크기를 정한다.
    if (!holder.strings_.TryReserve(texts.Size()) || !elements.TryReserve(texts.Size())) {
        return Made::Failure(ErrorCode::OutOfMemory);
    }

    for (const StringView text : texts) {
        SoundGraphString copy(allocator);
        if (!copy.text.TryAssign(text) || !holder.strings_.TryPushBack(Move(copy))) {
            return Made::Failure(ErrorCode::OutOfMemory);
        }

        SoundValue value = SoundValue::Of(SoundPinType::String);
        value.stringValue = &holder.strings_[holder.strings_.Size() - 1];
        (void)elements.TryPushBack(value);
    }

    holder.array_.type = SoundPinType::StringArray;
    if (auto filled = FillSoundGraphArray(holder.array_, elements.View()); !filled) {
        return Made::Failure(filled.Error());
    }

    holder.value_ = SoundValue::Of(SoundPinType::StringArray);
    holder.value_.arrayValue = &holder.array_;
    return Made::Success(SharedPtr<const SoundGraphParameterValue>(Move(made.Value())));
}

Made SoundGraphParameterValue::MakeClipArray(Allocator& allocator,
                                             Span<const SoundGraphClip> clips) noexcept {
    if (clips.Size() > MaxSoundGraphArray) {
        return Made::Failure(ErrorCode::CapacityExceeded);
    }

    auto made = MakeParameterHolder(allocator);
    if (!made) {
        return Made::Failure(made.Error());
    }

    SoundGraphParameterValue& holder = *made.Value().Get();
    Array<SoundValue> elements(allocator);
    if (!holder.clips_.TryReserve(clips.Size()) || !elements.TryReserve(clips.Size())) {
        return Made::Failure(ErrorCode::OutOfMemory);
    }

    for (const SoundGraphClip& clip : clips) {
        SoundValue value = SoundValue::Of(SoundPinType::Clip);
        if (clip.pcm) {
            (void)holder.clips_.TryPushBack(clip);
            value.clipValue = &holder.clips_[holder.clips_.Size() - 1];
        }

        (void)elements.TryPushBack(value);
    }

    holder.array_.type = SoundPinType::ClipArray;
    if (auto filled = FillSoundGraphArray(holder.array_, elements.View()); !filled) {
        return Made::Failure(filled.Error());
    }

    holder.value_ = SoundValue::Of(SoundPinType::ClipArray);
    holder.value_.arrayValue = &holder.array_;
    return Made::Success(SharedPtr<const SoundGraphParameterValue>(Move(made.Value())));
}

Made SoundGraphParameterValue::MakeWaveTable(Allocator& allocator,
                                             Span<const float> samples) noexcept {
    if (samples.Size() > MaxSoundGraphArray) {
        return Made::Failure(ErrorCode::CapacityExceeded);
    }

    Array<SoundValue> elements(allocator);
    if (!elements.TryReserve(samples.Size())) {
        return Made::Failure(ErrorCode::OutOfMemory);
    }

    for (const float sample : samples) {
        if (!platform::PlatformMath::IsFinite(sample)) {
            return Made::Failure(ErrorCode::InvalidArgument);
        }

        (void)elements.TryPushBack(SoundValue::Float(sample));
    }

    auto made = MakeParameterHolder(allocator);
    if (!made) {
        return Made::Failure(made.Error());
    }

    SoundGraphParameterValue& holder = *made.Value().Get();
    holder.array_.type = SoundPinType::FloatArray;
    if (auto filled = FillSoundGraphArray(holder.array_, elements.View()); !filled) {
        return Made::Failure(filled.Error());
    }

    holder.value_ = SoundValue::Of(SoundPinType::WaveTable);
    holder.value_.arrayValue = &holder.array_;
    return Made::Success(SharedPtr<const SoundGraphParameterValue>(Move(made.Value())));
}

Made SoundGraphParameterValue::MakeWaveTableBank(Allocator& allocator,
                                                 WaveTableBankRef bank) noexcept {
    auto made = MakeParameterHolder(allocator);
    if (!made) {
        return Made::Failure(made.Error());
    }

    SoundGraphParameterValue& holder = *made.Value().Get();
    holder.bank_ = Move(bank);
    holder.value_ = SoundValue::Of(SoundPinType::WaveTableBank);
    holder.value_.waveTableBankValue = holder.bank_.Get();
    return Made::Success(SharedPtr<const SoundGraphParameterValue>(Move(made.Value())));
}

Made SoundGraphParameterValue::MakeWaveTableBankArray(Allocator& allocator,
                                                      Span<const WaveTableBankRef> banks) noexcept {
    if (banks.Size() > MaxSoundGraphArray) {
        return Made::Failure(ErrorCode::CapacityExceeded);
    }

    auto made = MakeParameterHolder(allocator);
    if (!made) {
        return Made::Failure(made.Error());
    }

    SoundGraphParameterValue& holder = *made.Value().Get();
    Array<SoundValue> elements(allocator);
    if (!holder.banks_.TryReserve(banks.Size()) || !elements.TryReserve(banks.Size())) {
        return Made::Failure(ErrorCode::OutOfMemory);
    }

    for (const WaveTableBankRef& bank : banks) {
        (void)holder.banks_.TryPushBack(bank);
        SoundValue value = SoundValue::Of(SoundPinType::WaveTableBank);
        value.waveTableBankValue = bank.Get();
        (void)elements.TryPushBack(value);
    }

    holder.array_.type = SoundPinType::WaveTableBankArray;
    if (auto filled = FillSoundGraphArray(holder.array_, elements.View()); !filled) {
        return Made::Failure(filled.Error());
    }

    holder.value_ = SoundValue::Of(SoundPinType::WaveTableBankArray);
    holder.value_.arrayValue = &holder.array_;
    return Made::Success(SharedPtr<const SoundGraphParameterValue>(Move(made.Value())));
}

bool SoundGraphParameterValue::SameContent(const SoundGraphParameterValue& other) const noexcept {
    const SoundPinType type = value_.type;
    if (type != other.value_.type) {
        return false;
    }

    if (type == SoundPinType::WaveTableBank) {
        return value_.waveTableBankValue == other.value_.waveTableBankValue;
    }

    if (type == SoundPinType::Clip) {
        return ParameterClipPcm(value_.clipValue) == ParameterClipPcm(other.value_.clipValue);
    }

    if (type == SoundPinType::String) {
        return SameParameterText(value_.stringValue, other.value_.stringValue);
    }

    // WaveTable은 Float 배열로 비교한다.
    const SoundPinType arrayType =
        type == SoundPinType::WaveTable ? SoundPinType::FloatArray : type;
    if (!IsSoundArrayType(arrayType) || array_.count != other.array_.count) {
        return false;
    }

    for (uint32 index = 0; index < array_.count; ++index) {
        const SoundValue left = SoundArrayElement(arrayType, array_.View(), index);
        const SoundValue right = SoundArrayElement(arrayType, other.array_.View(), index);
        bool same = false;
        switch (left.type) {
        case SoundPinType::Float:
            same = left.floatValue == right.floatValue;
            break;
        case SoundPinType::Int:
            same = left.intValue == right.intValue;
            break;
        case SoundPinType::Bool:
            same = left.boolValue == right.boolValue;
            break;
        case SoundPinType::Time:
            same = left.timeValue == right.timeValue;
            break;
        case SoundPinType::Clip:
            same = ParameterClipPcm(left.clipValue) == ParameterClipPcm(right.clipValue);
            break;
        case SoundPinType::WaveTableBank:
            same = left.waveTableBankValue == right.waveTableBankValue;
            break;
        default:
            same = SameParameterText(ParameterElementString(left), ParameterElementString(right));
            break;
        }

        if (!same) {
            return false;
        }
    }

    return true;
}

} // namespace rocks::soundgraph
