#pragma once

#include <Animation/AnimationClip.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>

namespace rocks {
struct RetargetCurveOutput;
}

namespace rocks::clip_retarget {

// 새 클립에 넣을 값이다. AnimationClip에서 참조(뼈대와 기준 클립)를 뺀 모든 필드다. 필드가 늘면
// 여기에도 더한다(시험이 리플렉션으로 본다).
//
//   ClipFields fields(registry.ObjectAllocator());
//   fields.Copy(source, curves);
//   fields.Exchange(clip);      // 새 값을 넣는다
//   if (!saved) { fields.Exchange(clip); }   // 되돌린다
class ClipFields {
public:
    // allocator는 클립 객체의 것이다(ObjectRegistry::ObjectAllocator). 배열이 객체로 옮겨 간다.
    explicit ClipFields(Allocator& allocator) noexcept;

    // 원본의 값을 복사한다. 본 트랙과 변환 커브는 비우고, 커브는 output의 이름 바꾸기를 더한다.
    // 오류: OutOfMemory. 실패하면 값은 정하지 않는다.
    Result<void> Copy(const AnimationClip& clip, const RetargetCurveOutput& output) noexcept;

    // clip의 값과 맞바꾼다. 할당하지 않는다.
    void Exchange(AnimationClip& clip) noexcept;

    ClipSourceData source;
    Array<Name> eventTracks;
    Array<ClipEvent> events;
    Array<ClipSyncMarker> syncMarkers;
    ClipInterpolation interpolation = ClipInterpolation::Linear;
    float rateScale = 1.0f;
    bool loop = false;
    RootMotionSettings rootMotion;
    AdditiveType additiveType = AdditiveType::None;
    AdditiveBasePose additiveBasePose = AdditiveBasePose::None;
    int32 additiveBasePoseFrame = 0;
    PlatformFrameRate targetFrameRate;
    Name retargetSource;
};

} // namespace rocks::clip_retarget
