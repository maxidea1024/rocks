#pragma once

#include <Animation/AnimationClip.h>
#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Optional.h>

namespace rocks {

// 노드가 내는 자세의 종류다(Docs/Design/AnimationGraph 13.7절). 번호는 프로그램에 적는 값이라
// 바꾸지 않는다.
enum class AnimationPoseSpace : uint8 {
    // 보통 자세다.
    Pose = 0,
    // 로컬 공간의 가산이다.
    LocalAdditive = 1,
    // 회전을 메시 공간에서 더하는 가산이다.
    MeshAdditive = 2,
    // 움직임이 없는 가산이다. 두 공간의 결과가 같아 어느 쪽과도 맞는다.
    AnyAdditive = 3
};

inline constexpr uint32 AnimationPoseSpaceCount = 4;

// 노드의 결과가 입력과 에셋에서 어떻게 정해지는지다.
enum class AnimationPoseRule : uint8 {
    // 입력이 모두 보통 자세이고 결과도 보통 자세다.
    Pose,
    // 입력이 없고 결과가 AnyAdditive다.
    AnyAdditive,
    // 입력이 없고, 노드가 가리키는 하나뿐인 에셋을 따른다.
    Asset,
    // 입력의 공간이 모두 맞아야 하고 결과도 그 공간이다.
    SameAsInputs,
    // 첫 입력은 보통 자세, 나머지는 가산이고 결과는 보통 자세다.
    ApplyAdditive,
    // 입력이 모두 보통 자세이고 결과가 로컬 공간의 가산이다.
    MakeLocalAdditive,
    // 입력이 모두 보통 자세이고 결과가 메시 공간의 가산이다.
    MakeMeshAdditive
};

constexpr AnimationPoseSpace ToAnimationPoseSpace(AdditiveType type) noexcept {
    switch (type) {
    case AdditiveType::None:
        return AnimationPoseSpace::Pose;
    case AdditiveType::LocalSpace:
        return AnimationPoseSpace::LocalAdditive;
    case AdditiveType::MeshSpaceRotation:
        return AnimationPoseSpace::MeshAdditive;
    }

    return AnimationPoseSpace::Pose;
}

// 규칙과 입력에서 결과를 구한다. 입력이 규칙에 맞지 않으면 빈 값이다. rule이 Asset이면 asset을
// 돌려준다. 컴파일러와 로드가 함께 쓴다.
ROCKS_ANIMATIONGRAPH_API Optional<AnimationPoseSpace>
ResolveAnimationPoseSpace(AnimationPoseRule rule, Span<const AnimationPoseSpace> inputs,
                          AnimationPoseSpace asset = AnimationPoseSpace::Pose) noexcept;

} // namespace rocks
