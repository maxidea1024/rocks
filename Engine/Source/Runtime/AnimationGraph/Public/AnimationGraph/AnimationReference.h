#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>

namespace rocks {

// 그래프가 가리키는 에셋의 종류다. 번호는 프로그램에 적는 값이라 바꾸지 않는다.
enum class AnimationReferenceKind : uint8 {
    Clip = 0,
    Blend = 1,
    Curve = 2
};

inline constexpr uint32 AnimationReferenceKindCount = 3;

// 가리키는 에셋이 없다는 번호다.
inline constexpr uint32 NoAnimationReference = 0xFFFFFFFFu;

// 그래프가 가리키는 에셋 하나다(Docs/Design/AnimationGraph 13.9절). 프로그램의 참조 표는 이것의
// 목록이고, 종류마다 에셋의 참조 배열과 순서가 같다.
struct AnimationReference {
    AnimationReferenceKind kind = AnimationReferenceKind::Clip;
    // 대표 에셋 id의 값이다.
    Guid asset;

    friend bool operator==(const AnimationReference& left,
                           const AnimationReference& right) noexcept {
        return left.kind == right.kind && left.asset == right.asset;
    }
};

} // namespace rocks
