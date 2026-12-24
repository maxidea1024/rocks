#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AudioInspectorText.h"

#include <Audio/Decibels.h>
#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>

namespace rocks::editor {

namespace {

// 이보다 작은 크기는 소리가 없는 것으로 적는다.
constexpr float SilentDecibels = -96.0f;
constexpr float Tenths = 10.0f;
constexpr float Hundredths = 100.0f;
constexpr float Thousandths = 1000.0f;

int64 Rounded(float value, float scale) noexcept {
    return static_cast<int64>(math::Round(value * scale));
}

int64 LevelValue(float level, bool decibels) noexcept {
    return decibels
               ? Rounded(audio::LinearToDecibels(level, audio::DecibelsToLinear(SilentDecibels)),
                         Tenths)
               : Rounded(level, Thousandths);
}

Text LevelText(int64 value, bool decibels) noexcept {
    if (!decibels) {
        return Text::Format(Invariant("{Value}"),
                            {{"Value", static_cast<float>(value) / Thousandths}});
    }

    if (value <= Rounded(SilentDecibels, Tenths)) {
        return Loc("AudioInspector.Value.Silent", "-inf dB");
    }

    return AudioInspectorDecibelsText(value);
}

} // namespace

Text AudioInspectorDecibelsText(int64 tenths) noexcept {
    return Text::Format(Loc("AudioInspector.Value.Decibels", "{Value} dB"),
                        {{"Value", static_cast<float>(tenths) / Tenths}});
}

Text AudioInspectorHertzText(int64 hertz) noexcept {
    return Text::Format(Loc("AudioInspector.Value.Hertz", "{Value} Hz"), {{"Value", hertz}});
}

int64 AudioInspectorLevelStamp(float level, bool decibels) noexcept {
    return LevelValue(level, decibels) * 2 + (decibels ? 1 : 0);
}

Text AudioInspectorLevelText(int64 stamp) noexcept {
    return LevelText(stamp >> 1, (stamp & 1) != 0);
}

bool IsAudioInspectorLevelAudible(float level) noexcept {
    return LevelValue(level, true) > Rounded(SilentDecibels, Tenths);
}

int64 AudioInspectorNumberStamp(float number) noexcept {
    return Rounded(number, Thousandths);
}

Text AudioInspectorNumberText(int64 stamp) noexcept {
    return Text::Format(Invariant("{Value}"), {{"Value", static_cast<float>(stamp) / Thousandths}});
}

TextLiteral AudioInspectorEndedText() noexcept {
    return Loc("AudioInspector.State.Ended", "Ended");
}

TextLiteral AudioInspectorStateText(const AudioInspectorRow& row) noexcept {
    if (row.ended) {
        return AudioInspectorEndedText();
    }

    if (row.playback.paused && row.playback.activity != PlaybackActivity::Stopping) {
        return Loc("AudioInspector.State.Paused", "Paused");
    }

    return PlaybackActivityText(row.playback.activity);
}

TextLiteral PlaybackActivityText(PlaybackActivity activity) noexcept {
    switch (activity) {
    case PlaybackActivity::Waiting:
        return Loc("AudioInspector.State.Waiting", "Waiting");
    case PlaybackActivity::Playing:
        return Loc("AudioInspector.State.Playing", "Playing");
    case PlaybackActivity::Voiceless:
        return Loc("AudioInspector.State.Voiceless", "No Voice");
    case PlaybackActivity::Virtual:
        return Loc("AudioInspector.State.Virtual", "Virtual");
    case PlaybackActivity::Stopping:
        break;
    }

    return Loc("AudioInspector.State.Stopping", "Stopping");
}

TextLiteral PlaybackEndReasonText(PlaybackEndReason reason) noexcept {
    switch (reason) {
    case PlaybackEndReason::NaturalEnd:
        return Loc("AudioInspector.EndReason.NaturalEnd", "Finished");
    case PlaybackEndReason::Stopped:
        return Loc("AudioInspector.EndReason.Stopped", "Stopped");
    case PlaybackEndReason::SceneRemoved:
        return Loc("AudioInspector.EndReason.SceneRemoved", "World removed");
    case PlaybackEndReason::EmitterRemoved:
        return Loc("AudioInspector.EndReason.EmitterRemoved", "Component removed");
    case PlaybackEndReason::VoiceLimit:
        return Loc("AudioInspector.EndReason.VoiceLimit", "Voice limit");
    case PlaybackEndReason::Inaudible:
        return Loc("AudioInspector.EndReason.Inaudible", "Inaudible");
    case PlaybackEndReason::Stolen:
        return Loc("AudioInspector.EndReason.Stolen", "Stolen by concurrency");
    case PlaybackEndReason::Concurrency:
        return Loc("AudioInspector.EndReason.Concurrency", "Rejected by concurrency");
    case PlaybackEndReason::Ignored:
        return Loc("AudioInspector.EndReason.Ignored", "No audio device");
    case PlaybackEndReason::ShuttingDown:
        return Loc("AudioInspector.EndReason.ShuttingDown", "Engine shut down");
    case PlaybackEndReason::Failed:
        return Loc("AudioInspector.EndReason.Failed", "Failed");
    case PlaybackEndReason::NotReady:
        return Loc("AudioInspector.EndReason.NotReady", "Data not ready");
    case PlaybackEndReason::None:
        break;
    }

    return Loc("AudioInspector.EndReason.None", "Removed");
}

TextLiteral AudioInspectorEventText(AudioInspectorEventKind kind) noexcept {
    switch (kind) {
    case AudioInspectorEventKind::Requested:
        return Loc("AudioInspector.Event.Requested", "Play requested");
    case AudioInspectorEventKind::Started:
        return Loc("AudioInspector.Event.Started", "Started");
    case AudioInspectorEventKind::Virtualized:
        return Loc("AudioInspector.Event.Virtualized", "Virtualized");
    case AudioInspectorEventKind::VoiceLost:
        return Loc("AudioInspector.Event.VoiceLost", "Lost its voice");
    case AudioInspectorEventKind::Resumed:
        return Loc("AudioInspector.Event.Resumed", "Audible again");
    case AudioInspectorEventKind::Paused:
        return Loc("AudioInspector.Event.Paused", "Paused");
    case AudioInspectorEventKind::Unpaused:
        return Loc("AudioInspector.Event.Unpaused", "Resumed");
    case AudioInspectorEventKind::Stopping:
        return Loc("AudioInspector.Event.Stopping", "Stopping");
    case AudioInspectorEventKind::Ended:
        break;
    }

    return Loc("AudioInspector.Event.Ended", "Ended");
}

TextLiteral AudioInspectorColumnText(AudioInspectorColumn column) noexcept {
    switch (column) {
    case AudioInspectorColumn::Mute:
        return Loc("AudioInspector.Column.Mute", "Mute");
    case AudioInspectorColumn::Solo:
        return Loc("AudioInspector.Column.Solo", "Solo");
    case AudioInspectorColumn::Name:
        return Loc("AudioInspector.Column.Name", "Name");
    case AudioInspectorColumn::PlayOrder:
        return Loc("AudioInspector.Column.PlayOrder", "Play Order");
    case AudioInspectorColumn::State:
        return Loc("AudioInspector.Column.State", "State");
    case AudioInspectorColumn::Category:
        return Loc("AudioInspector.Column.Category", "Category");
    case AudioInspectorColumn::Priority:
        return Loc("AudioInspector.Column.Priority", "Priority");
    case AudioInspectorColumn::Distance:
        return Loc("AudioInspector.Column.Distance", "Distance");
    case AudioInspectorColumn::DistanceAttenuation:
        return Loc("AudioInspector.Column.DistanceAttenuation", "Distance Attenuation");
    case AudioInspectorColumn::Amplitude:
        return Loc("AudioInspector.Column.Amplitude", "Amplitude (Peak)");
    case AudioInspectorColumn::Volume:
        return Loc("AudioInspector.Column.Volume", "Volume");
    case AudioInspectorColumn::LowPass:
        return Loc("AudioInspector.Column.LowPass", "LPF");
    case AudioInspectorColumn::HighPass:
        return Loc("AudioInspector.Column.HighPass", "HPF");
    case AudioInspectorColumn::Pitch:
        return Loc("AudioInspector.Column.Pitch", "Pitch");
    case AudioInspectorColumn::Actor:
        return Loc("AudioInspector.Column.Actor", "Actor");
    case AudioInspectorColumn::Component:
        break;
    }

    return Loc("AudioInspector.Column.Component", "Component");
}

TextLiteral AudioInspectorColumnToolTip(AudioInspectorColumn column) noexcept {
    switch (column) {
    case AudioInspectorColumn::Mute:
        return Loc("AudioInspector.Column.MuteToolTip", "Mutes this sound until you turn it off.");
    case AudioInspectorColumn::Solo:
        return Loc("AudioInspector.Column.SoloToolTip", "Mutes every other sound.");
    case AudioInspectorColumn::Name:
        return Loc("AudioInspector.Column.NameToolTip", "The sound asset.");
    case AudioInspectorColumn::PlayOrder:
        return Loc("AudioInspector.Column.PlayOrderToolTip",
                   "The number of playbacks that the engine started before this one, plus one.");
    case AudioInspectorColumn::State:
        return Loc("AudioInspector.Column.StateToolTip",
                   "What the playback does now, or why it ended.");
    case AudioInspectorColumn::Category:
        return Loc("AudioInspector.Column.CategoryToolTip", "The sound category.");
    case AudioInspectorColumn::Priority:
        return Loc("AudioInspector.Column.PriorityToolTip",
                   "The priority of the playback when voices run out.");
    case AudioInspectorColumn::Distance:
        return Loc("AudioInspector.Column.DistanceToolTip",
                   "The distance to the listener in centimeters.");
    case AudioInspectorColumn::DistanceAttenuation:
        return Loc("AudioInspector.Column.DistanceAttenuationToolTip",
                   "The volume that remains after the distance.");
    case AudioInspectorColumn::Amplitude:
        return Loc("AudioInspector.Column.AmplitudeToolTip",
                   "The highest sample since the last update, before panning.");
    case AudioInspectorColumn::Volume:
        return Loc("AudioInspector.Column.VolumeToolTip",
                   "The volume after the category, attenuation, occlusion and focus.");
    case AudioInspectorColumn::LowPass:
        return Loc("AudioInspector.Column.LowPassToolTip", "The low pass filter frequency in Hz.");
    case AudioInspectorColumn::HighPass:
        return Loc("AudioInspector.Column.HighPassToolTip",
                   "The high pass filter frequency in Hz.");
    case AudioInspectorColumn::Pitch:
        return Loc("AudioInspector.Column.PitchToolTip", "The pitch multiplier.");
    case AudioInspectorColumn::Actor:
        return Loc("AudioInspector.Column.ActorToolTip",
                   "The actor that owns the audio component.");
    case AudioInspectorColumn::Component:
        break;
    }

    return Loc("AudioInspector.Column.ComponentToolTip",
               "The audio component that plays the sound.");
}

StringView AudioInspectorColumnId(AudioInspectorColumn column) noexcept {
    switch (column) {
    case AudioInspectorColumn::Mute:
        return "Mute";
    case AudioInspectorColumn::Solo:
        return "Solo";
    case AudioInspectorColumn::Name:
        return "Name";
    case AudioInspectorColumn::PlayOrder:
        return "PlayOrder";
    case AudioInspectorColumn::State:
        return "State";
    case AudioInspectorColumn::Category:
        return "Category";
    case AudioInspectorColumn::Priority:
        return "Priority";
    case AudioInspectorColumn::Distance:
        return "Distance";
    case AudioInspectorColumn::DistanceAttenuation:
        return "DistanceAttenuation";
    case AudioInspectorColumn::Amplitude:
        return "Amplitude";
    case AudioInspectorColumn::Volume:
        return "Volume";
    case AudioInspectorColumn::LowPass:
        return "LowPass";
    case AudioInspectorColumn::HighPass:
        return "HighPass";
    case AudioInspectorColumn::Pitch:
        return "Pitch";
    case AudioInspectorColumn::Actor:
        return "Actor";
    case AudioInspectorColumn::Component:
        break;
    }

    return "Component";
}

Optional<int64> AudioInspectorCellValue(const AudioInspectorRow& row, AudioInspectorColumn column,
                                        bool decibels) noexcept {
    const AudioPlaybackSnapshot& playback = row.playback;
    switch (column) {
    case AudioInspectorColumn::PlayOrder:
        return static_cast<int64>(playback.order);
    case AudioInspectorColumn::Priority:
        return Rounded(playback.priority, Hundredths);
    case AudioInspectorColumn::Distance:
        return playback.positioned ? Optional<int64>(Rounded(playback.distance, 1.0f))
                                   : Optional<int64>();
    case AudioInspectorColumn::DistanceAttenuation:
        return playback.attenuated ? Optional<int64>(LevelValue(playback.attenuation, decibels))
                                   : Optional<int64>();
    case AudioInspectorColumn::Amplitude:
        return LevelValue(playback.peak, decibels);
    case AudioInspectorColumn::Volume:
        return LevelValue(playback.volume, decibels);
    case AudioInspectorColumn::LowPass:
        return Rounded(playback.lowPassHz, 1.0f);
    case AudioInspectorColumn::HighPass:
        return Rounded(playback.highPassHz, 1.0f);
    case AudioInspectorColumn::Pitch:
        return Rounded(playback.pitch, Thousandths);
    case AudioInspectorColumn::Mute:
    case AudioInspectorColumn::Solo:
    case AudioInspectorColumn::Name:
    case AudioInspectorColumn::State:
    case AudioInspectorColumn::Category:
    case AudioInspectorColumn::Actor:
    case AudioInspectorColumn::Component:
        break;
    }

    return {};
}

Text AudioInspectorCellText(AudioInspectorColumn column, int64 value, bool decibels) noexcept {
    switch (column) {
    case AudioInspectorColumn::DistanceAttenuation:
    case AudioInspectorColumn::Amplitude:
    case AudioInspectorColumn::Volume:
        return LevelText(value, decibels);
    case AudioInspectorColumn::Priority:
        return Text::Format(Invariant("{Value}"),
                            {{"Value", static_cast<float>(value) / Hundredths}});
    case AudioInspectorColumn::Pitch:
        return Text::Format(Invariant("{Value}"),
                            {{"Value", static_cast<float>(value) / Thousandths}});
    default:
        return Text::Integer(value);
    }
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
