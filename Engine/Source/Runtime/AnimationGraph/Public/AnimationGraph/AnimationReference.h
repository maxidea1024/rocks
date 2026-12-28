#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>

namespace rocks {

// 그래프가 가리키는 에셋의 종류다. 번호는 프로그램에 적는 값이라 바꾸지 않는다.
enum class AnimationReferenceKind : uint8 {
    Clip = 0,
    Blend = 1,
    Curve = 2,
    // 부르는 다른 애니메이션 그래프다.
    Graph = 3,
    // 노드의 모듈이 정한 에셋이다(AnimationNodeType::assetFields).
    NodeAsset = 4
};

inline constexpr uint32 AnimationReferenceKindCount = 5;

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
