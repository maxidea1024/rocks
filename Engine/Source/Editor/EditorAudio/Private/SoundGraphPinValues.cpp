#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SoundGraphPinValues.h"

#include "EditorAudioLog.h"
#include "SoundGraphEditorPreferences.h"
#include "SoundGraphPinText.h"
#include "SoundPreviewPlayer.h"

#include <Audio/Decibels.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphNodeContent.h>
#include <GraphView/GraphNodeElement.h>
#include <Localization/Loc.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral PinText = Loc("SoundGraphEditor.PinToolTip.Pin", "{Pin} ({Type})");
constexpr TextLiteral PinValueText =
    Loc("SoundGraphEditor.PinToolTip.PinValue", "{Pin} ({Type})\n{Value}");

const GraphNodePinContent* FindPinContent(const GraphCanvas& canvas,
                                          const GraphPinRef& pin) noexcept {
    const GraphNodeElement* node = canvas.FindNodeElement(pin.node);
    if (node == nullptr) {
        return nullptr;
    }

    const bool input = pin.direction == nodegraph::PinDirection::Input;
    for (const GraphNodePinContent& content :
         input ? node->Content().inputs : node->Content().outputs) {
        if (content.key == pin.pin) {
            return &content;
        }
    }

    return nullptr;
}

bool IsNonZero(const soundgraph::SoundGraphProbeReading& reading) noexcept {
    return reading.number != 0.0 || reading.integer != 0;
}

} // namespace

float SoundPinSignalLevel(double peak) noexcept {
    const float decibels = audio::LinearToDecibels(static_cast<float>(peak),
                                                   audio::DecibelsToLinear(SoundPinQuietDecibels));
    return math::Clamp(1.0f - decibels / SoundPinQuietDecibels, 0.0f, 1.0f);
}

SoundGraphPinValues::SoundGraphPinValues(Allocator& allocator) noexcept
    : tracks_(allocator), nextTracks_(allocator), pins_(allocator), edges_(allocator) {
}

SoundGraphPinValues::~SoundGraphPinValues() noexcept {
    Stop();
}

