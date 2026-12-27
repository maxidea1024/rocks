#pragma once

#include <Core/CancelToken.h>
#include <Core/Containers/Span.h>
#include <PoseRetarget/RetargetGameValue.h>

namespace rocks {

class ClipBinding;
class ClipRetargetRig;
struct ClipPlayback;

// RetargetClip이 옮길 클립 하나다(Docs/Design/PoseRetarget 6.2절). 가리키는 것은 부르는 동안 살아
// 있어야 한다.
struct ClipRetargetInput {
    const ClipRetargetRig* rig = nullptr;
    // 원본 클립을 그 클립의 frame rate로 만든 재생 데이터다(BuildClipPlayback). 새 클립의 키는
    // 이것의 표본과 하나씩 짝이다.
    const ClipPlayback* playback = nullptr;
    // playback을 rig의 원본 메시에 묶은 것이다(BuildClipBinding).
    const ClipBinding* binding = nullptr;
    // 모든 프레임에 줄 게임 값이다(PoseRetarget::gameValues).
    Span<const RetargetGameValue> gameValues{};
    // 참이면 기준 pose에서 움직이지 않은 본의 트랙을 만들지 않는다.
    bool keepsOnlyMovedBones = true;
    CancelToken cancel{};
};

} // namespace rocks
