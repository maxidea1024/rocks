#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AudioInspectorModulationView.h"

#include "AudioInspectorNames.h"
#include "AudioInspectorText.h"
#include "AudioInspectorValueTable.h"

#include <Audio/ControlModulationMath.h>
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <EngineAudio/AudioEngineSubsystem.h>
#include <UiCore/ColorRef.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Layout/Splitter.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

using ModulatorColumn = AudioInspectorModulatorColumn;
using MixColumn = AudioInspectorMixColumn;

constexpr float TitlePadding = 4.0f;
constexpr float SectionMinHeight = 60.0f;

// 단위 값에 붙는 단위다. 값에 함께 적어 같은 값이면 글자도 같게 한다.
enum class Unit : uint8 {
    None,
    Hertz,
    Decibels
};

constexpr int64 UnitCount = 4;
constexpr float DecibelScale = 10.0f;
constexpr float SecondScale = 10.0f;

// AudioInspectorModulatorColumn 차례다.
constexpr AudioInspectorValueColumn ModulatorColumns[] = {
    {.id = "Name",
     .text = Loc("AudioInspector.Modulators.Name", "Name"),
     .toolTip = Loc("AudioInspector.Modulators.NameToolTip",
                    "The name of the control bus, generator or patch."),
     .weight = 2.0f},
    {.id = "Type",
     .text = Loc("AudioInspector.Modulators.Type", "Type"),
     .toolTip = Loc("AudioInspector.Modulators.TypeToolTip", "What makes the value.")},
    {.id = "Value",
     .text = Loc("AudioInspector.Modulators.Value", "Value"),
     .toolTip = Loc("AudioInspector.Modulators.ValueToolTip", "The value between 0 and 1.")},
    {.id = "UnitValue",
     .text = Loc("AudioInspector.Modulators.UnitValue", "Unit Value"),
     .toolTip = Loc("AudioInspector.Modulators.UnitValueToolTip",
                    "The value in the unit of its parameter, such as decibels or hertz.")},
    {.id = "Address",
     .text = Loc("AudioInspector.Modulators.Address", "Address"),
     .toolTip = Loc("AudioInspector.Modulators.AddressToolTip",
                    "The address that mix profiles and filters use to find the control bus.")},
};

// AudioInspectorMixColumn 차례다.
constexpr AudioInspectorValueColumn MixColumns[] = {
    {.id = "Mix",
     .text = Loc("AudioInspector.Mixes.Mix", "Mix"),
     .toolTip = Loc("AudioInspector.Mixes.MixToolTip",
                    "The control mix, or Global Value for a value that a game set directly."),
     .weight = 2.0f},
    {.id = "Bus",
     .text = Loc("AudioInspector.Mixes.Bus", "Control Bus"),
     .toolTip = Loc("AudioInspector.Mixes.BusToolTip", "The control bus that the mix moves."),
     .weight = 2.0f},
    {.id = "Value",
     .text = Loc("AudioInspector.Mixes.Value", "Value"),
     .toolTip = Loc("AudioInspector.Mixes.ValueToolTip", "The value that the mix gives now.")},
    {.id = "Target",
     .text = Loc("AudioInspector.Mixes.Target", "Target"),
     .toolTip = Loc("AudioInspector.Mixes.TargetToolTip", "The value that the mix moves toward.")},
    {.id = "State",
     .text = Loc("AudioInspector.Mixes.State", "State"),
     .toolTip = Loc("AudioInspector.Mixes.StateToolTip",
                    "Whether the mix is active or returns the bus to its value.")},
    {.id = "TimeLeft",
     .text = Loc("AudioInspector.Mixes.TimeLeft", "Time Left"),
     .toolTip = Loc("AudioInspector.Mixes.TimeLeftToolTip",
                    "The time until the mix stops by itself. Empty if it stays active.")},
};

