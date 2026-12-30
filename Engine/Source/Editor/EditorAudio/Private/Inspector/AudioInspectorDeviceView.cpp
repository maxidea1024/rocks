#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AudioInspectorDeviceView.h"

#include "AudioInspectorText.h"
#include "AudioInspectorValueTable.h"

#include <Audio/AudioOutputDevice.h>
#include <Audio/AudioRenderTiming.h>
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Move.h>
#include <EngineAudio/AudioEngineSubsystem.h>

namespace rocks::editor {

namespace {

using Row = AudioInspectorDeviceRow;

constexpr usize NameColumn = 0;
constexpr usize ValueColumn = 1;
constexpr usize MaxListedDevices = 32;
constexpr double RenderLoadQuantile = 0.999;
constexpr uint64 NanosecondsPerMicrosecond = 1000;
constexpr float MicrosecondsPerMillisecond = 1000.0f;
// 값에 줄을 함께 적는다. 행은 다시 쓰이므로 같은 값이면 글자도 같아야 한다.
constexpr int64 RowScale = 16;

static_assert(static_cast<int64>(Row::DeviceChanges) < RowScale);

constexpr AudioInspectorValueColumn DeviceColumns[] = {
    {.id = "Name",
     .text = Loc("AudioInspector.Device.Name", "Name"),
     .toolTip = Loc("AudioInspector.Device.NameToolTip", "What the value describes.")},
    {.id = "Value",
     .text = Loc("AudioInspector.Device.Value", "Value"),
     .toolTip = Loc("AudioInspector.Device.ValueToolTip", "The value now."),
     .weight = 2.0f},
};

constexpr TextLiteral NoDeviceText =
    Loc("AudioInspector.Device.None", "The sound engine has no output device.");
constexpr TextLiteral SilentDeviceText =
    Loc("AudioInspector.Device.Silent", "None (no sound is heard)");
constexpr TextLiteral OverflowText =
    Loc("AudioInspector.Device.LoadOverflow", "Over {Fraction, number, percent}");
// 정수 백분율을 서식이 받는 비율로 바꾸는 나눗수다.
constexpr double DevicePercentScale = 100.0;

TextLiteral RowText(Row row) noexcept {
    switch (row) {
    case Row::Device:
        return Loc("AudioInspector.Device.Device", "Output Device");
    case Row::Backend:
        return Loc("AudioInspector.Device.Backend", "Backend");
    case Row::SampleRate:
        return Loc("AudioInspector.Device.SampleRate", "Sample Rate");
    case Row::Channels:
        return Loc("AudioInspector.Device.Channels", "Channels");
    case Row::BlockFrames:
        return Loc("AudioInspector.Device.BlockFrames", "Block Frames");
    case Row::Buffers:
        return Loc("AudioInspector.Device.Buffers", "Buffers");
    case Row::Voices:
        return Loc("AudioInspector.Device.Voices", "Voices");
    case Row::VoiceLimit:
        return Loc("AudioInspector.Device.VoiceLimit", "Voice Limit");
    case Row::Streams:
        return Loc("AudioInspector.Device.Streams", "Streams");
    case Row::AverageRenderTime:
        return Loc("AudioInspector.Device.AverageRenderTime", "Average Render Time");
    case Row::LongestRenderTime:
        return Loc("AudioInspector.Device.LongestRenderTime", "Longest Render Time");
    case Row::RenderLoad:
        return Loc("AudioInspector.Device.RenderLoad", "Render Load (99.9% of Blocks)");
    case Row::Underruns:
        return Loc("AudioInspector.Device.Underruns", "Underruns");
    case Row::DeviceChanges:
        break;
    }

    return Loc("AudioInspector.Device.DeviceChanges", "Device Changes");
}

Text ValueText(usize, int64 stamp) noexcept {
    const int64 value = stamp / RowScale;
    switch (static_cast<Row>(stamp % RowScale)) {
    case Row::SampleRate:
        return AudioInspectorHertzText(value);
    case Row::AverageRenderTime:
    case Row::LongestRenderTime:
        return Loc("AudioInspector.Value.Milliseconds", "{Value} ms")
            .Format({{"Value", static_cast<float>(value) / MicrosecondsPerMillisecond}});
    case Row::RenderLoad:
        return value >= static_cast<int64>(audio::TimingOverflowPercent)
                   ? OverflowText.Format(
                         {{"Fraction", (audio::TimingOverflowPercent - 1) / DevicePercentScale}})
                   : Loc("AudioInspector.Value.Percent", "{Fraction, number, percent}")
                         .Format({{"Fraction", static_cast<double>(value) / DevicePercentScale}});
    default:
        return Text::Integer(value);
    }
}

} // namespace

AudioInspectorDeviceView::AudioInspectorDeviceView(Allocator& allocator,
                                                   const AudioInspectorViewArgs& args) noexcept
    : allocator_(allocator), args_(args), namedDevice_(allocator), name_(allocator) {
}

AudioInspectorDeviceView::~AudioInspectorDeviceView() noexcept = default;

Result<void> AudioInspectorDeviceView::Initialize() noexcept {
    if (table_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto table = SharedPtr<AudioInspectorValueTable>::TryMake(allocator_, allocator_, args_);
    if (!table) {
        return Result<void>::Failure(table.Error());
    }

    auto ready =
        table.Value()->Initialize({.name = "Device",
                                   .columns = DeviceColumns,
                                   .format = Delegate<Text(usize, int64)>::CreateStatic(&ValueText),
                                   .emptyText = NoDeviceText,
                                   .sortable = false});
    if (ready) {
        table_ = Move(table.Value());
    }

    return ready;
}

void AudioInspectorDeviceView::FindName(AudioEngineSubsystem& audio,
                                        const audio::AudioDeviceId& device,
                                        uint32 deviceChanges) noexcept {
    const StringView id(device.text);
    if (named_ && namedChanges_ == deviceChanges && namedDevice_.View() == id) {
        return;
    }

    name_.Clear();
    Array<audio::AudioDeviceInfo> devices(allocator_);
    if (!devices.TryResize(MaxListedDevices) || !namedDevice_.TryAssign(id)) {
        return;
    }

    auto listed = audio.EnumerateOutputDevices(devices.View());
    // 장치를 바꾸는 중이면 다음에 다시 찾는다. 그 밖의 오류는 이름 없이 둔다.
    named_ = listed || listed.Error() != ErrorCode::Busy;
    namedChanges_ = deviceChanges;
    if (!listed) {
        return;
    }

    for (usize index = 0; index < devices.Size() && index < listed.Value(); ++index) {
        const audio::AudioDeviceInfo& found = devices[index];
        if (device.IsDefault() ? found.isDefault : StringView(found.id.text) == id) {
            (void)name_.TryAssign(StringView(found.name));
            return;
        }
    }
}

void AudioInspectorDeviceView::Refresh(AudioEngineSubsystem& audio) noexcept {
    audio::AudioOutputDevice* device = audio.Device();
    if (device == nullptr) {
        Clear();
        return;
    }

    const audio::AudioOutputDeviceInfo& info = device->Info();
    if (!info.usingNull) {
        FindName(audio, info.device, info.swaps);
    }

    const audio::AudioTimingHistogram render = device->RenderTimingSnapshot().render;
    const AudioControlStats stats = audio.ControlStats();
    Show({.name = name_.View(),
          .backend = StringView(info.backendName != nullptr ? info.backendName : ""),
          .silent = info.usingNull,
          .sampleRate = info.format.sampleRate,
          .channels = info.format.deviceChannels != 0 ? info.format.deviceChannels
                                                      : audio::ChannelCount(info.format.layout),
          .blockFrames = device->Mixer().Config().blockFrames,
          .buffers = info.bufferCount,
          .voices = stats.activeVoices,
          .voiceLimit = stats.effectiveVoiceLimit,
          .streams = stats.activeStreams,
          .averageRenderNanoseconds =
              render.samples != 0 ? render.totalNanoseconds / render.samples : 0,
          .longestRenderNanoseconds = render.maxNanoseconds,
          .renderLoadPercent = audio::PercentileOfPeriod(render, RenderLoadQuantile),
          .underruns = device->RingCountersSnapshot().underrunCallbacks,
          .deviceChanges = info.swaps});
}

void AudioInspectorDeviceView::AddText(Row row, StringView text) noexcept {
    if (AudioInspectorValueRow* added = table_->Add(static_cast<uint64>(row))) {
        added->SetLabel(NameColumn, RowText(row));
        added->SetText(ValueColumn, text);
    }
}

void AudioInspectorDeviceView::AddValue(Row row, uint64 value) noexcept {
    if (AudioInspectorValueRow* added = table_->Add(static_cast<uint64>(row))) {
        added->SetLabel(NameColumn, RowText(row));
        added->SetValue(ValueColumn,
                        static_cast<int64>(value) * RowScale + static_cast<int64>(row));
    }
}

void AudioInspectorDeviceView::Show(const AudioInspectorDeviceValues& values) noexcept {
    table_->Begin();
    if (!values.silent) {
        AddText(Row::Device, values.name);
    } else if (AudioInspectorValueRow* row = table_->Add(static_cast<uint64>(Row::Device))) {
        row->SetLabel(NameColumn, RowText(Row::Device));
        row->SetLabel(ValueColumn, SilentDeviceText);
    }

    AddText(Row::Backend, values.backend);
    AddValue(Row::SampleRate, values.sampleRate);
    AddValue(Row::Channels, values.channels);
    AddValue(Row::BlockFrames, values.blockFrames);
    AddValue(Row::Buffers, values.buffers);
    AddValue(Row::Voices, values.voices);
    AddValue(Row::VoiceLimit, values.voiceLimit);
    AddValue(Row::Streams, values.streams);
    AddValue(Row::AverageRenderTime, values.averageRenderNanoseconds / NanosecondsPerMicrosecond);
    AddValue(Row::LongestRenderTime, values.longestRenderNanoseconds / NanosecondsPerMicrosecond);
    AddValue(Row::RenderLoad, values.renderLoadPercent);
    AddValue(Row::Underruns, values.underruns);
    AddValue(Row::DeviceChanges, values.deviceChanges);
    table_->End();
}

void AudioInspectorDeviceView::Clear() noexcept {
    // 다른 엔진은 장치 id가 같아도 이름을 다시 찾는다.
    named_ = false;
    name_.Clear();
    table_->Clear();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
