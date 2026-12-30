#pragma once

#include <Base/Types.h>

namespace rocks {

// 값이 들어 있는 표다.
enum class AnimationValueTable : uint8 {
    // 갱신을 시작할 때 복사하는 파라미터다.
    Parameter = 0,
    // 로드할 때 정해지는 상수다.
    Constant = 1,
    // 명령의 결과다.
    Result = 2
};

// 값 하나를 가리킨다(Docs/Design/AnimationGraph 13.6절). 위의 두 bit가 표이고 나머지가 표 안의
// 번호다. 프로그램에 bits를 그대로 적는다.
struct AnimationValueRef {
    static constexpr uint32 IndexBits = 30;
    static constexpr uint32 MaxIndex = (1u << IndexBits) - 1;

    uint32 bits = 0;

    static constexpr AnimationValueRef Make(AnimationValueTable table, uint32 index) noexcept {
        return AnimationValueRef{(static_cast<uint32>(table) << IndexBits) | index};
    }

    constexpr AnimationValueTable Table() const noexcept {
        return static_cast<AnimationValueTable>(bits >> IndexBits);
    }

    constexpr uint32 Index() const noexcept {
        return bits & MaxIndex;
    }

    friend constexpr bool operator==(AnimationValueRef, AnimationValueRef) noexcept = default;
};

} // namespace rocks
