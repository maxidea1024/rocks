#pragma once

#include <Audio/OscillatorShapes.h>
#include <SoundGraph/SoundGraphTypes.h>

// 오실레이터 모양은 소리 효과와 함께 쓰려고 Audio 모듈에
// 둔다(Docs/Design/AudioSystem 3.57.36·3.72.4 절). 노드가 짧은 이름으로 쓰게 들여온다.
namespace rocks::soundgraph::nodes {

using audio::OscFastSin3;
using audio::OscFastTanh;
using audio::OscFastTanhLimit;
using audio::OscFullTurnDegrees;
using audio::OscGenerator;
using audio::OscGlideEase;
using audio::OscGlideLogScale;
using audio::OscGlideMinEase;
using audio::OscPhaseFromDegrees;
using audio::OscPi;
using audio::OscPolySmoothSaw;
using audio::OscSaw;
using audio::OscSawTanhScale;
using audio::OscSawTanhSlope;
using audio::OscShape;
using audio::OscSine;
using audio::OscSineTable;
using audio::OscSineTableSize;
using audio::OscSquare;
using audio::OscTriangle;
using audio::OscTwoPi;
using audio::OscValue;
using audio::OscWrap;

} // namespace rocks::soundgraph::nodes
