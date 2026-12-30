#pragma once

#include <AnimationRuntime/Attributes/AnimationAttributeBlender.h>
#include <AnimationRuntime/PoseChannels.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>

namespace rocks {

// EvaluateAnimationSlot의 작업 버퍼다(Docs/Design/AnimationComposition 7.1절). 내용은 함수가 정하고
// 부르는 쪽은 읽지 않는다. 하나를 계속 쓰면 재생 수와 본 수가 늘 때만 할당한다.
//
// 수명: 할당기는 이 값보다 오래 살아야 한다. 스레드: 평가 하나가 하나를 쓴다.
struct AnimationSlotScratch {
    explicit AnimationSlotScratch(Allocator& allocator) noexcept
        : poses(allocator), component(allocator), baseLocal(allocator), channels(allocator),
          baseChannels(allocator), attributeBlender(allocator), blendPoses(allocator),
          blendCurves(allocator), blendWeights(allocator), boneWeights(allocator),
          boneWeightRows(allocator) {
    }

    // 재생마다 본 수만큼 이어 둔 local pose다.
    Array<Transform3f> poses;
    Array<Transform3f> component;
    // 가산 클립의 기준 pose다.
    Array<Transform3f> baseLocal;
    // 재생마다 하나인 커브와 속성이다.
    Array<PoseChannels> channels;
    PoseChannels baseChannels;
    AnimationAttributeBlender attributeBlender;
    // 블렌드에 넘기는 목록이다. poses와 channels를 가리킨다.
    Array<Span<const Transform3f>> blendPoses;
    Array<const CurveSet*> blendCurves;
    Array<float> blendWeights;
    // 본별 블렌드에서 pose마다 본 수만큼 이어 둔 가중이다. boneWeightRows는 그 목록이다.
    Array<float> boneWeights;
    Array<Span<const float>> boneWeightRows;
};

} // namespace rocks
