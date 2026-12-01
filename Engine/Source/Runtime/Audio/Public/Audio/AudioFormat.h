#pragma once

#include <Base/Types.h>

// 믹서가 다루는 채널 레이아웃·채널 순서·샘플률 한계다(Docs/Design/AudioSystem 3.3절,
// 3.20.1절).
//
// 내부 채널 순서는 FL, FR, FC, LFE, SL, SR, BL, BR이고 레이아웃의 i번째 칸이 어느 위치인지는
// 표로 정한다(3.50.2절): Mono {FC}, Stereo {FL FR}, Quad {FL FR SL SR}, 5.1 {FL FR FC LFE SL SR},
// 7.1 {FL FR FC LFE SL SR BL BR}. 칸 번호 → 위치는 늘 ChannelAt으로 얻는다(Quad는 "앞 N개"가
// 아니다). 장치 칸 순서로 바꾸는 일은 출력 링이 장치 위치표로 한다(3.50.3절).
//
// 사용 예:
//   for (uint32 index = 0; index < ChannelCount(layout); ++index) {
//       if (ChannelAt(layout, index) == AudioChannel::LowFrequency) { ... }
//   }
namespace rocks::audio {

enum class ChannelLayout : uint8 {
    Mono,
    Stereo,
    Quad,
    Surround51,
    Surround71
};

enum class AudioChannel : uint8 {
    FrontLeft,
    FrontRight,
    FrontCenter,
    LowFrequency,
    SideLeft,
    SideRight,
    BackLeft,
    BackRight,
    // 위치가 없다(장치 위치표의 알 수 없는 칸 — 높이 채널 등).
    None
};

// 위치가 있는 채널 수(FL..BR)다.
inline constexpr uint32 SpeakerPositionCount = 8;

// 믹서 출력 채널 수의 상한(7.1)이다. planar 버퍼·필터 상태의 고정 배열 크기다.
inline constexpr uint32 MaxOutputChannels = 8;

// 기본 믹서 샘플률과 허용 범위(Hz)다. 계획 §18의 기본 48 kHz다.
inline constexpr uint32 DefaultMixSampleRate = 48000;
inline constexpr uint32 MinMixSampleRate = 8000;
inline constexpr uint32 MaxMixSampleRate = 192000;

// 한 번에 처리하는 frame 수의 상한이다. 장치 콜백 크기 상한이자 DSP 처리 단위 상한이다.
inline constexpr uint32 MaxBlockFrames = 4096;

// 장치 위치표가 위치를 보는 장치 칸 수의 상한이다(그 뒤 칸은 0 — 3.50.3절).
inline constexpr uint32 MaxDeviceChannels = 16;

// 레이아웃의 채널 수다(1·2·4·6·8).
constexpr uint32 ChannelCount(ChannelLayout layout) noexcept {
    switch (layout) {
    case ChannelLayout::Mono:
        return 1;
    case ChannelLayout::Stereo:
        return 2;
    case ChannelLayout::Quad:
        return 4;
    case ChannelLayout::Surround51:
        return 6;
    case ChannelLayout::Surround71:
        return 8;
    }

    return 0;
}

// 레이아웃의 index번째 칸의 위치다. index가 ChannelCount(layout) 이상이면 None이다.
constexpr AudioChannel ChannelAt(ChannelLayout layout, uint32 index) noexcept {
    if (index >= ChannelCount(layout)) {
        return AudioChannel::None;
    }

    if (layout == ChannelLayout::Mono) {
        return AudioChannel::FrontCenter;
    }

    if (layout == ChannelLayout::Quad && index >= 2) {
        return index == 2 ? AudioChannel::SideLeft : AudioChannel::SideRight;
    }

    return static_cast<AudioChannel>(index);
}

// 레이아웃에서 channel 위치의 칸 번호다. 없으면 ChannelCount(layout)이다.
constexpr uint32 ChannelIndexOf(ChannelLayout layout, AudioChannel channel) noexcept {
    const uint32 count = ChannelCount(layout);
    for (uint32 index = 0; index < count; ++index) {
        if (ChannelAt(layout, index) == channel) {
            return index;
        }
    }

    return count;
}

// 레이아웃에 channel 위치가 있는지다.
constexpr bool HasChannel(ChannelLayout layout, AudioChannel channel) noexcept {
    return ChannelIndexOf(layout, channel) < ChannelCount(layout);
}

// clip 채널 수의 배치다(1 Mono, 2 Stereo, 4 Quad, 6 5.1, 8 7.1 — UE 임포트와 같다, 3.50.2절). 그
// 밖의 수면 false다.
constexpr bool ClipLayoutForChannels(uint32 channels, ChannelLayout& layout) noexcept {
    switch (channels) {
    case 1:
        layout = ChannelLayout::Mono;
        return true;
    case 2:
        layout = ChannelLayout::Stereo;
        return true;
    case 4:
        layout = ChannelLayout::Quad;
        return true;
    case 6:
        layout = ChannelLayout::Surround51;
        return true;
    case 8:
        layout = ChannelLayout::Surround71;
        return true;
    default:
        return false;
    }
}

// clip 채널 수로 쓸 수 있는지다(1·2·4·6·8).
constexpr bool IsSupportedClipChannelCount(uint32 channels) noexcept {
    ChannelLayout layout = ChannelLayout::Mono;
    return ClipLayoutForChannels(channels, layout);
}

// 샘플률이 믹서 허용 범위 안인지 본다.
constexpr bool IsValidMixSampleRate(uint32 sampleRate) noexcept {
    return sampleRate >= MinMixSampleRate && sampleRate <= MaxMixSampleRate;
}

} // namespace rocks::audio
