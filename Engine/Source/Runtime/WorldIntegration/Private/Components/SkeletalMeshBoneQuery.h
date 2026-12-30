#pragma once

#include <AnimationRuntime/PoseChannels.h>
#include <AnimationRuntime/RequiredBones.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Result.h>

namespace rocks {

struct SkinnedMeshShared;

// SkeletalMeshComponent::EvaluateAnimationBones의 작업 버퍼다(Docs/Design/AnimationComposition
// 8.4절). 같은 메시와 본 목록으로 다시 부르면 할당하지 않는다. WorldIntegration 비공개 타입이다.
//
// 수명: 할당기는 이 객체보다 오래 살아야 한다. 스레드: World의 게임 스레드 전용이다.
struct SkeletalMeshBoneQuery {
    explicit SkeletalMeshBoneQuery(Allocator& allocator) noexcept;

    // mesh에서 boneList와 조상을 계산할 준비를 한다. everyBone이 참이면 메시의 모든 본을 계산한다.
    // 오류: 본 번호가 범위 밖이면 InvalidArgument, 할당 실패. 실패하면 다음 호출이 다시 준비한다.
    Result<void> Prepare(const SkinnedMeshShared& mesh, Span<const uint16> boneList,
                         bool everyBone) noexcept;

    // 준비한 메시 사본의 번호와 본 목록이다. 번호가 0이면 준비하지 않았다.
    uint64 meshGeneration = 0;
    bool hasEveryBone = false;
    Array<uint16> bones;
    RequiredBones required;
    // 길이는 메시 본 수다.
    Array<Transform3f> local;
    Array<Transform3f> component;
    PoseChannels channels;
};

} // namespace rocks
