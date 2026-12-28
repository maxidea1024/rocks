#pragma once

#include "AnimationClipProblem.h"

#include <Animation/AnimationClip.h>
#include <Core/Result.h>
#include <Core/Time/FrameRate.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace rocks::editor {

// 클립을 쓰는 편집기(블렌드, 컴포지션)가 클립에서 읽는 값이다.
struct AnimationClipFacts {
    // AnimationClipLength(초)다.
    double length = 0.0;
    float rateScale = 1.0f;
    AdditiveType additiveType = AdditiveType::None;
    FrameRate frameRate{};
    ObjectHandle skeleton{};
    // 가산 기준 클립이다(AnimationClipBaseClip). 없으면 null이다.
    ObjectHandle baseClip{};
};

// packages의 열린 clip을 out에 읽는다. 오류: 클립이 아니거나 풀리지 않음(ReadObject의 오류).
// 실패하면 out은 그대로다.
Result<void> ReadAnimationClipFacts(EditorPackageSet& packages, ObjectHandle clip,
                                    AnimationClipFacts& out) noexcept;

// 스켈레톤이 skeleton인 에셋에 facts의 클립을 놓을 수 없는 까닭이다.
//
// 사용 예:
//   AnimationClipFacts facts;
//   const auto problem = ReadAnimationClipFacts(packages, clip, facts)
//                            ? FindAnimationClipProblem(packages, facts, skeleton)
//                            : AnimationClipProblem::NotClip;
AnimationClipProblem FindAnimationClipProblem(EditorPackageSet& packages,
                                              const AnimationClipFacts& facts,
                                              ObjectHandle skeleton) noexcept;

} // namespace rocks::editor
