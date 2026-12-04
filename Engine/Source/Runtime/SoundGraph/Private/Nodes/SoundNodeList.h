#pragma once

#include <Core/Move.h>
#include <SoundGraph/SoundGraphTypes.h>

// 이 빌드의 노드 종류 목록이다(Docs/Design/AudioSystem 3.57.A — 단계별로 늘어난다). 등록 표는
// SoundGraphTypes.cpp가 만든다.
namespace rocks::soundgraph::nodes {

extern const SoundNodeType ConstantFloatNode;
extern const SoundNodeType ConstantIntNode;
extern const SoundNodeType ConstantBoolNode;
extern const SoundNodeType AddAudioNode;
extern const SoundNodeType MultiplyAudioNode;
extern const SoundNodeType GainNode;
extern const SoundNodeType AddFloatNode;
extern const SoundNodeType MultiplyFloatNode;
extern const SoundNodeType MixerNode;
extern const SoundNodeType DecibelsToLinearNode;
extern const SoundNodeType LinearToDecibelsNode;
extern const SoundNodeType SemitoneToRatioNode;
extern const SoundNodeType RatioToSemitoneNode;
extern const SoundNodeType MidiToFrequencyNode;
extern const SoundNodeType FrequencyToMidiNode;
extern const SoundNodeType BpmToSecondsNode;
extern const SoundNodeType ConvertNode;
extern const SoundNodeType ClipPlayerNode;

} // namespace rocks::soundgraph::nodes
