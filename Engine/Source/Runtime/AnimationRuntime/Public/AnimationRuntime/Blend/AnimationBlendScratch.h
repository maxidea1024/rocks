#pragma once

#include <AnimationRuntime/CurveSet.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Transform.h>
#include <Core/Result.h>

namespace rocks {

class PoseSkeleton;
struct AnimationBlendData;

// 애니메이션 블렌드 평가의 작업 버퍼다(EvaluateAnimationBlend, EvaluateAnimationBlendCurves).
// 내용은 함수가 정하고 부르는 쪽은 읽지 않는다.
//
// 수명: 할당기는 이 값보다 오래 살아야 한다. 스레드: 평가 하나가 하나를 쓴다.
struct AnimationBlendScratch {
    explicit AnimationBlendScratch(Allocator& allocator) noexcept
        : local(allocator), component(allocator), baseLocal(allocator), curves(allocator),
          baseCurves(allocator), boneEntries(allocator) {
    }

    // data를 bones의 메시로 평가할 자리를 모두 잡고 본별 가중의 표를 만든다. 메시나 블렌드가 바뀔
    // 때 부른다. 오류: 할당 실패. 다시 부를 수 있다.
    ROCKS_ANIMATIONRUNTIME_API Result<void> Prepare(const AnimationBlendData& data,
                                                    const PoseSkeleton& bones) noexcept;

    // 표본 하나의 local pose다.
    Array<Transform3f> local;
    Array<Transform3f> component;
    // 가산 클립의 기준 pose다.
    Array<Transform3f> baseLocal;
    // 표본 하나의 커브와 가산 클립의 기준 커브다.
    CurveSet curves;
    CurveSet baseCurves;
    // 본마다 쓸 본별 가중의 번호다(BuildAnimationBlendBoneEntries). 본별 속도가 없으면 비어 있다.
    Array<int32> boneEntries;
};

} // namespace rocks
