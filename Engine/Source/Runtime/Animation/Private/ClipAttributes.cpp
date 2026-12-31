#include <Animation/ClipAttributes.h>

#include "AnimationInternal.h"

#include <Animation/ClipPlaybackAttribute.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Assert.h>
#include <Core/Move.h>
#include <Platform/Memory.h>

// 클립에 든 애니메이션 속성의 검증과 변환이다(Docs/Design/AnimationRuntime 10.2절).
namespace rocks {

namespace {

// Transform의 수에서 회전의 자리다(이동 3개 뒤).
constexpr usize AttributeRotationPlace = 3;

Result<void> TooManyInClip(ClipDiagnostic* failure, ClipIssue issue,
                           uint32 index = ClipNoIndex) noexcept {
    return animation_detail::ClipFail(failure, AssetDiagnosticCode::InvalidClipData,
                                      ErrorCode::CapacityExceeded, issue, index);
}

bool IsUnitRotation(const float* values) noexcept {
    double lengthSquared = 0.0;
    for (usize index = 0; index < 4; ++index) {
        const double value = static_cast<double>(values[index]);
        lengthSquared += value * value;
    }

    return math::Abs(lengthSquared - 1.0) <= BoneRotationNormalizedTolerance;
}

Result<void> ValidateAttributeTimes(const ClipAttributeTrack& track, uint32 index, float end,
                                    ClipDiagnostic* failure) noexcept {
    for (uint32 key = 0; key < track.times.Size(); ++key) {
        const float time = track.times[key];
        const bool isInside = time >= 0.0f && time <= end;
        if (!isInside || (key != 0 && !(time > track.times[key - 1]))) {
            return animation_detail::ClipInvalid(failure, ClipIssue::AttributeKeyTime, index, key);
        }
    }

    return Result<void>::Success();
}

Result<void> ValidateAttributeValues(const ClipAttributeTrack& track, uint32 index,
                                     ClipDiagnostic* failure) noexcept {
    const usize stride = ClipAttributeNumberCount(track.type);
    for (usize at = 0; at < track.numbers.Size(); ++at) {
        if (!math::IsFinite(track.numbers[at])) {
            return animation_detail::ClipInvalid(failure, ClipIssue::NonFiniteAttributeKey, index,
                                                 static_cast<uint32>(at / stride));
        }
    }

    if (track.type == AnimationAttributeType::Quaternion ||
        track.type == AnimationAttributeType::Transform) {
        const usize place =
            track.type == AnimationAttributeType::Transform ? AttributeRotationPlace : 0;
        for (uint32 key = 0; key < track.times.Size(); ++key) {
            if (!IsUnitRotation(&track.numbers[key * stride + place])) {
                return animation_detail::ClipInvalid(
                    failure, ClipIssue::AttributeRotationNotNormalized, index, key);
            }
        }
    }

    for (uint32 key = 0; key < track.texts.Size(); ++key) {
        if (track.texts[key].View().ByteCount() > ClipMaxAttributeTextBytes) {
            return animation_detail::ClipInvalid(failure, ClipIssue::AttributeTextTooLong, index,
                                                 key);
        }
    }

    return Result<void>::Success();
}

Result<void> ValidateAttribute(const ClipAttributeTrack& track, uint32 index, float end,
                               ClipDiagnostic* failure) noexcept {
    if (!animation_detail::IsUsableName(track.bone) ||
        !animation_detail::IsUsableName(track.name)) {
        return animation_detail::ClipInvalid(failure, ClipIssue::InvalidAttributeName, index);
    }

    if (static_cast<uint32>(track.type) >= AnimationAttributeTypeCount) {
        return animation_detail::ClipInvalid(failure, ClipIssue::InvalidAttributeType, index);
    }

    const usize keys = track.times.Size();
    if (keys > static_cast<usize>(ClipMaxFrames) + 1) {
        return TooManyInClip(failure, ClipIssue::AttributeKeyCount, index);
    }

    const usize integers = track.type == AnimationAttributeType::Int ? keys : 0;
    const usize texts = track.type == AnimationAttributeType::Text ? keys : 0;
    if (keys == 0 || track.numbers.Size() != keys * ClipAttributeNumberCount(track.type) ||
        track.integers.Size() != integers || track.texts.Size() != texts) {
        return animation_detail::ClipInvalid(failure, ClipIssue::AttributeKeyCount, index);
    }

    if (auto valid = ValidateAttributeTimes(track, index, end, failure); !valid) {
        return valid;
    }

    return ValidateAttributeValues(track, index, failure);
}

StringView AttributeTextOf(const SharedPtr<const String>& text) noexcept {
    return text ? text->View() : StringView();
}

// 이름, 타입, 글이 아닌 값을 옮긴다.
template <typename From, typename To>
Result<void> CopyAttributeKeys(const From& from, To& to) noexcept {
    to.bone = from.bone;
    to.name = from.name;
    to.type = from.type;
    if (auto copied = to.times.TryAppend(from.times.View()); !copied) {
        return copied;
    }

    if (auto copied = to.numbers.TryAppend(from.numbers.View()); !copied) {
        return copied;
    }

    if (auto copied = to.integers.TryAppend(from.integers.View()); !copied) {
        return copied;
    }

    return to.texts.TryReserve(from.texts.Size());
}

Result<void> PushAttributeText(StringView text, Array<String>& out) noexcept {
    String copied(out.GetAllocator());
    if (auto assigned = copied.TryAssign(text); !assigned) {
        return assigned;
    }

    return out.TryPushBack(Move(copied));
}

// 두 키의 값이 똑같은지다. 수는 bit로 견준다.
bool IsSameAttributeKey(const ClipPlaybackAttribute& attribute, usize left, usize right) noexcept {
    const usize stride = ClipAttributeNumberCount(attribute.type);
    if (stride != 0) {
        return platform::MemoryEquals(&attribute.numbers[left * stride],
                                      &attribute.numbers[right * stride], stride * sizeof(float));
    }

    if (attribute.type == AnimationAttributeType::Int) {
        return attribute.integers[left] == attribute.integers[right];
    }

    return AttributeTextOf(attribute.texts[left]) == AttributeTextOf(attribute.texts[right]);
}

// 키 from을 앞의 빈 자리 to로 옮긴다.
void MoveAttributeKey(ClipPlaybackAttribute& attribute, usize from, usize to) noexcept {
    if (from == to) {
        return;
    }

    attribute.times[to] = attribute.times[from];
    const usize stride = ClipAttributeNumberCount(attribute.type);
    for (usize at = 0; at < stride; ++at) {
        attribute.numbers[to * stride + at] = attribute.numbers[from * stride + at];
    }

    if (attribute.type == AnimationAttributeType::Int) {
        attribute.integers[to] = attribute.integers[from];
    } else if (attribute.type == AnimationAttributeType::Text) {
        attribute.texts[to] = Move(attribute.texts[from]);
    }
}

} // namespace

Result<void> ValidateClipAttributes(Span<const ClipAttributeTrack> attributes, double length,
                                    ClipDiagnostic* failure) noexcept {
    if (attributes.Size() > ClipMaxAttributes) {
        return TooManyInClip(failure, ClipIssue::TooManyAttributes);
    }

    const float end = static_cast<float>(length);
    for (uint32 index = 0; index < attributes.Size(); ++index) {
        const ClipAttributeTrack& track = attributes[index];
        if (auto valid = ValidateAttribute(track, index, end, failure); !valid) {
            return valid;
        }

        for (uint32 earlier = 0; earlier < index; ++earlier) {
            const ClipAttributeTrack& other = attributes[earlier];
            if (other.type == track.type && other.name == track.name && other.bone == track.bone) {
                return animation_detail::ClipInvalid(failure, ClipIssue::DuplicateAttribute, index,
                                                     earlier);
            }
        }
    }

    return Result<void>::Success();
}

Result<void> CopyClipAttributes(Span<const ClipAttributeTrack> attributes,
                                Array<ClipAttributeTrack>& out) noexcept {
    for (const ClipAttributeTrack& track : attributes) {
        ClipAttributeTrack copy(out.GetAllocator());
        if (auto copied = CopyAttributeKeys(track, copy); !copied) {
            return copied;
        }

        for (const String& text : track.texts) {
            if (auto pushed = PushAttributeText(text.View(), copy.texts); !pushed) {
                return pushed;
            }
        }

        if (auto pushed = out.TryPushBack(Move(copy)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> ReadClipPlaybackAttributes(Span<const ClipAttributeTrack> attributes,
                                        Array<ClipPlaybackAttribute>& out) noexcept {
    for (const ClipAttributeTrack& track : attributes) {
        ClipPlaybackAttribute read(out.GetAllocator());
        if (auto copied = CopyAttributeKeys(track, read); !copied) {
            return copied;
        }

        for (const String& text : track.texts) {
            SharedPtr<const String> shared;
            if (!text.View().IsEmpty()) {
                String copied(out.GetAllocator());
                if (auto assigned = copied.TryAssign(text.View()); !assigned) {
                    return assigned;
                }

                auto made = SharedPtr<String>::TryMake(out.GetAllocator(), Move(copied));
                if (!made) {
                    return Result<void>::Failure(made.Error());
                }

                shared = Move(made.Value());
            }

            if (auto pushed = read.texts.TryPushBack(Move(shared)); !pushed) {
                return pushed;
            }
        }

        if (auto pushed = out.TryPushBack(Move(read)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> WriteClipPlaybackAttributes(Span<const ClipPlaybackAttribute> attributes,
                                         Array<ClipAttributeTrack>& out) noexcept {
    for (const ClipPlaybackAttribute& attribute : attributes) {
        ClipAttributeTrack track(out.GetAllocator());
        if (auto copied = CopyAttributeKeys(attribute, track); !copied) {
            return copied;
        }

        for (const SharedPtr<const String>& text : attribute.texts) {
            if (auto pushed = PushAttributeText(AttributeTextOf(text), track.texts); !pushed) {
                return pushed;
            }
        }

        if (auto pushed = out.TryPushBack(Move(track)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

void FoldClipAttributeKeys(ClipPlaybackAttribute& attribute) noexcept {
    const usize count = attribute.times.Size();
    if (count < 2) {
        return;
    }

    // 앞 키와 같은지를 옮기기 전에 본다. 옮긴 자리는 늘 읽을 자리보다 앞이다.
    usize kept = 1;
    bool isSameAsPrevious = IsSameAttributeKey(attribute, 1, 0);
    bool isConstant = true;
    for (usize key = 1; key < count; ++key) {
        const bool isLast = key + 1 == count;
        const bool isSameAsNext = !isLast && IsSameAttributeKey(attribute, key, key + 1);
        isConstant = isConstant && isSameAsPrevious;
        const bool isMiddle = isSameAsPrevious && isSameAsNext;
        isSameAsPrevious = isSameAsNext;
        if (!isMiddle && !(isLast && isConstant)) {
            MoveAttributeKey(attribute, key, kept);
            ++kept;
        }
    }

    const usize stride = ClipAttributeNumberCount(attribute.type);
    // 줄이는 크기 조정은 할당하지 않는다.
    ROCKS_ASSERT(attribute.times.TryResize(kept).IsOk());
    ROCKS_ASSERT(attribute.numbers.TryResize(kept * stride).IsOk());
    if (attribute.type == AnimationAttributeType::Int) {
        ROCKS_ASSERT(attribute.integers.TryResize(kept).IsOk());
    } else if (attribute.type == AnimationAttributeType::Text) {
        ROCKS_ASSERT(attribute.texts.TryResize(kept).IsOk());
    }
}

} // namespace rocks
