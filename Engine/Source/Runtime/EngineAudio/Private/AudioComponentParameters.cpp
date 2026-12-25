#include "ComponentAudioAssets.h"
#include "GraphParameterValues.h"

#include <AudioAssets/SoundClip.generated.h>
#include <AudioAssets/WaveTableBank.generated.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <EngineAssets/ComponentAssetSlots.h>
#include <EngineAudio/AudioComponent.generated.h>
#include <EngineAudio/AudioWorldSubsystem.h>
#include <EngineAudio/SoundGraphParameter.generated.h>

// AudioComponent의 SoundGraph 파라미터다(Docs/Design/AudioSystem 3.63.15절 AU11g2). 저장된 값은
// Play마다 처음부터 다시 만들어 보내고, 코드로 정한 값은 만들어 둔 것을 보낸다.
namespace rocks {

using engine_audio_detail::GraphValueRef;
using engine_audio_detail::IsAudioAssetLoading;
using engine_audio_detail::ReleaseAudioAsset;
using engine_audio_detail::RequestAudioAsset;
using soundgraph::SoundGraphParameterValue;
using soundgraph::SoundValue;

namespace {

constexpr uint32 ParameterSlotFirst = ComponentSoundParameterAssetSlotFirst;
constexpr uint32 ParameterSlotCount = ComponentSoundParameterAssetSlotCount;

// index의 값을 쓰는가다. 이름이 비었거나 뒤에 같은 이름이 있으면 쓰지 않는다.
bool IsUsed(Span<const SoundGraphParameter> parameters, usize index) noexcept {
    if (parameters[index].name.IsEmpty()) {
        return false;
    }

    for (usize later = index + 1; later < parameters.Size(); ++later) {
        if (parameters[later].name.View() == parameters[index].name.View()) {
            return false;
        }
    }

    return true;
}

// parameter가 쓰는 에셋 참조를 차례로 본다(빈 참조 포함).
template <class VisitClip, class VisitBank>
void VisitAssets(const SoundGraphParameter& parameter, VisitClip&& clip,
                 VisitBank&& bank) noexcept {
    switch (parameter.type) {
    case SoundGraphParameterType::Clip:
        clip(parameter.clipValue);
        break;
    case SoundGraphParameterType::WaveTableBank:
        bank(parameter.bankValue);
        break;
    case SoundGraphParameterType::ClipArray:
        for (const SoftObjectRef<SoundClip>& entry : parameter.clipArray) {
            clip(entry);
        }
        break;
    case SoundGraphParameterType::WaveTableBankArray:
        for (const SoftObjectRef<WaveTableBank>& entry : parameter.bankArray) {
            bank(entry);
        }
        break;
    default:
        break;
    }
}

// 보내는 파라미터가 쓰는 에셋을 slot 차례로 본다. visit은 두 종류의 참조를 모두 받는다.
template <class Visit>
void VisitUsedAssets(Span<const SoundGraphParameter> parameters, Visit&& visit) noexcept {
    const auto each = [&](const auto& entry) noexcept {
        if (!entry.asset.IsNull()) {
            visit(entry);
        }
    };
    for (usize index = 0; index < parameters.Size(); ++index) {
        if (IsUsed(parameters, index)) {
            VisitAssets(parameters[index], each, each);
        }
    }
}

constexpr bool IsBank(const SoftObjectRef<SoundClip>&) noexcept {
    return false;
}

constexpr bool IsBank(const SoftObjectRef<WaveTableBank>&) noexcept {
    return true;
}

// 값에 다 들어가는 인자다.
Result<SoundGraphArgument> ScalarArgument(const SoundValue& value) noexcept {
    return Result<SoundGraphArgument>::Success(SoundGraphArgument{value, {}});
}

// 오류: 비유한 수는 InvalidArgument.
template <class T>
Result<SoundGraphArgument> FiniteArgument(T number, SoundValue (*wrap)(T) noexcept) noexcept {
    return math::IsFinite(number) ? ScalarArgument(wrap(number))
                                  : Result<SoundGraphArgument>::Failure(ErrorCode::InvalidArgument);
}

Result<SoundGraphArgument> OwnedArgument(Result<GraphValueRef> made) noexcept {
    if (!made) {
        return Result<SoundGraphArgument>::Failure(made.Error());
    }

    const SoundValue value = made.Value()->Value();
    return Result<SoundGraphArgument>::Success(SoundGraphArgument{value, Move(made.Value())});
}

template <class T>
Result<void> CloneInto(Array<SoftObjectRef<T>>& target, Span<const SoftObjectRef<T>> source,
                       Allocator& allocator) noexcept {
    for (const SoftObjectRef<T>& entry : source) {
        auto copy = entry.TryClone(allocator);
        if (!copy) {
            return Result<void>::Failure(copy.Error());
        }

        if (auto added = target.TryPushBack(Move(copy.Value())); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<SoundGraphParameter> SoundGraphParameter::TryClone(Allocator& allocator) const noexcept {
    SoundGraphParameter copy(allocator);
    copy.type = type;
    copy.floatValue = floatValue;
    copy.intValue = intValue;
    copy.boolValue = boolValue;
    copy.timeValue = timeValue;
    const auto cloneTexts = [&]() noexcept {
        for (const String& text : stringArray) {
            String clone(allocator);
            if (!clone.TryAssign(text.View()) || !copy.stringArray.TryPushBack(Move(clone))) {
                return false;
            }
        }

        return true;
    };
    const bool cloned =
        copy.name.TryAssign(name.View()).IsOk() &&
        copy.stringValue.TryAssign(stringValue.View()).IsOk() &&
        copy.clipValue.TryAssign(clipValue).IsOk() && copy.bankValue.TryAssign(bankValue).IsOk() &&
        copy.floatArray.TryAppend(floatArray.View()).IsOk() &&
        copy.intArray.TryAppend(intArray.View()).IsOk() &&
        copy.boolArray.TryAppend(boolArray.View()).IsOk() &&
        copy.timeArray.TryAppend(timeArray.View()).IsOk() && cloneTexts() &&
        CloneInto<SoundClip>(copy.clipArray, clipArray.View(), allocator).IsOk() &&
        CloneInto<WaveTableBank>(copy.bankArray, bankArray.View(), allocator).IsOk();
    return cloned ? Result<SoundGraphParameter>::Success(Move(copy))
                  : Result<SoundGraphParameter>::Failure(ErrorCode::OutOfMemory);
}

Result<void> AudioComponent::SetParameters(Span<const SoundGraphParameter> parameters) noexcept {
    Array<SoundGraphParameter> copies(*allocator_);
    for (const SoundGraphParameter& parameter : parameters) {
        auto copy = parameter.TryClone(*allocator_);
        if (!copy) {
            return Result<void>::Failure(copy.Error());
        }

        if (auto added = copies.TryPushBack(Move(copy.Value())); !added) {
            return added;
        }
    }

    parameters_ = Move(copies);
    RestartParameterLoad();
    return Result<void>::Success();
}

void AudioComponent::ResetParameters() noexcept {
    codeParameters_.Clear();
}

Result<AudioEngineSubsystem*> AudioComponent::ParameterEngine(StringView name) const noexcept {
    using Found = Result<AudioEngineSubsystem*>;
    if (name.IsEmpty()) {
        return Found::Failure(ErrorCode::InvalidArgument);
    }

    const AudioWorldSubsystem* audio = Subsystem();
    return audio != nullptr ? Found::Success(audio->EngineAudio())
                            : Found::Failure(ErrorCode::NotReady);
}

Result<void> AudioComponent::StoreArgument(StringView name,
                                           Result<SoundGraphArgument> argument) noexcept {
    if (!argument) {
        return Result<void>::Failure(argument.Error());
    }

    // 소리를 내지 않는 실행이면 남기지 않는다.
    auto engine = ParameterEngine(name);
    if (!engine || engine.Value() == nullptr) {
        return engine ? Result<void>::Success() : Result<void>::Failure(engine.Error());
    }

    ComponentGraphParameter* stored = nullptr;
    for (ComponentGraphParameter& entry : codeParameters_) {
        if (entry.name.View() == name) {
            stored = &entry;
            break;
        }
    }

    if (stored == nullptr) {
        ComponentGraphParameter entry(*allocator_);
        if (auto assigned = entry.name.TryAssign(name); !assigned) {
            return assigned;
        }

        if (auto added = codeParameters_.TryPushBack(Move(entry)); !added) {
            return added;
        }

        stored = &codeParameters_[codeParameters_.Size() - 1];
    }

    stored->argument = Move(argument.Value());
    return UpdatesPlayingParameters() ? SendParameter(name, stored->argument)
                                      : Result<void>::Success();
}

// 값은 엔진 오디오의 allocator로 만든다. 제어 쪽이 마지막 참조를 놓을 수 있다.
template <class Argument>
Result<void> AudioComponent::StoreOwned(StringView name,
                                        Result<GraphParameterRef> (*make)(Allocator&,
                                                                          Argument) noexcept,
                                        TypeIdentityT<Argument> argument) noexcept {
    auto engine = ParameterEngine(name);
    if (!engine || engine.Value() == nullptr) {
        return engine ? Result<void>::Success() : Result<void>::Failure(engine.Error());
    }

    return StoreArgument(name,
                         OwnedArgument(make(engine.Value()->SharedValueAllocator(), argument)));
}

Result<void> AudioComponent::SetFloatParameter(StringView name, float value) noexcept {
    return StoreArgument(name, FiniteArgument(value, &SoundValue::Float));
}

Result<void> AudioComponent::SetIntParameter(StringView name, int32 value) noexcept {
    return StoreArgument(name, ScalarArgument(SoundValue::Int(value)));
}

Result<void> AudioComponent::SetBoolParameter(StringView name, bool value) noexcept {
    return StoreArgument(name, ScalarArgument(SoundValue::Bool(value)));
}

Result<void> AudioComponent::SetTimeParameter(StringView name, double seconds) noexcept {
    return StoreArgument(name, FiniteArgument(seconds, &SoundValue::Time));
}

Result<void> AudioComponent::SetStringParameter(StringView name, StringView text) noexcept {
    return StoreOwned(name, &engine_audio_detail::MakeGraphString, text);
}

Result<void> AudioComponent::SetClipParameter(StringView name, const SoundClip* clip) noexcept {
    return StoreOwned(name, &engine_audio_detail::MakeGraphClip, clip);
}

Result<void> AudioComponent::SetWaveTableParameter(StringView name,
                                                   Span<const float> samples) noexcept {
    return StoreOwned(name, &engine_audio_detail::MakeGraphWaveTable, samples);
}

Result<void> AudioComponent::SetWaveTableBankParameter(StringView name,
                                                       const WaveTableBank* bank) noexcept {
    return StoreOwned(name, &engine_audio_detail::MakeGraphBank, bank);
}

Result<void> AudioComponent::SetFloatArrayParameter(StringView name,
                                                    Span<const float> values) noexcept {
    return StoreOwned(name, &engine_audio_detail::MakeGraphFloats, values);
}

Result<void> AudioComponent::SetIntArrayParameter(StringView name,
                                                  Span<const int32> values) noexcept {
    return StoreOwned(name, &engine_audio_detail::MakeGraphInts, values);
}

Result<void> AudioComponent::SetBoolArrayParameter(StringView name,
                                                   Span<const bool> values) noexcept {
    return StoreOwned(name, &engine_audio_detail::MakeGraphBools, values);
}

Result<void> AudioComponent::SetTimeArrayParameter(StringView name,
                                                   Span<const double> seconds) noexcept {
    return StoreOwned(name, &engine_audio_detail::MakeGraphTimes, seconds);
}

Result<void> AudioComponent::SetStringArrayParameter(StringView name,
                                                     Span<const StringView> texts) noexcept {
    return StoreOwned(name, &engine_audio_detail::MakeGraphStrings, texts);
}

Result<void> AudioComponent::SetClipArrayParameter(StringView name,
                                                   Span<const SoundClip* const> clips) noexcept {
    return StoreOwned(name, &engine_audio_detail::MakeGraphClips, clips);
}

Result<void>
AudioComponent::SetWaveTableBankArrayParameter(StringView name,
                                               Span<const WaveTableBank* const> banks) noexcept {
    return StoreOwned(name, &engine_audio_detail::MakeGraphBanks, banks);
}

Result<void> AudioComponent::TriggerParameter(StringView name) noexcept {
    if (name.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return UpdatesPlayingParameters() && PlaysGraph()
               ? Subsystem()->TriggerParameter(playback_, name)
               : Result<void>::Success();
}

bool AudioComponent::PlaysGraph() const noexcept {
    return sound_.IsValid() && sound_.Get()->generator &&
           sound_.Get()->generator.Get()->AsSoundGraph() != nullptr;
}

bool AudioComponent::UpdatesPlayingParameters() const noexcept {
    return !disableParameterUpdatesWhilePlaying && HasActivePlayback();
}

Result<void> AudioComponent::SendParameter(StringView name,
                                           const SoundGraphArgument& argument) noexcept {
    AudioWorldSubsystem* audio = Subsystem();
    return audio != nullptr && PlaysGraph() ? audio->SetParameterValue(playback_, name, argument)
                                            : Result<void>::Success();
}

void AudioComponent::SendParameters() noexcept {
    parametersChanged_ = false;
    AudioWorldSubsystem* audio = Subsystem();
    AudioEngineSubsystem* engine = audio != nullptr ? audio->EngineAudio() : nullptr;
    if (engine == nullptr || !PlaysGraph()) {
        return;
    }

    const auto send = [this](StringView name, const Result<SoundGraphArgument>& value) noexcept {
        auto sent =
            value ? SendParameter(name, value.Value()) : Result<void>::Failure(value.Error());
        if (!sent) {
            Log::Warning(LogEngineAudio,
                         "Audio component #{Slot} could not set the graph parameter '{Name}' "
                         "({Error})",
                         Handle().slot, name, ErrorCodeName(sent.Error()));
        }
    };
    uint32 asset = 0;
    for (usize index = 0; index < parameters_.Size(); ++index) {
        if (!IsUsed(parameters_.View(), index)) {
            continue;
        }

        // 코드 값이 이겨도 에셋 자리는 센다.
        const Result<SoundGraphArgument> value =
            MakeSavedParameter(engine->SharedValueAllocator(), parameters_[index], asset);
        bool replaced = false;
        for (const ComponentGraphParameter& entry : codeParameters_) {
            replaced = replaced || entry.name.View() == parameters_[index].name.View();
        }

        if (!replaced) {
            send(parameters_[index].name.View(), value);
        }
    }

    for (const ComponentGraphParameter& entry : codeParameters_) {
        send(entry.name.View(), Result<SoundGraphArgument>::Success(entry.argument));
    }
}

Result<SoundGraphArgument> AudioComponent::MakeSavedParameter(Allocator& allocator,
                                                              const SoundGraphParameter& parameter,
                                                              uint32& asset) const noexcept {
    namespace detail = engine_audio_detail;
    using Made = Result<SoundGraphArgument>;
    switch (parameter.type) {
    case SoundGraphParameterType::Float:
        return FiniteArgument(parameter.floatValue, &SoundValue::Float);
    case SoundGraphParameterType::Int:
        return ScalarArgument(SoundValue::Int(parameter.intValue));
    case SoundGraphParameterType::Bool:
        return ScalarArgument(SoundValue::Bool(parameter.boolValue));
    case SoundGraphParameterType::Time:
        return FiniteArgument(parameter.timeValue, &SoundValue::Time);
    case SoundGraphParameterType::String:
        return OwnedArgument(detail::MakeGraphString(allocator, parameter.stringValue.View()));
    case SoundGraphParameterType::FloatArray:
        return OwnedArgument(detail::MakeGraphFloats(allocator, parameter.floatArray.View()));
    case SoundGraphParameterType::IntArray:
        return OwnedArgument(detail::MakeGraphInts(allocator, parameter.intArray.View()));
    case SoundGraphParameterType::BoolArray:
        return OwnedArgument(detail::MakeGraphBools(allocator, parameter.boolArray.View()));
    case SoundGraphParameterType::TimeArray:
        return OwnedArgument(detail::MakeGraphTimes(allocator, parameter.timeArray.View()));
    case SoundGraphParameterType::StringArray: {
        Array<StringView> texts(allocator);
        for (const String& text : parameter.stringArray) {
            if (auto added = texts.TryPushBack(text.View()); !added) {
                return Made::Failure(added.Error());
            }
        }

        return OwnedArgument(detail::MakeGraphStrings(allocator, texts.View()));
    }
    case SoundGraphParameterType::Clip:
    case SoundGraphParameterType::WaveTableBank:
    case SoundGraphParameterType::ClipArray:
    case SoundGraphParameterType::WaveTableBankArray:
        break;
    }

    // 에셋 값이다. 로드하지 못한 자리와 상한을 넘은 자리는 빈 값이다.
    Array<soundgraph::SoundGraphClip> clips(allocator);
    Array<WaveTableBankRef> banks(allocator);
    Result<void> gathered = Result<void>::Success();
    const auto loaded = [&](const AssetId& id) noexcept -> const ComponentGraphAsset* {
        if (id.IsNull()) {
            return nullptr;
        }

        const uint32 index = asset++;
        return index < parameterAssets_.Size() ? &parameterAssets_[index] : nullptr;
    };
    VisitAssets(
        parameter,
        [&](const SoftObjectRef<SoundClip>& entry) noexcept {
            const ComponentGraphAsset* found = loaded(entry.asset);
            auto added =
                clips.TryPushBack(found != nullptr ? found->clip : soundgraph::SoundGraphClip{});
            if (gathered && !added) {
                gathered = Move(added);
            }
        },
        [&](const SoftObjectRef<WaveTableBank>& entry) noexcept {
            const ComponentGraphAsset* found = loaded(entry.asset);
            auto added = banks.TryPushBack(found != nullptr ? found->bank : WaveTableBankRef{});
            if (gathered && !added) {
                gathered = Move(added);
            }
        });
    if (!gathered) {
        return Made::Failure(gathered.Error());
    }

    switch (parameter.type) {
    case SoundGraphParameterType::Clip:
        return OwnedArgument(SoundGraphParameterValue::MakeClip(allocator, Move(clips[0])));
    case SoundGraphParameterType::WaveTableBank:
        return OwnedArgument(
            SoundGraphParameterValue::MakeWaveTableBank(allocator, Move(banks[0])));
    case SoundGraphParameterType::ClipArray:
        return OwnedArgument(SoundGraphParameterValue::MakeClipArray(allocator, clips.View()));
    default:
        return OwnedArgument(
            SoundGraphParameterValue::MakeWaveTableBankArray(allocator, banks.View()));
    }
}

bool AudioComponent::AreParametersLoading() const noexcept {
    for (uint32 index = 0; index < parameterAssets_.Size(); ++index) {
        if (IsAudioAssetLoading(*this, ParameterSlotFirst + index)) {
            return true;
        }
    }

    return false;
}

bool AudioComponent::KeepsParameterAssets() const noexcept {
    uint32 total = 0;
    bool same = true;
    VisitUsedAssets(parameters_.View(), [&](const auto& entry) noexcept {
        const uint32 index = total++;
        if (index < ParameterSlotCount) {
            same = same && index < parameterAssets_.Size() &&
                   parameterAssets_[index].asset == entry.asset &&
                   parameterAssets_[index].isBank == IsBank(entry);
        }
    });
    return same && parameterAssets_.Size() == math::Min(total, ParameterSlotCount);
}

void AudioComponent::RequestParameters() noexcept {
    uint32 total = 0;
    bool stored = true;
    VisitUsedAssets(parameters_.View(), [&](const auto& entry) noexcept {
        const uint32 index = total++;
        if (index >= ParameterSlotCount || !stored) {
            return;
        }

        ComponentGraphAsset asset;
        asset.asset = entry.asset;
        asset.isBank = IsBank(entry);
        stored = parameterAssets_.TryPushBack(Move(asset)).IsOk();
        if (stored) {
            RequestAudioAsset(*this, ParameterSlotFirst + index, entry,
                              IsBank(entry) ? &OnParameterBankReady : &OnParameterClipReady);
        }
    });
    if (total > ParameterSlotCount) {
        Log::Warning(LogEngineAudio,
                     "Audio component #{Slot} lists {Count} graph parameter assets; only the first "
                     "{Limit} are used",
                     Handle().slot, total, ParameterSlotCount);
    }

    if (!stored) {
        Log::Warning(LogEngineAudio,
                     "Audio component #{Slot} could not load all graph parameter assets ({Error})",
                     Handle().slot, ErrorCodeName(ErrorCode::OutOfMemory));
    }
}

void AudioComponent::DropParameterAssets() noexcept {
    for (uint32 index = 0; index < parameterAssets_.Size(); ++index) {
        ReleaseAudioAsset(*this, ParameterSlotFirst + index);
    }

    parameterAssets_.Clear();
}

void AudioComponent::RestartParameterLoad() noexcept {
    // 값만 바뀌었으면 로드한 에셋을 그대로 쓴다.
    if (!IsRegistered()) {
        DropParameterAssets();
    } else if (!KeepsParameterAssets()) {
        DropParameterAssets();
        RequestParameters();
    }

    parametersChanged_ = true;
    SendChangedParameters();
    PlayAfterLoad();
}

void AudioComponent::SendChangedParameters() noexcept {
    if (!parametersChanged_ || AreParametersLoading()) {
        return;
    }

    parametersChanged_ = false;
    if (UpdatesPlayingParameters()) {
        SendParameters();
    }
}

void AudioComponent::ApplyLoadedParameterClip(const ComponentAssetReady& ready,
                                              soundgraph::SoundGraphClip clip) noexcept {
    const uint32 index = ready.slot - ParameterSlotFirst;
    if (index < parameterAssets_.Size() && parameterAssets_[index].asset == ready.asset) {
        parameterAssets_[index].clip = Move(clip);
    }

    SendChangedParameters();
}

void AudioComponent::ApplyLoadedParameterBank(const ComponentAssetReady& ready,
                                              WaveTableBankRef bank) noexcept {
    const uint32 index = ready.slot - ParameterSlotFirst;
    if (index < parameterAssets_.Size() && parameterAssets_[index].asset == ready.asset) {
        parameterAssets_[index].bank = Move(bank);
    }

    SendChangedParameters();
}

} // namespace rocks
