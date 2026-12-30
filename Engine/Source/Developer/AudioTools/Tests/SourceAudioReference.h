#pragma once

#include <Base/Types.h>

// 원본 디코더 fixture의 기준값이다(Docs/Design/AudioSystem 3.26–3.29·3.36.5절). 디코더 시험과
// 임포터 시험이 같은 값을 단언한다 — 임포터 bulk(Float32 planar little-endian)가 디코더 결과 byte와
// 같으므로 "디코드 SHA 고정값" 완료 기준을 두 시험이 함께 묶는다. SHA는 x86-64 Windows(UCRT
// libm·SSE2) 값이다(ARM64·다른 OS 고정값은 그 기기 측정 뒤 — 3.26·3.29절).
namespace rocks::audio::sourcereference {

// FLAC fixture 길이다.
inline constexpr uint64 FlacStereo16Frames = 1000;
inline constexpr uint64 FlacMono24Frames = 600;

// Ogg Vorbis stereo(마지막 page granule)와 그 디코드 결과 SHA-256이다.
inline constexpr uint64 VorbisStereoFrames = 11025;
inline constexpr const char* VorbisStereoDigestX64 =
    "815361f7021c36e0455b2d7d78f243b107625b79e24770d4d3cf81dc1d5b9786";

// Ogg Opus stereo(pre-skip 제거 뒤)와 그 디코드 결과 SHA-256이다.
inline constexpr uint64 OpusStereoFrames = 12000;
inline constexpr const char* OpusStereoDigestX64 =
    "cdb2643c8f555ef1c24e4198ce87935f8ff4182bd6e86f7cca302512e4c69178";

// MP3 mono(LAME tag delay·padding 제거 뒤)와 그 디코드 결과 SHA-256이다.
inline constexpr uint64 Mp3MonoLameFrames = 11025;
inline constexpr const char* Mp3MonoLameDigestX64 =
    "737c8d4c6ee346359a3d401f8b9f6d7c062a68ac04bf0d1ae8cd7067f1b90b03";

} // namespace rocks::audio::sourcereference
