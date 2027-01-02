#pragma once

#include <Audio/SampleDelayLine.h>

// 지연선은 소리 효과와 함께 쓰려고 Audio 모듈에 둔다(Docs/Design/AudioSystem 3.57.40·3.72.4절).
// 노드가 짧은 이름으로 쓰게 들여온다.
namespace rocks::soundgraph::nodes {

using audio::AdvanceDelayLine;
using audio::ClampDelayLineFrames;
using audio::ClearDelayLine;
using audio::DelayLine;
using audio::DelayLineCapacity;
using audio::DelayLineMaxSeconds;
using audio::DelayLineResetFadeFrames;
using audio::InitDelayLine;
using audio::MaxDelayLineSeconds;
using audio::MinDelayLineSeconds;
using audio::ProcessDelayLine;
using audio::ReadDelayLine;
using audio::ResetDelayLineWithFade;
using audio::SetDelayLineFrames;
using audio::SetDelayLineSeconds;
using audio::WriteDelayLine;

} // namespace rocks::soundgraph::nodes