constexpr TextLiteral ModulatorsTitle = Loc("AudioInspector.Modulators", "Modulators");
constexpr TextLiteral MixesTitle = Loc("AudioInspector.Mixes", "Active Control Mixes");
constexpr TextLiteral NoModulatorsText =
    Loc("AudioInspector.Modulators.None", "No modulators are running.");
constexpr TextLiteral NoMixesText =
    Loc("AudioInspector.Mixes.None", "No control mixes are active.");
constexpr TextLiteral ModulatorSearchText =
    Loc("AudioInspector.Modulators.SearchHint", "Search Modulators");
constexpr TextLiteral MixSearchText =
    Loc("AudioInspector.Mixes.SearchHint", "Search Control Mixes");
constexpr TextLiteral GlobalValueText = Loc("AudioInspector.Mixes.Global", "Global Value");
constexpr TextLiteral ActiveText = Loc("AudioInspector.Mixes.Active", "Active");
constexpr TextLiteral StoppingText = Loc("AudioInspector.Mixes.Stopping", "Stopping");

constexpr usize At(ModulatorColumn column) noexcept {
    return static_cast<usize>(column);
}

constexpr usize At(MixColumn column) noexcept {
    return static_cast<usize>(column);
}

TextLiteral KindText(ControlModulatorKind kind) noexcept {
    switch (kind) {
    case ControlModulatorKind::Bus:
        return Loc("AudioInspector.Modulators.Kind.Bus", "Control Bus");
    case ControlModulatorKind::Lfo:
        return Loc("AudioInspector.Modulators.Kind.Lfo", "LFO");
    case ControlModulatorKind::AdEnvelope:
        return Loc("AudioInspector.Modulators.Kind.AdEnvelope", "AD Envelope");
    case ControlModulatorKind::Patch:
        return Loc("AudioInspector.Modulators.Kind.Patch", "Patch");
    case ControlModulatorKind::EnvelopeFollower:
        break;
    }

    return Loc("AudioInspector.Modulators.Kind.EnvelopeFollower", "Envelope Follower");
}

Unit UnitOf(audio::ControlParameterKind kind) noexcept {
    switch (kind) {
    case audio::ControlParameterKind::Frequency:
    case audio::ControlParameterKind::FilterFrequency:
    case audio::ControlParameterKind::LowPass:
    case audio::ControlParameterKind::HighPass:
        return Unit::Hertz;
    case audio::ControlParameterKind::Volume:
        return Unit::Decibels;
    case audio::ControlParameterKind::Linear:
    case audio::ControlParameterKind::Scaled:
    case audio::ControlParameterKind::Bipolar:
    case audio::ControlParameterKind::Additive:
        break;
    }

    return Unit::None;
}

int64 UnitStamp(const audio::ControlParameterValues& parameter, float normalized) noexcept {
    const float value = audio::ControlNormalizedToUnit(parameter, normalized);
    const Unit unit = UnitOf(parameter.kind);
    int64 stamp = 0;
    switch (unit) {
    case Unit::None:
        stamp = AudioInspectorNumberStamp(value);
        break;
    case Unit::Hertz:
        stamp = static_cast<int64>(math::Round(value));
        break;
    case Unit::Decibels:
        stamp = static_cast<int64>(math::Round(value * DecibelScale));
        break;
    }

    return stamp * UnitCount + static_cast<int64>(unit);
}

Text UnitText(int64 stamp) noexcept {
    // 음수도 나머지는 0에서 UnitCount - 1이다.
    const int64 unit = ((stamp % UnitCount) + UnitCount) % UnitCount;
    const int64 value = (stamp - unit) / UnitCount;
    switch (static_cast<Unit>(unit)) {
    case Unit::Hertz:
        return AudioInspectorHertzText(value);
    case Unit::Decibels:
        return AudioInspectorDecibelsText(value);
    case Unit::None:
        break;
    }

    return AudioInspectorNumberText(value);
}

Text ModulatorCellText(usize column, int64 value) noexcept {
    return column == At(ModulatorColumn::UnitValue) ? UnitText(value)
                                                    : AudioInspectorNumberText(value);
}

