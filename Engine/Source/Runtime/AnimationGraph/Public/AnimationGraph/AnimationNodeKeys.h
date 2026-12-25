#pragma once

#include <Core/Text/StringView.h>

// 컴파일러와 실행기가 이름으로 알아보는 엔진 노드의 키다(Docs/Design/AnimationGraph 13.5절).
namespace rocks {

inline constexpr StringView AnimationOutputNodeKey = "Animation.Output";
inline constexpr StringView AnimationReferencePoseNodeKey = "Animation.ReferencePose";
inline constexpr StringView AnimationAdditiveIdentityNodeKey = "Animation.AdditiveIdentity";
inline constexpr StringView AnimationClipNodeKey = "Animation.Clip";
inline constexpr StringView AnimationBlendNodeKey = "Animation.Blend";
inline constexpr StringView AnimationTwoWayBlendNodeKey = "Animation.TwoWayBlend";
inline constexpr StringView AnimationApplyAdditiveNodeKey = "Animation.ApplyAdditive";
inline constexpr StringView AnimationSavePoseNodeKey = "Animation.SavePose";
inline constexpr StringView AnimationUsePoseNodeKey = "Animation.UsePose";

} // namespace rocks
