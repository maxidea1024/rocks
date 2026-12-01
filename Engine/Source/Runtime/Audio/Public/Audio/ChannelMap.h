#pragma once

#include <Audio/AudioFormat.h>
#include <Audio/AudioMixerTypes.h>
#include <Core/Result.h>

// 2D 채널 맵이다(Docs/Design/AudioSystem 3.50.4절 — UE SignalProcessing ChannelMap.cpp
// Create2DChannelMap, AC-3 downmix 표). clip 채널(배치는 채널 수로 — 3.50.2절)을 출력 레이아웃
// 칸으로 보내는 이득 행렬이다. 표의 열·행은 칸의 위치(AudioChannel)로 고른다.
//
// 사용 예:
//   ChannelMapMatrix map;
//   if (auto made = Make2DChannelMap(6, ChannelLayout::Stereo, false, map); !made) { ... }
//   const float centerToLeft = map.gains[2][0];   // 0.707
namespace rocks::audio {

// [입력 칸][출력 칸] 이득이다. 쓰지 않는 칸은 0이다.
struct ChannelMapMatrix {
    float gains[MaxClipChannels][MaxOutputChannels] = {};
};

// inputChannels 칸 clip을 output 레이아웃으로 보내는 2D 행렬을 만든다.
// - mono 입력: 출력이 Mono면 1, center가 있는 출력에서 centerOnly면 FC만 1, 그 밖은 FL·FR
//   MonoUpmixLinearGain(0.5 — UE Linear 업믹스)이다(Quad 출력은 center가 없어 centerOnly여도
//   FL·FR).
// - 그 밖의 입력: 출력 레이아웃의 AC-3 표(UE ToMono·ToStereo·ToQuad·To5Point1·To7Point1 — 7.1은
//   Microsoft 표)를 입력·출력 칸의 위치로 읽는다.
// 오류: inputChannels가 clip 채널 수(1·2·4·6·8)가 아님 Unsupported.
ROCKS_AUDIO_API Result<void> Make2DChannelMap(uint32 inputChannels, ChannelLayout output,
                                              bool centerOnly, ChannelMapMatrix& out) noexcept;

} // namespace rocks::audio
