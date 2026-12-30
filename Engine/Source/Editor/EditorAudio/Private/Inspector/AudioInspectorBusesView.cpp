#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AudioInspectorBusesView.h"

#include "AudioInspectorNames.h"
#include "AudioInspectorPreferences.h"
#include "AudioInspectorText.h"
#include "AudioInspectorValueTable.h"

#include <AudioAssets/AudioObjectKey.h>
#include <Core/Move.h>
#include <EngineAudio/AudioControlStats.h>

namespace rocks::editor {

namespace {

using Column = AudioInspectorBusColumn;

// Master의 키는 0이라 줄의 키로 쓸 수 없다. 예약한 키 가운데 버스가 쓰지 않는 값이다.
constexpr uint64 MasterRowKey = ReservedAudioObjectKeyBase;

// AudioInspectorBusColumn 차례다.
constexpr AudioInspectorValueColumn BusColumns[] = {
    {.id = "Name",
     .text = Loc("AudioInspector.Buses.Name", "Name"),
     .toolTip = Loc("AudioInspector.Buses.NameToolTip", "The name of the bus."),
     .weight = 2.0f},
    {.id = "Type",
     .text = Loc("AudioInspector.Buses.Type", "Type"),
     .toolTip = Loc("AudioInspector.Buses.TypeToolTip",
                    "A mix bus plays through its parent. A signal bus only carries sound to the "
                    "sounds and nodes that read it.")},
    {.id = "Peak",
     .text = Loc("AudioInspector.Buses.Peak", "Peak"),
     .toolTip =
         Loc("AudioInspector.Buses.PeakToolTip", "The largest sample since the last update.")},
    {.id = "Rms",
     .text = Loc("AudioInspector.Buses.Rms", "RMS"),
     .toolTip = Loc("AudioInspector.Buses.RmsToolTip", "The average level since the last update.")},
    {.id = "Effects",
     .text = Loc("AudioInspector.Buses.Effects", "Effects"),
     .toolTip = Loc("AudioInspector.Buses.EffectsToolTip", "How many effects run on the mix bus.")},
    {.id = "Channels",
     .text = Loc("AudioInspector.Buses.Channels", "Channels"),
     .toolTip =
         Loc("AudioInspector.Buses.ChannelsToolTip", "How many channels the signal bus carries.")},
    {.id = "Readers",
     .text = Loc("AudioInspector.Buses.Readers", "Readers"),
     .toolTip = Loc("AudioInspector.Buses.ReadersToolTip",
                    "How many sounds, envelope followers, graph nodes and analyzers read the "
                    "signal bus.")},
};

constexpr TextLiteral NoBusesText = Loc("AudioInspector.Buses.None", "No buses are running.");
constexpr TextLiteral SearchHintText = Loc("AudioInspector.Buses.SearchHint", "Search Buses");
constexpr TextLiteral MixBusText = Loc("AudioInspector.Buses.MixBus", "Mix Bus");
constexpr TextLiteral SignalBusText = Loc("AudioInspector.Buses.SignalBus", "Signal Bus");
constexpr TextLiteral MasterText = Loc("AudioInspector.Buses.Master", "Master");
constexpr TextLiteral ReverbReturnText = Loc("AudioInspector.Buses.ReverbReturn", "Reverb Return");
constexpr TextLiteral RuntimeBusText = Loc("AudioInspector.Buses.Runtime", "Runtime Bus");

constexpr usize At(Column column) noexcept {
    return static_cast<usize>(column);
}

TextLiteral UnnamedBusText(uint64 key) noexcept {
    return key == 0 ? MasterText : (key == ReverbReturnBusKey ? ReverbReturnText : RuntimeBusText);
}

Text CellText(usize column, int64 value) noexcept {
    return column == At(Column::Peak) || column == At(Column::Rms) ? AudioInspectorLevelText(value)
                                                                   : Text::Integer(value);
}

} // namespace

AudioInspectorBusesView::AudioInspectorBusesView(Allocator& allocator,
                                                 const AudioInspectorViewArgs& args) noexcept
    : allocator_(allocator), args_(args), name_(allocator) {
}

AudioInspectorBusesView::~AudioInspectorBusesView() noexcept = default;

Result<void> AudioInspectorBusesView::Initialize() noexcept {
    if (table_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto table = SharedPtr<AudioInspectorValueTable>::TryMake(allocator_, allocator_, args_);
    if (!table) {
        return Result<void>::Failure(table.Error());
    }

    auto ready =
        table.Value()->Initialize({.name = "Buses",
                                   .columns = BusColumns,
                                   .format = Delegate<Text(usize, int64)>::CreateStatic(&CellText),
                                   .emptyText = NoBusesText,
                                   .searchHint = SearchHintText});
    if (ready) {
        table_ = Move(table.Value());
    }

    return ready;
}

void AudioInspectorBusesView::Show(Span<const AudioBusMeterSample> mixBuses,
                                   Span<const AudioSignalBusMeterSample> signalBuses,
                                   AudioInspectorNames& names) noexcept {
    const bool decibels = args_.preferences.Values().showDecibels;
    const auto add = [&](uint64 key, AssetId asset, TextLiteral type, float peak,
                         float rms) noexcept -> AudioInspectorValueRow* {
        AudioInspectorValueRow* row = table_->Add(key != 0 ? key : MasterRowKey, asset);
        if (row == nullptr) {
            return nullptr;
        }

        if (asset.IsNull()) {
            row->SetLabel(At(Column::Name), UnnamedBusText(key));
        } else {
            name_.Clear();
            names.AssetName(asset, name_);
            row->SetText(At(Column::Name), name_.View());
        }

        row->SetLabel(At(Column::Type), type);
        row->SetValue(At(Column::Peak), AudioInspectorLevelStamp(peak, decibels));
        row->SetValue(At(Column::Rms), AudioInspectorLevelStamp(rms, decibels));
        return row;
    };

    table_->Begin();
    for (const AudioBusMeterSample& bus : mixBuses) {
        if (AudioInspectorValueRow* row = add(bus.key, bus.asset, MixBusText, bus.peak, bus.rms)) {
            row->SetValue(At(Column::Effects), bus.effects);
        }
    }

    for (const AudioSignalBusMeterSample& bus : signalBuses) {
        if (AudioInspectorValueRow* row =
                add(bus.key, bus.asset, SignalBusText, bus.peak, bus.rms)) {
            row->SetValue(At(Column::Channels), bus.channels);
            row->SetValue(At(Column::Readers), bus.readers);
        }
    }

    table_->End();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
