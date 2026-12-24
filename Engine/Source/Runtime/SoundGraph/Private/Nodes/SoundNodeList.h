#pragma once

#include <Core/Move.h>
#include <SoundGraph/SoundGraphCarry.h>
#include <SoundGraph/SoundGraphTypes.h>

// 이 빌드의 노드 종류 목록이다(Docs/Design/AudioSystem 3.57.A — 단계별로 늘어난다). 등록 표는
// SoundGraphTypes.cpp가 만든다.
namespace rocks::soundgraph::nodes {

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
extern const SoundNodeType ClipInfoNode;
// f5a trigger·값 노드(3.57.24절).
extern const SoundNodeType TriggerAccumulateNode;
extern const SoundNodeType TriggerAnyNode;
extern const SoundNodeType TriggerChanceNode;
extern const SoundNodeType TriggerCompareNode;
extern const SoundNodeType TriggerControlNode;
extern const SoundNodeType TriggerCounterNode;
extern const SoundNodeType TriggerDelayNode;
extern const SoundNodeType TriggerOnThresholdNode;
extern const SoundNodeType TriggerOnValueChangeNode;
extern const SoundNodeType TriggerOnceNode;
extern const SoundNodeType TriggerPipeNode;
extern const SoundNodeType TriggerRepeatNode;
extern const SoundNodeType TriggerRouteNode;
extern const SoundNodeType TriggerSelectNode;
extern const SoundNodeType TriggerSequenceNode;
extern const SoundNodeType TriggerToggleNode;
extern const SoundNodeType TriggerOnNanNode;
extern const SoundNodeType ValueNode;
extern const SoundNodeType RandomNode;
extern const SoundNodeType InterpToNode;
extern const SoundNodeType SampleAndHoldNode;
// f5b 수학·혼합 노드(3.57.24절).
extern const SoundNodeType MathNode;
extern const SoundNodeType AbsNode;
extern const SoundNodeType MinNode;
extern const SoundNodeType MaxNode;
extern const SoundNodeType ClampNode;
extern const SoundNodeType MapRangeNode;
extern const SoundNodeType CrossfadeNode;
extern const SoundNodeType SwitchAndRampNode;
extern const SoundNodeType StereoPannerNode;
// f5c envelope·Delay(3.57.24절).
extern const SoundNodeType AdEnvelopeNode;
extern const SoundNodeType AdsrEnvelopeNode;
extern const SoundNodeType DelayNode;
// f5c2 지연 변수(3.57.28절).
extern const SoundNodeType VariableStoreNode;
extern const SoundNodeType VariableDelayedNode;
// f5d1 배열(3.57.29절).
extern const SoundNodeType ArrayNumNode;
extern const SoundNodeType ArrayLastIndexNode;
extern const SoundNodeType ArrayGetNode;
extern const SoundNodeType ArraySetNode;
extern const SoundNodeType ArrayConcatenateNode;
extern const SoundNodeType ArraySubsetNode;
extern const SoundNodeType ArrayRandomGetNode;
extern const SoundNodeType ArrayShuffleNode;
// f6a1 오실레이터·LFO(3.57.36절).
extern const SoundNodeType OscillatorNode;
extern const SoundNodeType LfoNode;
// f6a2 잡음·Envelope Follower(3.57.37절).
extern const SoundNodeType NoiseNode;
extern const SoundNodeType LfNoiseNode;
extern const SoundNodeType PerlinNoiseNode;
extern const SoundNodeType EnvelopeFollowerNode;
// f6a3 Super Oscillator·Additive Synth(3.57.38절).
extern const SoundNodeType SuperOscillatorNode;
extern const SoundNodeType AdditiveSynthNode;
// f6b1 필터(3.57.39절).
extern const SoundNodeType OnePoleLowPassNode;
extern const SoundNodeType OnePoleHighPassNode;
extern const SoundNodeType BiquadFilterNode;
extern const SoundNodeType StateVariableFilterNode;
extern const SoundNodeType LadderFilterNode;
extern const SoundNodeType QToBandwidthNode;
// f6b2 Dynamic Filter·Band Splitter(3.57.39절).
extern const SoundNodeType DynamicFilterNode;
extern const SoundNodeType BandSplitterNode;
// f6c1 지연·변조 효과(3.57.40절).
extern const SoundNodeType StereoDelayNode;
extern const SoundNodeType FlangerNode;
extern const SoundNodeType BitcrusherNode;
extern const SoundNodeType RingModNode;
extern const SoundNodeType WaveShaperNode;
// f6c2 Grain Delay(3.57.40절).
extern const SoundNodeType GrainDelayNode;
// f6d dynamics(3.57.41절).
extern const SoundNodeType CompressorNode;
extern const SoundNodeType LimiterNode;
// f6e1 Diffuser·Delay Pitch Shift·Subharmonizer(3.57.42절).
extern const SoundNodeType DiffuserNode;
extern const SoundNodeType DelayPitchShiftNode;
extern const SoundNodeType SubharmonizerNode;
// f6e2 Plate Reverb(3.57.42절).
extern const SoundNodeType PlateReverbNode;
// f6f 공간·음악(3.57.43절).
extern const SoundNodeType ItdPannerNode;
extern const SoundNodeType MidSideEncodeNode;
extern const SoundNodeType MidSideDecodeNode;
extern const SoundNodeType LinearToLogFrequencyNode;
extern const SoundNodeType MidiNoteQuantizerNode;
extern const SoundNodeType ScaleToNoteArrayNode;
// f7a2 Debug Log(3.57.44절).
extern const SoundNodeType DebugLogNode;
// f7b Send·Receive(3.57.44절).
extern const SoundNodeType SendNode;
extern const SoundNodeType ReceiveNode;
// f7c 모듈레이션(3.57.44절).
extern const SoundNodeType ModulatorValueNode;
extern const SoundNodeType MixModulatorsNode;
// f7d 신호 버스(3.57.44절).
extern const SoundNodeType SignalBusReadNode;
extern const SoundNodeType SignalBusWriteNode;
extern const SoundNodeType BeatClockNode;
extern const SoundNodeType WaveWriterNode;
// f10e WaveTable(3.57.47절).
extern const SoundNodeType WaveTableEvaluateNode;
extern const SoundNodeType WaveTableBankEvaluateNode;
extern const SoundNodeType WaveTableGetNode;
extern const SoundNodeType WaveTableEnvelopeNode;
extern const SoundNodeType WaveTableOscillatorNode;
extern const SoundNodeType WaveTablePlayerNode;

} // namespace rocks::soundgraph::nodes