Result<void> SoundGraphPinValues::Start(const SoundGraphPinValuesArgs& args) noexcept {
    if (started_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!args.canvas || args.names == nullptr || args.preferences == nullptr ||
        (args.player != nullptr && args.asset.IsNull())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    args_ = args;
    started_ = true;
    args_.canvas->SetPinToolTipSource(GraphCanvas::PinToolTipSource::CreateLambda(
        [this](const GraphPinRef& pin) noexcept { return DescribePin(pin); }));
    if (args_.player != nullptr) {
        args_.canvas->SetWireActivitySource(GraphWireActivitySource::CreateLambda(
            [this](const nodegraph::GraphEdge& edge) noexcept { return ActivityOf(edge); }));
    }

    return Result<void>::Success();
}

void SoundGraphPinValues::Stop() noexcept {
    if (!started_) {
        return;
    }

    args_.canvas->SetPinToolTipSource({});
    args_.canvas->SetWireActivitySource({});
    args_ = {};
    tracks_.Clear();
    started_ = false;
    showing_ = false;
    animating_ = false;
}

bool SoundGraphPinValues::IsPlaying() const noexcept {
    return args_.player != nullptr && args_.player->IsPlaying(args_.asset);
}

bool SoundGraphPinValues::IsPending() const noexcept {
    return showing_ && !IsPlaying();
}

void SoundGraphPinValues::Clear() noexcept {
    tracks_.Clear();
    showing_ = false;
    animating_ = false;
    args_.canvas->RefreshPinToolTip();
    args_.canvas->RefreshWireActivity();
}

void SoundGraphPinValues::Update() noexcept {
    if (!started_) {
        return;
    }

    if (!IsPlaying()) {
        if (showing_) {
            Clear();
        }

        return;
    }

    SoundPreviewPlayer& player = *args_.player;
    const double now = args_.canvas->FindFrameTime().current;
    if (!showing_ || !(handle_ == player.Handle())) {
        // 처음부터 다시 재생하면 앞 재생의 기록을 잇지 않는다.
        tracks_.Clear();
        handle_ = player.Handle();
        historyTime_ = now;
        peakTime_ = now;
        showing_ = true;
        loggedFailure_ = false;
    }

    const bool animates = args_.preferences->AnimatesWires();
    if (auto updated = UpdateTracks(animates); !updated && !loggedFailure_) {
        loggedFailure_ = true;
        Log::Warning(LogEditorAudio, "The pins to show could not be collected ({Error})",
                     ErrorCodeName(updated.Error()));
    }

    pins_.Clear();
    for (const Track& track : tracks_) {
        // UpdateTracks가 자리를 잡아 두었다.
        (void)pins_.TryPushBack(track.pin);
    }

    if (!player.WatchPins(args_.asset, pins_.View())) {
        // 번호가 앞 목록의 것이라 읽을 수 없다. 다음 프레임에 다시 건다.
        return;
    }

    const bool newPeak = now - peakTime_ >= SoundPinPeakInterval;
    if (newPeak) {
        peakTime_ = now;
    }

    // 프레임이 오래 멈췄으면 기록 전체가 새 값이다.
    const double elapsed = math::Max(now - historyTime_, 0.0) / SoundPinHistoryStep;
    const usize steps = elapsed >= static_cast<double>(SoundPinHistorySize)
                            ? SoundPinHistorySize
                            : static_cast<usize>(elapsed);
    historyTime_ = steps == SoundPinHistorySize
                       ? now
                       : historyTime_ + static_cast<double>(steps) * SoundPinHistoryStep;
    for (usize at = 0; at < tracks_.Size(); ++at) {
        if (player.IsPinMissing(args_.asset, at)) {
            // 편집으로 도는 그래프에서 빠졌다. 앞 값을 남기지 않는다.
            tracks_[at].reading = {};
        }

        Sample(tracks_[at], player.ReadPin(args_.asset, at), newPeak);
        PushHistory(tracks_[at], steps);
    }

    args_.canvas->RefreshPinToolTip();
    if (animates || animating_) {
        animating_ = animates;
        args_.canvas->RefreshWireActivity();
    }
}

Optional<SoundPreviewPin> SoundGraphPinValues::SourceOf(const GraphPinRef& pin) const noexcept {
    if (pin.direction == nodegraph::PinDirection::Output) {
        return SoundPreviewPin{pin.node, pin.pin};
    }

    // 보이는 핀의 연결선은 화면 안에 있다.
    for (const nodegraph::GraphEdge& edge : edges_) {
        if (edge.toNode == pin.node && edge.toPin == pin.pin) {
            return SoundPreviewPin{edge.fromNode, edge.fromPin};
        }
    }

    return {};
}

Result<void> SoundGraphPinValues::UpdateTracks(bool animates) noexcept {
    edges_.Clear();
    if (auto collected = args_.canvas->CollectVisibleWires(edges_); !collected) {
        return collected;
    }

    pins_.Clear();
    if (auto reserved = pins_.TryReserve(soundgraph::MaxSoundGraphProbes); !reserved) {
        return reserved;
    }

    Optional<SoundPreviewPin> hovered;
    if (args_.canvas->HoveredPin()) {
        hovered = SourceOf(*args_.canvas->HoveredPin());
    }

    const auto contains = [this](const SoundPreviewPin& pin) noexcept {
        for (const SoundPreviewPin& known : pins_) {
            if (known == pin) {
                return true;
            }
        }

        return false;
    };
    // 포인터가 있는 핀의 자리 하나를 남긴다. 차례는 연결선 순서라 포인터를 옮겨도 감시가 바뀌지
    // 않는다.
    const usize limit = soundgraph::MaxSoundGraphProbes - (hovered ? 1 : 0);
    for (usize at = 0; animates && at < edges_.Size() && pins_.Size() < limit; ++at) {
        const SoundPreviewPin source{edges_[at].fromNode, edges_[at].fromPin};
        if (!contains(source)) {
            (void)pins_.TryPushBack(source);
        }
    }

    if (hovered && !contains(*hovered)) {
        (void)pins_.TryPushBack(*hovered);
    }

    bool same = pins_.Size() == tracks_.Size();
    for (usize at = 0; same && at < pins_.Size(); ++at) {
        same = pins_[at] == tracks_[at].pin;
    }

    if (same) {
        return Result<void>::Success();
    }

    nextTracks_.Clear();
    if (auto reserved = nextTracks_.TryReserve(pins_.Size()); !reserved) {
        return reserved;
    }

    for (const SoundPreviewPin& pin : pins_) {
        const Track* known = FindTrack(pin);
        Track track;
        if (known != nullptr) {
            track = *known;
        } else {
            track.pin = pin;
        }

        (void)nextTracks_.TryPushBack(track);
    }

    tracks_.Clear();
    return tracks_.TryAppend(nextTracks_.View());
}

const SoundGraphPinValues::Track*
SoundGraphPinValues::FindTrack(const SoundPreviewPin& pin) const noexcept {
    for (const Track& track : tracks_) {
        if (track.pin == pin) {
            return &track;
        }
    }

    return nullptr;
}

void SoundGraphPinValues::Sample(Track& track, const soundgraph::SoundGraphProbeReading& reading,
                                 bool newPeak) noexcept {
    // 감시를 바꾼 직후에는 값이 없다. 앞 값을 그대로 보인다.
    if (!reading.hasValue) {
        return;
    }

    const bool known = track.reading.hasValue && track.reading.type == reading.type;
    const double shownPeak = known ? track.reading.number : 0.0;
    const uint64 triggers = known ? track.reading.triggers : 0;
    track.reading = reading;
    if (reading.type == soundgraph::SoundPinType::Audio) {
        // 그사이 돈 블록이 없으면 앞 크기를 잇는다(장치 주기가 화면 프레임보다 길 때, 일시정지).
        if (reading.isNew) {
            track.pending = math::Max(track.pending, SoundPinSignalLevel(reading.number));
            track.hasPending = true;
            track.peak = math::Max(track.peak, reading.number);
            track.hasPeak = true;
        }

        track.reading.number = shownPeak;
        if (track.hasPeak && (!known || newPeak)) {
            track.reading.number = track.peak;
            track.peak = 0.0;
            track.hasPeak = false;
        }
    } else if (reading.type == soundgraph::SoundPinType::Trigger) {
        track.reading.triggers = triggers + reading.triggers;
        track.pending = reading.triggers != 0 ? 1.0f : track.pending;
        track.hasPending = true;
    }
}

void SoundGraphPinValues::PushHistory(Track& track, usize steps) noexcept {
    for (usize step = 0; step < steps; ++step) {
        // 새로 읽은 값이 없는 칸은 Audio면 앞 크기를 잇고 Trigger면 0이다.
        const bool audio = track.reading.type == soundgraph::SoundPinType::Audio;
        const float level = track.hasPending ? track.pending : (audio ? track.history[0] : 0.0f);
        for (usize at = SoundPinHistorySize - 1; at > 0; --at) {
            track.history[at] = track.history[at - 1];
        }

        track.history[0] = level;
        track.pending = 0.0f;
        track.hasPending = false;
    }
}

GraphWireActivity SoundGraphPinValues::ActivityOf(const nodegraph::GraphEdge& edge) const noexcept {
    const Track* track =
        animating_ ? FindTrack(SoundPreviewPin{edge.fromNode, edge.fromPin}) : nullptr;
    if (track == nullptr || !track->reading.hasValue) {
        return {};
    }

    using Pin = soundgraph::SoundPinType;
    switch (track->reading.type) {
    case Pin::Audio:
    case Pin::Trigger:
        return {.kind = GraphWireActivityKind::Signal,
                .history = Span<const float>(track->history, SoundPinHistorySize)};
    case Pin::Float:
    case Pin::Int:
    case Pin::Bool:
    case Pin::Time:
        return {.kind = GraphWireActivityKind::Value,
                .level = IsNonZero(track->reading) ? 1.0f : 0.0f,
                .history = {}};
    default:
        return {};
    }
}

Text SoundGraphPinValues::DescribePin(const GraphPinRef& pin) const noexcept {
    if (!started_) {
        return Text();
    }

    const GraphNodePinContent* content = FindPinContent(*args_.canvas, pin);
    if (content == nullptr) {
        return Text();
    }

    Text name = content->name.Clone();
    if (name.IsEmpty()) {
        const auto key = args_.names->Acquire(pin.pin);
        name = key ? Text::FromValue(key.Value().View()) : Text();
    }

    if (name.IsEmpty()) {
        return Text();
    }

    const Text type = content->type < soundgraph::SoundPinTypeCount
                          ? SoundPinTypeText(static_cast<soundgraph::SoundPinType>(content->type))
                          : Text();
    if (type.IsEmpty()) {
        // 타입을 모르는 핀이다(등록되지 않은 노드).
        return name;
    }

    Text value;
    const Optional<SoundPreviewPin> source = showing_ ? SourceOf(pin) : Optional<SoundPreviewPin>();
    if (const Track* track = source ? FindTrack(*source) : nullptr) {
        const AssetId asset = args_.player->PinAsset(track->reading);
        value = SoundPinValueText(track->reading,
                                  asset.IsNull() ? Text() : args_.player->NameOf(asset));
    }

    return value.IsEmpty()
               ? Text::Format(PinText, {{"Pin", name}, {"Type", type}})
               : Text::Format(PinValueText, {{"Pin", name}, {"Type", type}, {"Value", value}});
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
