#pragma once

#include <Animation/Composition/AnimationCompositionHandle.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <MotionWarping/MotionWarpWindowPhase.h>

namespace rocks {

// 재생이 지나는 구간 하나다(Docs/Design/MotionWarping 4.3절). MotionWarpingComponent의 알림과
// CopyActiveWindows가 준다. 알림을 구독하는 파일은
// <MotionWarpingWorld/MotionWarpWindowInfo.generated.h>를 include한다.
ROCKS_STRUCT(ScriptType, Name = "MotionWarpWindow")
struct MotionWarpWindowInfo {
    ROCKS_GENERATED_BODY()

    // 구간이 있는 재생이다.
    ROCKS_PROPERTY(ScriptReadOnly) AnimationCompositionHandle handle;
    // 목표의 이름이다. 이동 배율 구간이면 비어 있다. Sparks의 알림은 문자열로 함께 준다.
    ROCKS_PROPERTY() Name target;
    // 재생의 타임라인 시간(초)이다.
    ROCKS_PROPERTY(ScriptReadOnly) float start = 0.0f;
    ROCKS_PROPERTY(ScriptReadOnly) float end = 0.0f;
    // 끝난 구간의 알림에서는 Waiting이다.
    ROCKS_PROPERTY(ScriptReadOnly)
    MotionWarpWindowPhase phase = MotionWarpWindowPhase::Waiting;
    // beforeUpdate 안에서만 참일 수 있다. 이번 진행에서 처음 들어선다.
    ROCKS_PROPERTY(ScriptReadOnly) bool isStarting = false;
};

} // namespace rocks
