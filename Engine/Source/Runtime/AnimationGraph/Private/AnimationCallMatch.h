#pragma once

#include <AnimationGraph/AnimationLayerResult.h>

namespace rocks {

class AnimationGraphProgram;
struct AnimationCallSettings;

// 부르는 노드가 주는 것이 불린 그래프의 프로그램과 맞는지다. ExtraInput, MissingParameter,
// ParameterType 가운데 먼저 만난 것을 준다.
//
// 노드에만 있는 입력 pose는 괜찮다. 결과에 이어지지 않은 입력은 프로그램에 없다.
AnimationLayerResult MatchAnimationCall(const AnimationGraphProgram& called,
                                        const AnimationCallSettings& call) noexcept;

} // namespace rocks