Text MixCellText(usize column, int64 value) noexcept {
    return column == At(MixColumn::TimeLeft)
               ? Loc("AudioInspector.Value.Seconds", "{Value} s")
                     .Format({{"Value", static_cast<float>(value) / SecondScale}})
               : AudioInspectorNumberText(value);
}

// 믹스와 버스의 짝마다 다른 줄이다(전역 버스 값의 mix는 0).
uint64 StageKey(uint64 mix, uint64 bus) noexcept {
    const uint64 key = HashCombine(MixHash(mix), bus);
    return key != 0 ? key : 1;
}

} // namespace

AudioInspectorModulationView::AudioInspectorModulationView(
    Allocator& allocator, const AudioInspectorViewArgs& args) noexcept
    : allocator_(allocator), args_(args), name_(allocator) {
}

AudioInspectorModulationView::~AudioInspectorModulationView() noexcept = default;

Result<void> AudioInspectorModulationView::Initialize() noexcept {
    if (splitter_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto splitter = SharedPtr<ui::Splitter>::TryMake(allocator_, allocator_);
    auto modulators = SharedPtr<AudioInspectorValueTable>::TryMake(allocator_, allocator_, args_);
    auto mixes = SharedPtr<AudioInspectorValueTable>::TryMake(allocator_, allocator_, args_);
    if (!splitter || !modulators || !mixes) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    splitter.Value()->SetOrientation(ui::StackDirection::Vertical);
    Result<void> ready = modulators.Value()->Initialize(
        {.name = "Modulators",
         .columns = ModulatorColumns,
         .format = Delegate<Text(usize, int64)>::CreateStatic(&ModulatorCellText),
         .emptyText = NoModulatorsText,
         .searchHint = ModulatorSearchText});
    if (ready) {
        ready = mixes.Value()->Initialize(
            {.name = "ControlMixes",
             .columns = MixColumns,
             .format = Delegate<Text(usize, int64)>::CreateStatic(&MixCellText),
             .emptyText = NoMixesText,
             .searchHint = MixSearchText});
    }

    if (ready) {
        ready = AddSection(*splitter.Value(), ModulatorsTitle, modulators.Value());
    }

    if (ready) {
        ready = AddSection(*splitter.Value(), MixesTitle, mixes.Value());
    }

    if (ready) {
        splitter_ = Move(splitter.Value());
        modulators_ = Move(modulators.Value());
        mixes_ = Move(mixes.Value());
    }

    return ready;
}

Result<void> AudioInspectorModulationView::AddSection(
    ui::Splitter& splitter, TextLiteral title,
    const SharedPtr<AudioInspectorValueTable>& table) noexcept {
    auto stack = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    auto label = ui::MakePlainLabel(allocator_, args_.shaper, title, ui::NormalFontSize);
    if (!stack || !label) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    label.Value()->SetColor(ui::ColorRef::FromTheme(ui::ThemeSlot::Foreground));
    auto added = stack.Value()->TryAddSlot(label.Value(), {.before = TitlePadding,
                                                           .after = TitlePadding,
                                                           .crossBefore = TitlePadding,
                                                           .crossAfter = TitlePadding});
    if (added) {
        added = stack.Value()->TryAddSlot(table, ui::Fill(1));
    }

    return added ? splitter.AddSlot(stack.Value(), {.minSize = SectionMinHeight}) : Move(added);
}

SharedPtr<ui::Element> AudioInspectorModulationView::Root() const noexcept {
    return splitter_;
}

StringView AudioInspectorModulationView::NameOf(AssetId asset, StringView objectName,
                                                AudioInspectorNames& names) noexcept {
    if (asset.IsNull()) {
        return objectName;
    }

    name_.Clear();
    names.AssetName(asset, name_);
    return name_.View();
}

void AudioInspectorModulationView::Refresh(const AudioEngineSubsystem& audio,
                                           AudioInspectorNames& names) noexcept {
    // 모자라면 받은 데까지 보인다.
    Array<AudioModulatorSnapshot> modulators(allocator_);
    for (uint32 index = 0; index < audio.ModulatorCount(); ++index) {
        if (!modulators.TryPushBack(audio.ModulatorAt(index))) {
            break;
        }
    }

    Show(modulators.View(), audio.ControlMixSnapshots(), names);
}

void AudioInspectorModulationView::Show(Span<const AudioModulatorSnapshot> modulators,
                                        Span<const AudioControlMixSnapshot> mixes,
                                        AudioInspectorNames& names) noexcept {
    modulators_->Begin();
    for (const AudioModulatorSnapshot& modulator : modulators) {
        ShowModulator(modulator, names);
    }

    modulators_->End();
    mixes_->Begin();
    for (const AudioControlMixSnapshot& mix : mixes) {
        ShowMix(mix, names);
    }

    mixes_->End();
}

void AudioInspectorModulationView::ShowModulator(const AudioModulatorSnapshot& modulator,
                                                 AudioInspectorNames& names) noexcept {
    // 첫 묶음이 돌아오기 전에는 이름과 종류를 모른다.
    const ControlModulatorData* data = modulator.modulator.Get();
    if (data == nullptr) {
        return;
    }

    AudioInspectorValueRow* row = modulators_->Add(modulator.key, data->asset);
    if (row == nullptr) {
        return;
    }

    row->SetText(At(ModulatorColumn::Name), NameOf(data->asset, data->Name(), names));
    row->SetLabel(At(ModulatorColumn::Type), KindText(data->kind));
    row->SetValue(At(ModulatorColumn::Value), AudioInspectorNumberStamp(modulator.value));
    // 생성기에는 매개변수가 없다.
    if (data->kind == ControlModulatorKind::Bus || data->kind == ControlModulatorKind::Patch) {
        row->SetValue(At(ModulatorColumn::UnitValue), UnitStamp(data->parameter, modulator.value));
    }

    row->SetText(At(ModulatorColumn::Address), data->Address());
}

void AudioInspectorModulationView::ShowMix(const AudioControlMixSnapshot& mix,
                                           AudioInspectorNames& names) noexcept {
    const ControlMixData* data = mix.mix.Get();
    for (uint32 index = 0; index < mix.stageCount; ++index) {
        const AudioControlMixSnapshot::Stage& stage = mix.stages[index];
        const ControlModulatorData* bus = stage.bus.Get();
        if (bus == nullptr) {
            continue;
        }

        // 줄이 여는 에셋은 믹스다. 전역 버스 값은 버스다.
        AudioInspectorValueRow* row =
            mixes_->Add(StageKey(data != nullptr ? data->key : 0, bus->key),
                        data != nullptr ? data->asset : bus->asset);
        if (row == nullptr) {
            return;
        }

        if (data != nullptr) {
            row->SetText(At(MixColumn::Mix), NameOf(data->asset, data->Name(), names));
        } else {
            row->SetLabel(At(MixColumn::Mix), GlobalValueText);
        }

        row->SetText(At(MixColumn::Bus), NameOf(bus->asset, bus->Name(), names));
        row->SetValue(At(MixColumn::Value), AudioInspectorNumberStamp(stage.value));
        row->SetValue(At(MixColumn::Target), AudioInspectorNumberStamp(stage.target));
        row->SetLabel(At(MixColumn::State), mix.stopping ? StoppingText : ActiveText);
        if (mix.remainingSeconds >= 0.0) {
            row->SetValue(At(MixColumn::TimeLeft),
                          static_cast<int64>(
                              math::Round(static_cast<float>(mix.remainingSeconds) * SecondScale)));
        }
    }
}

void AudioInspectorModulationView::Clear() noexcept {
    modulators_->Clear();
    mixes_->Clear();
}

void AudioInspectorModulationView::SetLive(bool live) noexcept {
    modulators_->SetLive(live);
    mixes_->SetLive(live);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
