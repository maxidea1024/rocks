#include <Audio/ChannelMap.h>

#include <Audio/Panner.h>

// 2D 채널 맵(Docs/Design/AudioSystem 3.50.4절)이다. 표는 UE 5.8 SignalProcessing/Private/
// ChannelMap.cpp의 AC-3 downmix 표를 그대로 옮겼다(행 = 출력 위치, 열 = 입력 위치 FL FR FC LFE SL
// SR BL BR).
namespace rocks::audio {

namespace {

constexpr float ChannelMapHalf = 0.707f;

struct ChannelMapTable {
    ChannelLayout layout;
    // [출력 칸 번호(레이아웃 순서)][입력 위치].
    float rows[MaxOutputChannels][SpeakerPositionCount];
};

constexpr ChannelMapTable ChannelMapTables[] = {
    {ChannelLayout::Mono, {{ChannelMapHalf, ChannelMapHalf, 1.0f, 0.0f, 0.5f, 0.5f, 0.5f, 0.5f}}},
    {ChannelLayout::Stereo,
     {{1.0f, 0.0f, ChannelMapHalf, 0.0f, ChannelMapHalf, 0.0f, ChannelMapHalf, 0.0f},
      {0.0f, 1.0f, ChannelMapHalf, 0.0f, 0.0f, ChannelMapHalf, 0.0f, ChannelMapHalf}}},
    {ChannelLayout::Quad,
     {{1.0f, 0.0f, ChannelMapHalf, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f},
      {0.0f, 1.0f, ChannelMapHalf, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f},
      {0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 1.0f, 0.0f},
      {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 1.0f}}},
    {ChannelLayout::Surround51,
     {{1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f},
      {0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f},
      {0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f},
      {0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f},
      {0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 1.0f, 0.0f},
      {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 1.0f}}},
    {ChannelLayout::Surround71,
     {{1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f},
      {0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f},
      {0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f},
      {0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f},
      {0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f},
      {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f},
      {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f},
      {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f}}},
};

const ChannelMapTable* ChannelMapTableFor(ChannelLayout layout) noexcept {
    for (const ChannelMapTable& table : ChannelMapTables) {
        if (table.layout == layout) {
            return &table;
        }
    }

    return nullptr;
}

} // namespace

Result<void> Make2DChannelMap(uint32 inputChannels, ChannelLayout output, bool centerOnly,
                              ChannelMapMatrix& out) noexcept {
    ChannelLayout input = ChannelLayout::Mono;
    const ChannelMapTable* table = ChannelMapTableFor(output);
    if (!ClipLayoutForChannels(inputChannels, input) || table == nullptr) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    out = ChannelMapMatrix{};
    const uint32 outputs = ChannelCount(output);
    if (inputChannels == 1) {
        // UE Create2DMonoInputChannelMap: center 전용은 center가 있는 출력에서만, 그 밖은 앞 두
        // 칸에 업믹스 이득과 나머지 칸에 표의 FL 열(모두 0)이다.
        if (output == ChannelLayout::Mono) {
            out.gains[0][0] = 1.0f;
            return Result<void>::Success();
        }

        const bool center = HasChannel(output, AudioChannel::FrontCenter);
        for (uint32 index = 0; index < outputs; ++index) {
            const AudioChannel position = ChannelAt(output, index);
            if (centerOnly && center) {
                out.gains[0][index] = position == AudioChannel::FrontCenter ? 1.0f : 0.0f;
            } else if (position == AudioChannel::FrontLeft ||
                       position == AudioChannel::FrontRight) {
                out.gains[0][index] = MonoUpmixLinearGain;
            } else {
                out.gains[0][index] =
                    table->rows[index][static_cast<uint32>(AudioChannel::FrontLeft)];
            }
        }

        return Result<void>::Success();
    }

    for (uint32 source = 0; source < inputChannels; ++source) {
        const uint32 column = static_cast<uint32>(ChannelAt(input, source));
        for (uint32 index = 0; index < outputs; ++index) {
            out.gains[source][index] = table->rows[index][column];
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::audio
