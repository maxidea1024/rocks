#pragma once

#include <AnimationRuntime/AdditiveClipInput.h>
#include <AnimationRuntime/ClipPoseContext.h>
#include <Core/Math/Transform.h>

// additive 기준 pose 도우미다(Docs/Design/AnimationRuntime 7.6.2절). pose 평가와 root motion이 함께
// 쓴다.
namespace rocks {

class ClipBinding;
struct ClipPlayback;

namespace animation_runtime_detail {

// 기준 클립을 읽을 시간이다. Scaled는 대상 시간 비율, Frame·LocalFrame은 basePoseFrame / 키 수
// 비율이다(UE GetAdditiveBasePose·GetSequencePose). RefPose·None은 0이다. input은 유효해야 한다.
double AdditiveBaseSeconds(const AdditiveClipInput& input, const ClipPlayback& target,
                           double targetSeconds) noexcept;

// additive 클립의 시간 seconds root 표본(차이값)이다(7.6.4절): 대상 root 트랙 − 기준 root(RefPose는
// 스켈레톤 기준 root, 나머지는 기준 클립 root 트랙의 기준 시간 값 — 트랙이 없으면 그 연결의
// 스켈레톤 기준 root). 리타깃·root 고정 없음(UE ExtractRootTrackTransform). input은 유효해야 한다.
Transform3f AdditiveRootSample(const ClipBinding& binding, const ClipPlayback& playback,
                               double seconds, const ClipPoseContext& context,
                               const AdditiveClipInput& input) noexcept;

} // namespace animation_runtime_detail

} // namespace rocks
