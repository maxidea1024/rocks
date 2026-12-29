#pragma once

#include <AnimationGraph/AnimationValueType.h>
#include <Base/Types.h>
#include <Core/Text/Name.h>
#include <Platform/Memory.h>

namespace rocks {

struct AnimationGraphValue;

// 실행 중의 값 하나다(Docs/Design/AnimationGraph 13.2절). 12바이트이고 타입을 갖지 않는다. 읽는
// 쪽이 타입을 안다. 프로그램을 로드할 때 핀의 타입을 모두 확인하므로 실행 중에는 다시 보지 않는다.
//
// 기본값은 어느 타입으로 읽어도 0, 거짓, 빈 이름이다. 이름은 비교에 필요한 것만 담는다. 한 NamePool
// 안에서는 Name의 ==와 결과가 같다. 원문은 그 pool의 TryFindDisplay로 찾는다. 대소문자는 처음 만든
// 표시의 것이다.
//
// 사용 예(값 노드의 계산 함수):
//   outputs[0] = AnimationValueSlot::FromFloat(inputs[0].AsFloat() + inputs[1].AsFloat());
class AnimationValueSlot {
public:
    static constexpr uint32 ComponentCount = 3;

    constexpr AnimationValueSlot() noexcept = default;

    static constexpr AnimationValueSlot FromBool(bool value) noexcept {
        AnimationValueSlot slot;
        slot.words_[0] = value ? 1u : 0u;
        return slot;
    }

    static constexpr AnimationValueSlot FromInt(int32 value) noexcept {
        AnimationValueSlot slot;
        slot.words_[0] = static_cast<uint32>(value);
        return slot;
    }

    // Float는 x만, Vec2는 x와 y만 준다.
    static constexpr AnimationValueSlot FromFloat(float x, float y = 0.0f,
                                                  float z = 0.0f) noexcept {
        AnimationValueSlot slot;
        slot.words_[0] = platform::BitCast<uint32>(x);
        slot.words_[1] = platform::BitCast<uint32>(y);
        slot.words_[2] = platform::BitCast<uint32>(z);
        return slot;
    }

    static constexpr AnimationValueSlot FromName(Name value) noexcept {
        AnimationValueSlot slot;
        slot.words_[0] = static_cast<uint32>(value.id);
        slot.words_[1] = static_cast<uint32>(value.id >> 32);
        slot.words_[2] = value.number;
        return slot;
    }

    constexpr bool AsBool() const noexcept {
        return words_[0] != 0;
    }

    constexpr int32 AsInt() const noexcept {
        return static_cast<int32>(words_[0]);
    }

    constexpr float AsFloat() const noexcept {
        return Component(0);
    }

    // 벡터의 성분이다. index는 ComponentCount보다 작아야 한다.
    constexpr float Component(uint32 index) const noexcept {
        return platform::BitCast<float>(words_[index]);
    }

    // 이름의 비교 id와 번호다(Name::id, Name::number). NamePool::TryFindDisplay에 준다.
    constexpr uint64 NameId() const noexcept {
        return static_cast<uint64>(words_[1]) << 32 | words_[0];
    }

    constexpr uint32 NameNumber() const noexcept {
        return words_[2];
    }

    // 두 자리의 bit가 같은지다. Bool, Int, Name은 값의 비교와 같다. Float는 다르다: 0과 -0을 다르게
    // 본다.
    friend constexpr bool operator==(AnimationValueSlot, AnimationValueSlot) noexcept = default;

private:
    uint32 words_[ComponentCount] = {};
};

static_assert(sizeof(AnimationValueSlot) == 12);

// type이 가진 실수 성분의 수다. Bool, Int, Name은 0이다.
constexpr uint32 AnimationValueComponentCount(AnimationValueType type) noexcept {
    switch (type) {
    case AnimationValueType::Float:
        return 1;
    case AnimationValueType::Vec2:
        return 2;
    case AnimationValueType::Vec3:
        return 3;
    case AnimationValueType::Bool:
    case AnimationValueType::Int:
    case AnimationValueType::Name:
        return 0;
    }

    return 0;
}

// 저장한 값에서 type이 쓰는 칸만 읽는다.
ROCKS_ANIMATIONGRAPH_API AnimationValueSlot
MakeAnimationValueSlot(AnimationValueType type, const AnimationGraphValue& value) noexcept;

// 유한하지 않은 성분을 0으로 바꾼다. 바꾼 것이 있으면 참이다.
ROCKS_ANIMATIONGRAPH_API bool SanitizeAnimationValue(AnimationValueType type,
                                                     AnimationValueSlot& value) noexcept;

} // namespace rocks
