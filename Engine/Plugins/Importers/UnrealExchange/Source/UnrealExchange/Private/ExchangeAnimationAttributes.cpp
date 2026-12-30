#include "ExchangeAnimationAttributes.h"

#include <Animation/AnimationClip.h>
#include <Animation/ClipAttributes.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>

namespace rocks::exchange_detail {

namespace exchange_animation_attributes {

constexpr LogCategory LogUnrealExchangeAttributes{"UnrealExchangeAttributes"};

// 묶음의 타입 이름이다(AnimationAttributeType의 번호 순).
constexpr StringView TypeNames[] = {"Float", "Int", "Vector", "Quaternion", "Transform", "Text"};
static_assert(sizeof(TypeNames) / sizeof(TypeNames[0]) == AnimationAttributeTypeCount);

// 여섯 타입이 아니면 묶음에 UE struct의 경로가 있다.
constexpr StringView PathStart = "/";

// Transform의 수에서 회전의 자리다(이동 3개 뒤).
constexpr usize RotationPlace = 3;

// 키 하나의 수가 가장 많은 타입(Transform)의 수다.
constexpr usize MaxNumbersPerKey = ClipAttributeNumberCount(AnimationAttributeType::Transform);

// 키의 시각은 float이라 클립의 끝에 있어야 할 키가 조금 벗어날 수 있다. 이만큼(초)은 값을 그대로
// 두고 시각만 끝으로 맞춘다.
constexpr float EndTolerance = 1.0e-4f;

// 까닭이다. 읽을 수 있으면 비어 있다.
using SkipReason = StringView;

// 클립 안에 남길 키의 범위다.
struct KeptKeys {
    usize first = 0;
    usize count = 0;
};

// UE의 SetKeys는 시각을 정렬하지 않으므로 거꾸로인 것도 온다.
SkipReason CheckTimes(Span<const float> times) noexcept {
    for (usize key = 0; key < times.Size(); ++key) {
        if (!math::IsFinite(times[key])) {
            return "a key time is not finite";
        }

        if (key != 0 && !(times[key] > times[key - 1])) {
            return "the key times do not increase";
        }
    }

    return {};
}

// 키 key와 다음 키 사이의 시각 time에서 값을 섞어 out에 쓴다. 재생할 때와 같은 방식이다.
void MixKeys(const ExchangeAttributeValues& keys, AnimationAttributeType type, usize key,
             float time, float* out) noexcept {
    const usize stride = ClipAttributeNumberCount(type);
    const float* const from = &keys.numbers[key * stride];
    const float* const to = from + stride;
    const double start = static_cast<double>(keys.times[key]);
    const float right = static_cast<float>((static_cast<double>(time) - start) /
                                           (static_cast<double>(keys.times[key + 1]) - start));
    const float left = 1.0f - right;
    for (usize at = 0; at < stride; ++at) {
        out[at] = from[at] * left + to[at] * right;
    }

    if (type != AnimationAttributeType::Quaternion && type != AnimationAttributeType::Transform) {
        return;
    }

    // 회전은 가까운 쪽으로 간다.
    const usize place = type == AnimationAttributeType::Transform ? RotationPlace : 0;
    const Quat first(from[place], from[place + 1], from[place + 2], from[place + 3]);
    const Quat second(to[place], to[place + 1], to[place + 2], to[place + 3]);
    const float sign =
        first.x * second.x + first.y * second.y + first.z * second.z + first.w * second.w >= 0.0f
            ? right
            : -right;
    const auto mixed = Quat(first.x * left + second.x * sign, first.y * left + second.y * sign,
                            first.z * left + second.z * sign, first.w * left + second.w * sign)
                           .TryNormalize();
    const Quat rotation = mixed ? mixed.Value() : first;
    out[place] = rotation.x;
    out[place + 1] = rotation.y;
    out[place + 2] = rotation.z;
    out[place + 3] = rotation.w;
}

// 클립 밖의 키를 잘라 낸다. UE는 임포트 범위보다 긴 FBX 커브의 키를 그대로 두고 클립 안에서만
// 재생한다. 클립 안의 값이 달라지지 않게 잘린 자리에는 그 시각의 값으로 키를 둔다. keys에는 키가
// 하나 이상 있고 시각은 커지며 값은 FixNumbers를 지났다.
KeptKeys KeepInside(ExchangeAttributeValues& keys, AnimationAttributeType type,
                    float end) noexcept {
    const Span<float> times = keys.times.View();
    // 0 이하인 마지막 키와 끝 이상인 첫 키다. 없으면 첫 키와 마지막 키다.
    usize first = 0;
    while (first + 1 < times.Size() && times[first + 1] <= 0.0f) {
        ++first;
    }

    usize last = times.Size() - 1;
    while (last > first && times[last - 1] >= end) {
        --last;
    }

    if (first == last) {
        times[first] = math::Clamp(times[first], 0.0f, end);
        return {first, 1};
    }

    const usize stride = ClipAttributeNumberCount(type);
    const bool cutsStart = times[first] < -EndTolerance;
    const bool cutsEnd = times[last] > end + EndTolerance;
    float startValue[MaxNumbersPerKey];
    float endValue[MaxNumbersPerKey];
    if (stride != 0 && cutsStart) {
        MixKeys(keys, type, first, 0.0f, startValue);
    }

    if (stride != 0 && cutsEnd) {
        MixKeys(keys, type, last - 1, end, endValue);
    }

    for (usize at = 0; at < stride; ++at) {
        if (cutsStart) {
            keys.numbers[first * stride + at] = startValue[at];
        }

        if (cutsEnd) {
            keys.numbers[last * stride + at] = endValue[at];
        }
    }

    times[first] = math::Max(times[first], 0.0f);
    if (stride == 0 && cutsEnd) {
        // Int와 Text는 다음 키까지 앞의 값이다.
        --last;
    } else {
        times[last] = math::Min(times[last], end);
    }

    // 길이가 0인 클립에는 키 하나만 남는다.
    return {first, times[last] > times[first] ? last - first + 1 : 1};
}

SkipReason CheckTexts(Span<const StringView> texts) noexcept {
    for (const StringView text : texts) {
        if (text.ByteCount() > ClipMaxAttributeTextBytes) {
            return "a text is too long";
        }
    }

    return {};
}

bool IsNone(StringView name) noexcept {
    return name.IsEmpty() || EqualsIgnoringAsciiCase(name, NoneName);
}

// 같은 속성인지다. 이름은 ASCII 대소문자를 가리지 않는다.
bool IsSame(const ClipImportAttribute& left, const ClipImportAttribute& right) noexcept {
    return left.type == right.type && EqualsIgnoringAsciiCase(left.name, right.name) &&
           EqualsIgnoringAsciiCase(left.bone, right.bone);
}

// 수가 유한한지 보고 회전의 길이를 1로 맞춘다. UE는 보간한 뒤에 맞춘다.
SkipReason FixNumbers(Span<float> numbers, AnimationAttributeType type) noexcept {
    for (const float number : numbers) {
        if (!math::IsFinite(number)) {
            return "a value is not finite";
        }
    }

    if (type != AnimationAttributeType::Quaternion && type != AnimationAttributeType::Transform) {
        return {};
    }

    const usize stride = ClipAttributeNumberCount(type);
    for (usize at = type == AnimationAttributeType::Transform ? RotationPlace : 0;
         at < numbers.Size(); at += stride) {
        const auto unit =
            Quat(numbers[at], numbers[at + 1], numbers[at + 2], numbers[at + 3]).TryNormalize();
        if (!unit) {
            return "a rotation has no length";
        }

        numbers[at] = unit.Value().x;
        numbers[at + 1] = unit.Value().y;
        numbers[at + 2] = unit.Value().z;
        numbers[at + 3] = unit.Value().w;
    }

    return {};
}

// 배열의 값을 read로 하나씩 읽어 out에 더한다. 형식이 틀리면 CorruptData다.
template <typename T, typename Read>
Result<void> ReadItems(JsonValue items, Array<T>& out, Read&& read) noexcept {
    if (auto reserved = out.TryReserve(items.Size()); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < items.Size(); ++index) {
        T value{};
        if (!read(items.At(index), value)) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        (void)out.TryPushBack(Move(value));
    }

    return Result<void>::Success();
}

// 키를 읽는다. 값의 수가 시각의 수와 맞지 않으면 CorruptData다.
Result<void> ReadKeys(JsonValue item, AnimationAttributeType type,
                      ExchangeAttributeValues& out) noexcept {
    const JsonValue times = Member(item, "times");
    const JsonValue values = Member(item, "values");
    const usize numbers = ClipAttributeNumberCount(type);
    if (!times.IsArray() || !values.IsArray() ||
        values.Size() != times.Size() * (numbers != 0 ? numbers : 1)) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    if (auto read = ReadItems(times, out.times, OptFloat); !read) {
        return read;
    }

    switch (type) {
    case AnimationAttributeType::Int:
        return ReadItems(values, out.integers, ReadInt32);
    case AnimationAttributeType::Text:
        return ReadItems(values, out.texts, ReadString);
    default:
        return ReadItems(values, out.numbers, OptFloat);
    }
}

} // namespace exchange_animation_attributes

Result<void> ReadExchangeAttributes(ExchangeMeshContext& context, JsonValue data,
                                    StringView objectPath, float end,
                                    Array<ExchangeAttributeValues>& values,
                                    Array<ClipImportAttribute>& attributes,
                                    uint32& skipped) noexcept {
    using namespace exchange_animation_attributes;
    const JsonValue items = Member(data, "attributes");
    if (!OptArray(items)) {
        return context.Corrupt(0);
    }

    for (usize index = 0; index < items.Size(); ++index) {
        const JsonValue item = items.At(index);
        ClipImportAttribute attribute;
        StringView typeName;
        if (!ReadString(Member(item, "bone"), attribute.bone) ||
            !ReadString(Member(item, "name"), attribute.name) ||
            !ReadString(Member(item, "type"), typeName)) {
            return context.Corrupt(index);
        }

        const usize type = FindName(TypeNames, typeName);
        const bool isKnown = type < AnimationAttributeTypeCount;
        if (!isKnown && !typeName.IsEmpty() && !typeName.StartsWith(PathStart)) {
            return context.Corrupt(index);
        }

        ExchangeAttributeValues read(context.allocator);
        SkipReason reason = "its value type is not supported";
        if (isKnown) {
            attribute.type = static_cast<AnimationAttributeType>(type);
            if (auto keys = ReadKeys(item, attribute.type, read); !keys) {
                return keys.Error() == ErrorCode::CorruptData ? context.Corrupt(index) : Move(keys);
            }

            for (const ClipImportAttribute& other : attributes) {
                if (IsSame(other, attribute)) {
                    return context.Corrupt(index);
                }
            }

            reason = {};
            if (IsNone(attribute.bone) || IsNone(attribute.name)) {
                reason = "it has no bone or name";
            } else if (read.times.IsEmpty()) {
                reason = "it has no keys";
            } else if (reason = CheckTimes(read.times.View()); reason.IsEmpty()) {
                reason = FixNumbers(read.numbers.View(), attribute.type);
            }
        }

        KeptKeys kept;
        if (reason.IsEmpty()) {
            kept = KeepInside(read, attribute.type, end);
            if (kept.count > static_cast<usize>(ClipMaxFrames) + 1) {
                reason = "it has too many keys";
            } else if (!read.texts.IsEmpty()) {
                reason = CheckTexts(read.texts.View().Slice(kept.first, kept.count));
            }
        }

        if (reason.IsEmpty() && attributes.Size() >= ClipMaxAttributes) {
            reason = "the clip has too many attributes";
        }

        if (!reason.IsEmpty()) {
            Log::Warning(LogUnrealExchangeAttributes,
                         "Unreal animation {Path}: attribute {Attribute} of bone {Bone} ({Type}) "
                         "is not imported because {Reason}",
                         objectPath, attribute.name, attribute.bone, typeName, reason);
            ++skipped;
            continue;
        }

        const usize stride = ClipAttributeNumberCount(attribute.type);
        attribute.times = read.times.View().Slice(kept.first, kept.count);
        attribute.numbers = read.numbers.View().Slice(kept.first * stride, kept.count * stride);
        if (attribute.type == AnimationAttributeType::Int) {
            attribute.integers = read.integers.View().Slice(kept.first, kept.count);
        } else if (attribute.type == AnimationAttributeType::Text) {
            attribute.texts = read.texts.View().Slice(kept.first, kept.count);
        }

        if (auto pushed = values.TryPushBack(Move(read)); !pushed) {
            return pushed;
        }

        if (auto pushed = attributes.TryPushBack(attribute); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::exchange_detail
