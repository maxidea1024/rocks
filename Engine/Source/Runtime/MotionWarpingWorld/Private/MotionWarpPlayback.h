#pragma once

#include "MotionWarpWindowRecord.h"

#include <Animation/Composition/AnimationCompositionHandle.h>
#include <AnimationRuntime/Composition/AnimationCompositionData.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <MotionWarping/MotionWarpStep.h>
#include <Object/ObjectHandle.h>

namespace rocks::detail {

// 재생 하나와 그 구간이다.
struct MotionWarpPlayback {
    explicit MotionWarpPlayback(Allocator& allocator) noexcept
        : steps(allocator), records(allocator) {
    }

    AnimationCompositionHandle handle;
    ObjectHandle mesh;
    // 에셋의 구간을 모으기 전에는 비어 있다. 구간이 이 안의 설정을 가리킨다.
    SharedPtr<const AnimationCompositionData> data;
    // 움직임이 끝나는 타임라인 위치다(FindMotionWarpMotionEnd). 진행할 때마다 다시 구한다.
    float motionEnd = 0.0f;
    // 에셋의 구간, 코드로 더한 구간의 차례다. 둘은 크기가 같다.
    Array<MotionWarpStep> steps;
    Array<MotionWarpWindowRecord> records;
    // 마지막으로 구간의 상태에 반영한 SkeletalMeshComponent::RootMotionSourcesSerial이다.
    uint64 settledSerial = 0;
    // 지난 Tick에 이동이 가져갈 움직임을 기다렸고, 그 뒤로 이동이 가져가지 않았다.
    bool isWaitingForMove = false;
};

} // namespace rocks::detail
