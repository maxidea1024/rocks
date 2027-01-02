#pragma once

#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <Object/SoftObjectRef.h>

// 파생 컴포지션이 부모의 클립 하나를 무엇으로 바꾸는지다(Docs/Design/AnimationComposition 14.1절,
// UE FAssetMapping). 이 struct는 EditorOnly 필드(AnimationComposition::substitutions) 안에만
// 놓인다.
namespace rocks {

class AnimationClip;

ROCKS_STRUCT()
struct AnimationCompositionSubstitution {
    ROCKS_GENERATED_BODY()

    explicit AnimationCompositionSubstitution(Allocator& allocator) noexcept : source(allocator) {
    }

    // 부모가 쓰는 클립이다. 부모를 열면 함께 열리므로 여기에서는 붙들지 않는다. 부모가 더는 쓰지
    // 않는 클립이면 이 항목은 결과에 영향을 주지 않는다.
    ROCKS_PROPERTY() SoftObjectRef<AnimationClip> source;
    // 대신 쓸 클립이다. source와 스켈레톤이 같고 가산인지도 같아야 한다.
    ROCKS_PROPERTY() ObjectRef<AnimationClip> target;
};

} // namespace rocks
