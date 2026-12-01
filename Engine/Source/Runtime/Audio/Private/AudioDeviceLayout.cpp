#include <Audio/AudioOutput.h>

// 장치 채널 위치로 레이아웃 고르기·장치 칸 대응(Docs/Design/AudioSystem 3.50.3절)이다.
namespace rocks::audio {

namespace {

// 칸 수로 고르는 대체 규칙의 경계다.
constexpr uint32 DeviceLayoutStereoChannels = 2;
constexpr uint32 DeviceLayoutQuadChannels = 4;
constexpr uint32 DeviceLayout51Channels = 6;
constexpr uint32 DeviceLayout71Channels = 8;

uint32 DevicePositionMask(uint32 deviceChannels, Span<const AudioChannel> positions) noexcept {
    uint32 mask = 0;
    const usize known = deviceChannels < positions.Size() ? deviceChannels : positions.Size();
    for (usize index = 0; index < known && index < MaxDeviceChannels; ++index) {
        const AudioChannel position = positions[index];
        if (position != AudioChannel::None) {
            mask |= 1u << static_cast<uint32>(position);
        }
    }

    return mask;
}

bool HasPosition(uint32 mask, AudioChannel position) noexcept {
    return (mask >> static_cast<uint32>(position)) & 1u;
}

ChannelLayout LayoutForDeviceCount(uint32 deviceChannels) noexcept {
    if (deviceChannels >= DeviceLayout71Channels) {
        return ChannelLayout::Surround71;
    }

    if (deviceChannels >= DeviceLayout51Channels) {
        return ChannelLayout::Surround51;
    }

    if (deviceChannels >= DeviceLayoutQuadChannels) {
        return ChannelLayout::Quad;
    }

    return deviceChannels >= DeviceLayoutStereoChannels ? ChannelLayout::Stereo
                                                        : ChannelLayout::Mono;
}

} // namespace

ChannelLayout ChooseDeviceLayout(uint32 deviceChannels,
                                 Span<const AudioChannel> positions) noexcept {
    const uint32 mask = DevicePositionMask(deviceChannels, positions);
    if (mask == 0) {
        return LayoutForDeviceCount(deviceChannels);
    }

    const bool front =
        HasPosition(mask, AudioChannel::FrontLeft) && HasPosition(mask, AudioChannel::FrontRight);
    if (!front) {
        return deviceChannels == 1 ? ChannelLayout::Mono : LayoutForDeviceCount(deviceChannels);
    }

    const bool sides =
        HasPosition(mask, AudioChannel::SideLeft) && HasPosition(mask, AudioChannel::SideRight);
    const bool backs =
        HasPosition(mask, AudioChannel::BackLeft) && HasPosition(mask, AudioChannel::BackRight);
    const bool centerLfe = HasPosition(mask, AudioChannel::FrontCenter) &&
                           HasPosition(mask, AudioChannel::LowFrequency);
    if (centerLfe && sides && backs) {
        return ChannelLayout::Surround71;
    }

    if (centerLfe && (sides || backs)) {
        return ChannelLayout::Surround51;
    }

    return sides || backs ? ChannelLayout::Quad : ChannelLayout::Stereo;
}

uint32 MapDeviceChannels(ChannelLayout layout, uint32 deviceChannels,
                         Span<const AudioChannel> positions, Span<uint8> out) noexcept {
    const uint32 layoutChannels = ChannelCount(layout);
    const usize mapped = deviceChannels < out.Size() ? deviceChannels : out.Size();
    for (usize index = 0; index < mapped; ++index) {
        out[index] = SilentDeviceChannel;
    }

    uint32 claimed = 0;
    const uint32 mask = DevicePositionMask(deviceChannels, positions);
    if (mask == 0) {
        // 위치를 모르는 장치는 칸 번호 그대로다.
        for (usize index = 0; index < mapped && index < layoutChannels; ++index) {
            out[index] = static_cast<uint8>(index);
            claimed |= 1u << index;
        }

        return ((1u << layoutChannels) - 1u) & ~claimed;
    }

    const auto positionAt = [&](usize index) noexcept {
        return index < positions.Size() ? positions[index] : AudioChannel::None;
    };
    for (usize index = 0; index < mapped; ++index) {
        const uint32 slot = ChannelIndexOf(layout, positionAt(index));
        if (positionAt(index) != AudioChannel::None && slot < layoutChannels &&
            ((claimed >> slot) & 1u) == 0) {
            out[index] = static_cast<uint8>(slot);
            claimed |= 1u << slot;
        }
    }

    // 레이아웃 SL·SR → 장치 BL·BR(장치에 SL·SR이 없을 때 — Windows 5.1 back 마스크).
    const AudioChannel sidePairs[2][2] = {{AudioChannel::SideLeft, AudioChannel::BackLeft},
                                          {AudioChannel::SideRight, AudioChannel::BackRight}};
    for (const auto& pair : sidePairs) {
        const uint32 slot = ChannelIndexOf(layout, pair[0]);
        if (slot >= layoutChannels || ((claimed >> slot) & 1u) != 0) {
            continue;
        }

        for (usize index = 0; index < mapped; ++index) {
            if (positionAt(index) == pair[1] && out[index] == SilentDeviceChannel) {
                out[index] = static_cast<uint8>(slot);
                claimed |= 1u << slot;
                break;
            }
        }
    }

    return ((1u << layoutChannels) - 1u) & ~claimed;
}

} // namespace rocks::audio
