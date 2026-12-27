#include "AudioModulationSystem.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>

// 제어 쪽 모듈레이션 갱신이다(Docs/Design/AudioSystem 3.53.3·3.53.5·3.53.6절 AU10b3).
namespace rocks::engine_audio_detail {

namespace {

inline constexpr LogCategory LogAudioModulation{"AudioModulation"};

// 믹스 단계가 목표에 닿았는지 보는 허용 오차다(UE FMath::IsNearlyEqual 기본 — SMALL_NUMBER).
constexpr float ModulationStageEpsilon = 1e-8f;
// 표 가득 Warning을 다시 낼 수 있는 점유율(9/10 아래)이다.
constexpr uint32 FullWarningResetNumerator = 9;
constexpr uint32 FullWarningResetDenominator = 10;

float ClampUnit(float value) noexcept {
    return math::Clamp(value, 0.0f, 1.0f);
}

bool IsGeneratorKind(ControlModulatorKind kind) noexcept {
    return kind == ControlModulatorKind::Lfo || kind == ControlModulatorKind::AdEnvelope ||
           kind == ControlModulatorKind::EnvelopeFollower;
}

} // namespace

ModulationSystem::ModulationSystem(Allocator& allocator) noexcept
    : entries_(allocator), mixes_(allocator), ended_(allocator), captures_(allocator) {
}

Result<void> ModulationSystem::Initialize(uint32 sampleRate) noexcept {
    sampleRate_ = sampleRate;
    if (!entries_.TryResize(MaxControlModulators) ||
        !mixes_.TryResize(MaxControlMixes + MaxGlobalBusValues) ||
        !ended_.TryReserve(MaxControlMixes + MaxGlobalBusValues) ||
        !captures_.TryReserve(MaxMixCaptures)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<void>::Success();
}

uint32 ModulationSystem::FindEntry(uint64 key) const noexcept {
    for (uint32 index = 0; index < entries_.Size(); ++index) {
        if (entries_[index].refs != 0 && entries_[index].key == key) {
            return index;
        }
    }

    return InvalidModulatorEntry;
}

void ModulationSystem::NoteDropped(const char* what) noexcept {
    ++dropped_;
    if (!warnedFull_) {
        warnedFull_ = true;
        Log::Warning(LogAudioModulation,
                     "Modulation table is full ({Max} modulators, {Mixes} mixes); a {What} is "
                     "dropped",
                     MaxControlModulators, MaxControlMixes, StringView(what));
    }
}

void ModulationSystem::AcquireChildren(const ControlModulatorData& data, uint32* children,
                                       uint32& count) noexcept {
    count = 0;
    if (data.kind == ControlModulatorKind::Bus) {
        for (uint32 index = 0; index < data.generatorCount; ++index) {
            children[count++] = Acquire(data.generators[index]);
        }
    } else if (data.kind == ControlModulatorKind::Patch) {
        for (uint32 index = 0; index < data.inputCount; ++index) {
            children[count++] = Acquire(data.inputs[index].bus);
        }
    }
}

uint32 ModulationSystem::Acquire(const ControlModulatorRef& requested) noexcept {
    if (!requested) {
        return InvalidModulatorEntry;
    }

    // 바꿔 둔 스냅숏이 있으면 그것을 쓴다(재생마다 새로 만드는 스냅숏이 되돌리지 않게).
    const ControlModulatorRef* overridden = FindOverride(requested->key);
    const ControlModulatorRef& modulator = overridden != nullptr ? *overridden : requested;
    const uint32 found = FindEntry(modulator->key);
    if (found != InvalidModulatorEntry) {
        ++entries_[found].refs;
        // 같은 키의 더 새 설정이면 상태를 두고 바꾼다(더 옛 설정은 무시 — 3.53.5절).
        if (modulator->serial > entries_[found].data->serial) {
            ReplaceData(found, modulator);
        }

        return found;
    }

    uint32 free = InvalidModulatorEntry;
    for (uint32 index = 0; index < entries_.Size(); ++index) {
        if (entries_[index].refs == 0) {
            free = index;
            break;
        }
    }

    if (free == InvalidModulatorEntry) {
        NoteDropped("modulator");
        return InvalidModulatorEntry;
    }

    Entry& entry = entries_[free];
    entry = Entry{};
    entry.key = modulator->key;
    entry.data = modulator;
    entry.refs = 1;
    ++liveEntries_;
    // 첫 값(갱신 전): 생성기 1(UE 초기값), 버스 기본값, patch 출력 기본값.
    if (modulator->kind == ControlModulatorKind::Lfo) {
        audio::ResetControlLfo(entry.lfo, modulator->key);
    } else if (modulator->kind == ControlModulatorKind::Bus) {
        entry.value = ClampUnit(modulator->parameter.defaultNormalized);
    } else if (modulator->kind == ControlModulatorKind::Patch) {
        entry.value = modulator->parameter.defaultNormalized;
    } else if (modulator->kind == ControlModulatorKind::EnvelopeFollower) {
        // 버스 값이 오기 전은 0(invert면 1)이다(UE SoundModulationEnvelopeFollower.cpp:66–69).
        entry.value = modulator->follower.invert ? 1.0f : 0.0f;
        entry.follower = AcquireFollower(*modulator);
    }

    uint32 children[MaxEntryChildren] = {};
    uint32 count = 0;
    AcquireChildren(*modulator, children, count);
    // 하위 Acquire가 표를 다시 훑었어도 칸 색인은 그대로다(배열을 키우지 않는다).
    Entry& filled = entries_[free];
    filled.childCount = count;
    for (uint32 index = 0; index < count; ++index) {
        filled.children[index] = children[index];
    }

    return free;
}

void ModulationSystem::ReplaceData(uint32 index, const ControlModulatorRef& modulator) noexcept {
    uint32 children[MaxEntryChildren] = {};
    uint32 count = 0;
    // 새 하위 참조를 먼저 잡고 옛 것을 놓는다(같은 하위가 0을 거쳐 사라지지 않게).
    AcquireChildren(*modulator, children, count);
    Entry& entry = entries_[index];
    const uint32 oldCount = entry.childCount;
    uint32 oldChildren[MaxEntryChildren] = {};
    for (uint32 child = 0; child < oldCount; ++child) {
        oldChildren[child] = entry.children[child];
    }

    // envelope follower는 믹서 칸을 envelope을 이은 채 고친다. 새 버스를 잡지 못하면 옛 버스를 계속
    // 듣는다(hook이 Warning을 남긴다). 버스를 떼거나 새로 달 때만 칸을 놓거나 잡는다.
    if (modulator->kind == ControlModulatorKind::EnvelopeFollower) {
        if (entry.follower == InvalidModulatorEntry) {
            entry.follower = AcquireFollower(*modulator);
        } else if (modulator->follower.bus.IsValid()) {
            UpdateFollower(entry.follower, *modulator);
        } else {
            ReleaseFollower(entry.follower);
            entry.follower = InvalidModulatorEntry;
        }
    }

    const bool loopingChanged = modulator->kind == ControlModulatorKind::Lfo &&
                                entry.data->lfo.looping != modulator->lfo.looping;
    // bypass는 값이 같아도 대상을 바꾼다. 나머지는 값이 바뀔 때 Update가 올린다.
    if (entry.data->bypass != modulator->bypass) {
        ++valuesVersion_;
    }

    entry.data = modulator;
    entry.childCount = count;
    for (uint32 child = 0; child < count; ++child) {
        entry.children[child] = children[child];
    }

    // LFO는 looping이 바뀔 때만 위상을 처음으로 되돌린다(UE UpdateGenerator).
    if (loopingChanged) {
        audio::ResetControlLfo(entry.lfo, entry.key);
    }

    entry.warnedNonFinite = false;
    entry.announced = false;
    for (uint32 child = 0; child < oldCount; ++child) {
        Release(oldChildren[child]);
    }
}

ControlModulatorRef* ModulationSystem::FindOverride(uint64 key) noexcept {
    for (uint32 index = 0; index < overrideCount_; ++index) {
        if (overrides_[index]->key == key) {
            return &overrides_[index];
        }
    }

    return nullptr;
}

void ModulationSystem::UpdateModulator(const ControlModulatorRef& modulator) noexcept {
    // 쓰는 곳이 없으면 할 일이 없다(UE UpdateModulator). 바꿔 둔 스냅숏이 있으면 그것이 이긴다.
    if (!modulator || FindOverride(modulator->key) != nullptr) {
        return;
    }

    const uint32 index = FindEntry(modulator->key);
    if (index != InvalidModulatorEntry && modulator->serial > entries_[index].data->serial) {
        ReplaceData(index, modulator);
    }
}

void ModulationSystem::OverrideModulator(const ControlModulatorRef& modulator) noexcept {
    if (!modulator) {
        return;
    }

    ControlModulatorRef* slot = FindOverride(modulator->key);
    if (slot == nullptr) {
        // 게임 쪽이 같은 상한으로 먼저 거른다.
        if (overrideCount_ >= MaxModulatorOverrides) {
            return;
        }

        slot = &overrides_[overrideCount_++];
    }

    *slot = modulator;
    // 도는 칸은 생성 번호와 상관없이 바꾼다(재생이 만든 스냅숏이 더 새것일 수 있다).
    const uint32 index = FindEntry(modulator->key);
    if (index != InvalidModulatorEntry) {
        ReplaceData(index, modulator);
    }
}

void ModulationSystem::ClearOverride(uint64 key) noexcept {
    ControlModulatorRef* slot = FindOverride(key);
    if (slot == nullptr) {
        return;
    }

    ControlModulatorRef& last = overrides_[--overrideCount_];
    if (slot != &last) {
        *slot = Move(last);
    }

    last = ControlModulatorRef{};
}

void ModulationSystem::Release(uint32 index) noexcept {
    if (index >= entries_.Size() || entries_[index].refs == 0) {
        return;
    }

    Entry& entry = entries_[index];
    if (--entry.refs != 0) {
        return;
    }

    uint32 children[MaxEntryChildren] = {};
    const uint32 count = entry.childCount;
    for (uint32 child = 0; child < count; ++child) {
        children[child] = entry.children[child];
    }

    ReleaseFollower(entry.follower);
    entries_[index] = Entry{};
    --liveEntries_;
    // 가득에서 충분히 벗어난 뒤에만 다시 경고한다(가득·여유를 오가며 묶음마다 반복하지 않게).
    if (warnedFull_ && liveEntries_ * FullWarningResetDenominator <
                           MaxControlModulators * FullWarningResetNumerator) {
        warnedFull_ = false;
    }
    for (uint32 child = 0; child < count; ++child) {
        Release(children[child]);
    }
}

bool ModulationSystem::Readable(uint32 index) const noexcept {
    return index < entries_.Size() && entries_[index].refs != 0 && !entries_[index].data->bypass;
}

float ModulationSystem::ValueOf(uint32 index) const noexcept {
    return index < entries_.Size() && entries_[index].refs != 0 ? entries_[index].value : 1.0f;
}

float ModulationSystem::BusDefault(uint32 index) const noexcept {
    return index < entries_.Size() && entries_[index].refs != 0
               ? ClampUnit(entries_[index].data->parameter.defaultNormalized)
               : 1.0f;
}

float ModulationSystem::BusStartValue(uint32 index) const noexcept {
    // 새 단계는 매개변수 기본값(자르지 않음)에서 시작한다(UE SoundControlBusMixProxy.cpp:38).
    return index < entries_.Size() && entries_[index].refs != 0
               ? entries_[index].data->parameter.defaultNormalized
               : 1.0f;
}

float ModulationSystem::EvaluateDestination(const audio::ControlParameterValues& parameter,
                                            float baseUnit, const uint32* entries,
                                            uint32 count) const noexcept {
    float value = parameter.defaultNormalized;
    for (uint32 index = 0; index < count; ++index) {
        // bypass·없는 모듈레이터는 건너뛴다(UE는 1.0으로 섞는다 — 07장).
        if (Readable(entries[index])) {
            value = audio::MixControlValues(parameter.kind, value, entries_[entries[index]].value);
        }
    }

    return audio::MixControlValues(parameter.kind, value,
                                   audio::ControlUnitToNormalized(parameter, baseUnit));
}

ModulationSystem::Mix* ModulationSystem::FindMix(uint64 key, bool global) noexcept {
    for (Mix& mix : mixes_) {
        if (mix.live && mix.global == global && mix.key == key) {
            return &mix;
        }
    }

    return nullptr;
}

ModulationSystem::Mix* ModulationSystem::AllocateMix() noexcept {
    for (Mix& mix : mixes_) {
        if (!mix.live) {
            mix = Mix{};
            mix.live = true;
            return &mix;
        }
    }

    NoteDropped("mix");
    return nullptr;
}

void ModulationSystem::SetMixData(Mix& mix, const ControlMixRef& source) noexcept {
    const ControlMixData& data = *source;
    // 자산 단계로 다시 짓는다: 남는 버스는 현재 값을 두고(튐 없음), 새 버스는 매개변수 기본값에서
    // attack으로, 빠진 버스는 바로 뺀다(UE FModulatorBusMixProxy::SetMixData — release 없음).
    MixStage next[MaxControlMixStages];
    uint32 nextCount = 0;
    for (uint32 index = 0; index < data.stageCount; ++index) {
        const ControlMixStageValue& stage = data.stages[index];
        MixStage& out = next[nextCount];
        out.busKey = stage.bus->key;
        out.assetTarget = stage.value;
        float start = 0.0f;
        bool kept = false;
        for (uint32 old = 0; old < mix.stageCount; ++old) {
            if (mix.stages[old].busKey == out.busKey &&
                mix.stages[old].bus != InvalidModulatorEntry) {
                out.bus = mix.stages[old].bus;
                mix.stages[old].bus = InvalidModulatorEntry;
                start = mix.stages[old].value.Current();
                kept = true;
                // 더 새 버스 스냅숏이면 칸 설정을 바꾼다(참조 하나를 잡았다가 놓는다 — 수는
                // 그대로).
                Release(Acquire(stage.bus));
                break;
            }
        }

        if (!kept) {
            out.bus = Acquire(stage.bus);
            if (out.bus == InvalidModulatorEntry) {
                continue;
            }

            start = BusStartValue(out.bus);
        }

        out.value.Reset(start, stage.attackSeconds, stage.releaseSeconds);
        out.value.target = stage.value;
        ++nextCount;
    }

    for (uint32 old = 0; old < mix.stageCount; ++old) {
        Release(mix.stages[old].bus);
    }

    mix.stageCount = nextCount;
    for (uint32 index = 0; index < nextCount; ++index) {
        mix.stages[index] = next[index];
    }

    mix.durationSeconds = data.durationSeconds;
    mix.retrigger = data.retriggerOnActivation;
    mix.data = source;
}

void ModulationSystem::EnableMix(Mix& mix) noexcept {
    // UE FModulatorBusMixProxy::SetEnabled: Stopping이면 되살리고, duration을 다시 세고,
    // retrigger면 모든 단계를 버스 기본값에서 attack으로 다시 시작한다.
    mix.status = MixStatus::Enabled;
    if (mix.durationSeconds >= 0.0f) {
        mix.remainingSeconds = mix.durationSeconds;
    }

    for (uint32 index = 0; index < mix.stageCount; ++index) {
        MixStage& stage = mix.stages[index];
        stage.finished = false;
        if (mix.retrigger) {
            stage.value.Reset(BusDefault(stage.bus), stage.value.attackSeconds,
                              stage.value.releaseSeconds);
            stage.value.target = stage.assetTarget;
        }
    }
}

void ModulationSystem::RemoveMix(Mix& mix, bool notify) noexcept {
    for (uint32 index = 0; index < mix.stageCount; ++index) {
        Release(mix.stages[index].bus);
    }

    if (notify && !mix.global && ended_.Size() < ended_.Capacity()) {
        (void)ended_.TryPushBack(ModulationMixEnded{mix.key, mix.activation});
    }

    mix = Mix{};
}

void ModulationSystem::ActivateMix(const ControlMixRef& data, uint64 activation) noexcept {
    if (!data) {
        return;
    }

    Mix* mix = FindMix(data->key, false);
    if (mix == nullptr) {
        mix = AllocateMix();
        if (mix == nullptr) {
            // 버려진 활성화도 끝 통지로 돌려보낸다(게임 표가 영구히 참으로 남지 않게).
            if (ended_.Size() < ended_.Capacity()) {
                (void)ended_.TryPushBack(ModulationMixEnded{data->key, activation});
            }

            return;
        }

        mix->key = data->key;
    }

    mix->activation = activation;
    SetMixData(*mix, data);
    EnableMix(*mix);
}

void ModulationSystem::StopMix(Mix& mix) noexcept {
    // Enabled만 Stopping으로 간다(UE SetStopping).
    if (mix.status == MixStatus::Enabled) {
        mix.status = MixStatus::Stopping;
    }
}

void ModulationSystem::SetGlobalBusValue(const ControlModulatorRef& bus, float value,
                                         float fadeSeconds) noexcept {
    if (!bus || bus->kind != ControlModulatorKind::Bus) {
        return;
    }

    Mix* mix = FindMix(bus->key, true);
    if (mix != nullptr && mix->stageCount == 1) {
        // 이미 있으면 목표를 바꾸고 Override fade다(UE UpdateMix(obj, fade)). 해제 중이면 되살린다.
        mix->status = MixStatus::Enabled;
        MixStage& stage = mix->stages[0];
        stage.finished = false;
        stage.assetTarget = value;
        stage.value.target = value;
        stage.value.SetFade(audio::ControlFade::Override, fadeSeconds);
        return;
    }

    mix = AllocateMix();
    if (mix == nullptr) {
        return;
    }

    mix->global = true;
    mix->key = bus->key;
    MixStage& stage = mix->stages[0];
    stage.bus = Acquire(bus);
    if (stage.bus == InvalidModulatorEntry) {
        *mix = Mix{};
        return;
    }

    // 첫 호출: attack = fade(≥ 0) 아니면 0.1 s(UE SetGlobalBusMixValue).
    stage.busKey = bus->key;
    stage.assetTarget = value;
    stage.value.Reset(BusStartValue(stage.bus),
                      fadeSeconds >= 0.0f ? fadeSeconds : DefaultControlMixFadeSeconds,
                      DefaultControlMixFadeSeconds);
    stage.value.target = value;
    mix->stageCount = 1;
    mix->status = MixStatus::Enabled;
}

void ModulationSystem::ClearGlobalBusValue(Mix& mix, float fadeSeconds) noexcept {
    // 준 fade로 release한다(UE는 자산 ReleaseTime만 고치고 옛 release로 끈다 — 07장). 음수면 단계의
    // release를 그대로 쓴다.
    if (fadeSeconds >= 0.0f) {
        for (uint32 index = 0; index < mix.stageCount; ++index) {
            mix.stages[index].value.releaseSeconds = fadeSeconds;
        }
    }

    StopMix(mix);
}

void ModulationSystem::ApplyStages(const ModulationCommand& command) noexcept {
    Mix* mix = FindMix(command.key, false);
    if (mix == nullptr) {
        return;
    }

    for (uint32 index = 0; index < command.stageCount; ++index) {
        const ModulationStageUpdate& update = command.stages[index];
        MixStage* stage = nullptr;
        for (uint32 existing = 0; existing < mix->stageCount; ++existing) {
            if (mix->stages[existing].busKey == update.busKey) {
                stage = &mix->stages[existing];
                break;
            }
        }

        if (stage == nullptr) {
            // UE도 믹스에 없는 버스는 Warning과 함께 무시한다.
            Log::Warning(
                LogAudioModulation,
                "Control mix stage update names a bus that the active mix does not have; it "
                "is ignored");
            continue;
        }

        stage->value.target = update.value;
        stage->value.attackSeconds = update.attackSeconds;
        stage->value.releaseSeconds = update.releaseSeconds;
        stage->value.SetFade(audio::ControlFade::Override, command.fadeSeconds);
    }

    if (command.hasDuration && command.durationSeconds >= 0.0f) {
        mix->durationSeconds = command.durationSeconds;
        mix->remainingSeconds = command.durationSeconds;
    }
}

void ModulationSystem::ApplyFilter(const ModulationCommand& command) noexcept {
    Mix* mix = FindMix(command.key, false);
    if (mix == nullptr) {
        return;
    }

    const StringView pattern(command.address, command.addressBytes);
    for (uint32 index = 0; index < mix->stageCount; ++index) {
        MixStage& stage = mix->stages[index];
        if (stage.bus == InvalidModulatorEntry) {
            continue;
        }

        const ControlModulatorData& bus = *entries_[stage.bus].data;
        // 조건을 모두 만족해야 한다(UE UpdateMixByFilter). 빈 address는 빈 패턴만 맞는다(3.53.2절).
        const bool addressMatch =
            pattern.IsEmpty() ||
            (bus.addressBytes != 0 && audio::MatchControlAddress(pattern, bus.Address()));
        const bool parameterMatch =
            command.parameterKey == 0 || bus.parameterKey == command.parameterKey;
        // 매개변수가 없는 버스는 클래스 조건에 맞지 않는다(UE ParamClassId INDEX_NONE).
        const bool kindMatch =
            !command.hasParameterKind ||
            (bus.parameterKey != 0 && bus.parameter.kind == command.parameterKind);
        if (!addressMatch || !parameterMatch || !kindMatch) {
            continue;
        }

        stage.value.target = command.value;
        stage.value.SetFade(audio::ControlFade::Override, command.fadeSeconds);
    }
}

void ModulationSystem::CaptureMix(const ModulationCommand& command) noexcept {
    ModulationMixCapture capture;
    capture.request = command.activation;
    const Mix* mix = command.mix ? FindMix(command.mix->key, false) : nullptr;
    if (mix != nullptr && mix->status == MixStatus::Enabled) {
        capture.active = true;
        for (uint32 index = 0; index < mix->stageCount; ++index) {
            const MixStage& stage = mix->stages[index];
            if (stage.bus != InvalidModulatorEntry) {
                capture.stages[capture.stageCount++] = {.bus = entries_[stage.bus].data->asset,
                                                        .value = stage.value.target,
                                                        .attackSeconds = stage.value.attackSeconds,
                                                        .releaseSeconds =
                                                            stage.value.releaseSeconds};
            }
        }
    }

    // 게임 쪽이 기다리는 수를 MaxMixCaptures로 묶으므로 자리가 모자라지 않는다.
    const bool kept = captures_.TryPushBack(capture).IsOk();
    ROCKS_ASSERT(kept);
    (void)kept;
}

void ModulationSystem::Retain(const ControlModulatorRef& modulator) noexcept {
    if (!modulator) {
        return;
    }

    Retained* free = nullptr;
    for (Retained& retained : retained_) {
        if (retained.count != 0 && retained.key == modulator->key) {
            ++retained.count;
            // 새 설정이면 칸도 바꾼다(참조 하나를 더 잡았다가 놓는다).
            const uint32 entry = Acquire(modulator);
            Release(entry);
            return;
        }

        if (retained.count == 0 && free == nullptr) {
            free = &retained;
        }
    }

    if (free == nullptr) {
        NoteDropped("retained modulator");
        return;
    }

    const uint32 entry = Acquire(modulator);
    if (entry == InvalidModulatorEntry) {
        return;
    }

    free->key = modulator->key;
    free->entry = entry;
    free->count = 1;
}

void ModulationSystem::ReleaseRetained(uint64 key) noexcept {
    for (Retained& retained : retained_) {
        if (retained.count != 0 && retained.key == key) {
            if (--retained.count == 0) {
                Release(retained.entry);
                retained = Retained{};
            }

            return;
        }
    }
}

void ModulationSystem::Apply(const ModulationCommand& command) noexcept {
    switch (command.type) {
    case ModulationCommandType::ActivateMix:
        ActivateMix(command.mix, command.activation);
        break;
    case ModulationCommandType::DeactivateMix:
        if (Mix* mix = FindMix(command.key, false); mix != nullptr) {
            StopMix(*mix);
        }

        break;
    case ModulationCommandType::DeactivateAllMixes:
        // 전역 값 믹스를 먼저 지우고 모두 끈다(UE DeactivateAllBusMixes).
        for (Mix& mix : mixes_) {
            if (mix.live) {
                StopMix(mix);
            }
        }

        break;
    case ModulationCommandType::SoloMix:
        for (Mix& mix : mixes_) {
            if (mix.live && (mix.global || !command.mix || mix.key != command.mix->key)) {
                StopMix(mix);
            }
        }

        if (command.mix && FindMix(command.mix->key, false) == nullptr) {
            ActivateMix(command.mix, command.activation);
        } else if (command.mix) {
            // 이미 켜져 있으면 그대로 둔다(UE SoloBusMix — 활성 아닐 때만 켠다). 해제 중이면
            // 되살린다.
            Mix* mix = FindMix(command.mix->key, false);
            if (mix->status == MixStatus::Stopping) {
                mix->activation = command.activation;
                SetMixData(*mix, command.mix);
                EnableMix(*mix);
            }
        }

        break;
    case ModulationCommandType::UpdateMix:
        if (command.mix) {
            Mix* mix = FindMix(command.mix->key, false);
            if (mix != nullptr && mix->status == MixStatus::Enabled) {
                SetMixData(*mix, command.mix);
                for (uint32 index = 0; index < mix->stageCount; ++index) {
                    mix->stages[index].value.SetFade(audio::ControlFade::Override,
                                                     command.fadeSeconds);
                }
            }
        }

        break;
    case ModulationCommandType::SetMixStages:
        ApplyStages(command);
        break;
    case ModulationCommandType::SetMixByFilter:
        ApplyFilter(command);
        break;
    case ModulationCommandType::SetGlobalBusValue:
        SetGlobalBusValue(command.modulator, command.value, command.fadeSeconds);
        break;
    case ModulationCommandType::ClearGlobalBusValue:
        if (Mix* mix = FindMix(command.key, true); mix != nullptr) {
            ClearGlobalBusValue(*mix, command.fadeSeconds);
        }

        break;
    case ModulationCommandType::ClearAllGlobalBusValues:
        for (Mix& mix : mixes_) {
            if (mix.live && mix.global) {
                ClearGlobalBusValue(mix, command.fadeSeconds);
            }
        }

        break;
    case ModulationCommandType::Retain:
        Retain(command.modulator);
        break;
    case ModulationCommandType::Release:
        ReleaseRetained(command.key);
        break;
    case ModulationCommandType::UpdateModulator:
        UpdateModulator(command.modulator);
        break;
    case ModulationCommandType::OverrideModulator:
        OverrideModulator(command.modulator);
        break;
    case ModulationCommandType::ClearModulatorOverride:
        ClearOverride(command.key);
        break;
    case ModulationCommandType::CaptureMix:
        CaptureMix(command);
        break;
    }
}

void ModulationSystem::MixIn(uint32 index, float value) noexcept {
    if (index >= entries_.Size() || entries_[index].refs == 0) {
        return;
    }

    Entry& entry = entries_[index];
    if (!entry.mixTouched) {
        entry.mixValue = value;
        entry.mixTouched = true;
        return;
    }

    entry.mixValue = audio::MixControlValues(entry.data->parameter.kind, entry.mixValue, value);
}

void ModulationSystem::UpdatePatch(uint32 index) noexcept {
    Entry& entry = entries_[index];
    const ControlModulatorData& data = *entry.data;
    float value = data.parameter.defaultNormalized;
    for (uint32 input = 0; input < data.inputCount && input < entry.childCount; ++input) {
        // bypass 버스는 건너뛴다(UE SoundModulationPatchProxy.cpp:104).
        const uint32 bus = entry.children[input];
        if (!Readable(bus)) {
            continue;
        }

        const ControlPatchInputValue& source = data.inputs[input];
        const float x = entries_[bus].value;
        const float shaped = source.curve == audio::ControlCurveKind::Custom
                                 ? source.custom->Evaluate(x)
                                 : audio::ApplyControlCurve(source.curve, source.scalar, x);
        if (!math::IsFinite(shaped)) {
            // 유한하지 않은 곡선 값은 그 입력만 건너뛴다(조용히 대신하지 않는다 — 3.53.3절).
            ++nonFinite_;
            if (!entry.warnedNonFinite) {
                entry.warnedNonFinite = true;
                Log::Warning(
                    LogAudioModulation,
                    "Control patch '{Name}' input {Input} produced a non-finite value; the input "
                    "is skipped",
                    data.Name(), input);
            }

            continue;
        }

        value = audio::MixControlValues(data.parameter.kind, value, shaped);
    }

    entry.value = data.parameter.clampToNormalizedRange ? ClampUnit(value) : value;
}

void ModulationSystem::Update(uint64 mixFrame) noexcept {
    double seconds = 0.0;
    if (haveLastMixFrame_ && mixFrame > lastMixFrame_ && sampleRate_ != 0) {
        seconds = static_cast<double>(mixFrame - lastMixFrame_) / static_cast<double>(sampleRate_);
    }

    lastMixFrame_ = mixFrame;
    haveLastMixFrame_ = true;
    seconds = seconds < MaxModulationStepSeconds ? seconds : MaxModulationStepSeconds;
    // 꺼지면 값을 멈춘다(대상은 마지막 값 — UE au.EnableAudioModulation 0).
    if (!settings_.enabled) {
        return;
    }

    bool changed = false;
    // 1. 생성기(bypass여도 진행 — UE ProcessModulators).
    for (Entry& entry : entries_) {
        if (entry.refs == 0) {
            continue;
        }

        const float before = entry.value;
        if (entry.data->kind == ControlModulatorKind::Lfo) {
            entry.value = audio::StepControlLfo(entry.data->lfo, entry.lfo, seconds);
        } else if (entry.data->kind == ControlModulatorKind::AdEnvelope) {
            entry.value = audio::StepControlAd(entry.data->ad, entry.ad, seconds);
        } else if (entry.data->kind == ControlModulatorKind::EnvelopeFollower) {
            // 믹서가 블록 끝에 게시한 peak(채널 최댓값)를 [0, 1]로 자르고 invert한다(UE EF
            // 187–193).
            float follower = 0.0f;
            if (entry.follower != InvalidModulatorEntry && followerHooks_.value != nullptr) {
                follower = ClampUnit(followerHooks_.value(followerHooks_.context, entry.follower));
            }

            entry.value = entry.data->follower.invert ? 1.0f - follower : follower;
        }

        changed = changed || before != entry.value;
    }

    // 2. 버스: 생성기 곱(늘 곱 — 매개변수 섞기와 무관), 믹스 값 초기화.
    for (Entry& entry : entries_) {
        if (entry.refs == 0 || entry.data->kind != ControlModulatorKind::Bus) {
            continue;
        }

        entry.mixTouched = false;
        entry.generatorValue = 1.0f;
        for (uint32 child = 0; child < entry.childCount; ++child) {
            const uint32 generator = entry.children[child];
            if (Readable(generator) && IsGeneratorKind(entries_[generator].data->kind)) {
                entry.generatorValue *= entries_[generator].value;
            }
        }
    }

    // 3. 믹스: 남은 시간, 단계 값, Stopping이면 버스 기본값으로 release, 버스에 섞기.
    for (Mix& mix : mixes_) {
        if (!mix.live) {
            continue;
        }

        if (mix.status == MixStatus::Enabled && mix.durationSeconds >= 0.0f) {
            mix.remainingSeconds -= seconds;
            if (mix.remainingSeconds <= 0.0) {
                mix.status = MixStatus::Stopping;
            }
        }

        bool allFinished = true;
        for (uint32 index = 0; index < mix.stageCount; ++index) {
            MixStage& stage = mix.stages[index];
            if (stage.bus == InvalidModulatorEntry) {
                continue;
            }

            stage.value.Update(seconds);
            const float current = stage.value.Current();
            if (mix.status == MixStatus::Stopping) {
                stage.value.target = BusDefault(stage.bus);
                stage.value.SetFade(audio::ControlFade::Release);
                stage.finished = math::Abs(current - stage.value.target) <= ModulationStageEpsilon;
            }

            allFinished = allFinished && stage.finished;
            MixIn(stage.bus, current);
        }

        // 유효 단계가 없는 믹스는 켜져 있어도 제거한다(UE bRequestStop 초깃값 — Update:236–268).
        uint32 validStages = 0;
        for (uint32 index = 0; index < mix.stageCount; ++index) {
            validStages += mix.stages[index].bus != InvalidModulatorEntry ? 1u : 0u;
        }

        if ((mix.status == MixStatus::Stopping && allFinished) || validStages == 0) {
            RemoveMix(mix, true);
        }
    }

    // 4. 버스 값 = (믹스 ⊕ 기본값) × 생성기 곱, clamp.
    for (Entry& entry : entries_) {
        if (entry.refs == 0 || entry.data->kind != ControlModulatorKind::Bus) {
            continue;
        }

        const ControlModulatorData& data = *entry.data;
        const float base = ClampUnit(data.parameter.defaultNormalized);
        float value = entry.mixTouched
                          ? audio::MixControlValues(data.parameter.kind, entry.mixValue, base)
                          : base;
        value *= entry.generatorValue;
        if (data.parameter.clampToNormalizedRange || settings_.forceClamp) {
            value = ClampUnit(value);
        }

        changed = changed || value != entry.value;
        entry.value = value;
    }

    // 5. bypass 아닌 patch.
    for (uint32 index = 0; index < entries_.Size(); ++index) {
        Entry& entry = entries_[index];
        if (entry.refs == 0 || entry.data->kind != ControlModulatorKind::Patch ||
            entry.data->bypass) {
            continue;
        }

        const float before = entry.value;
        UpdatePatch(index);
        changed = changed || before != entry.value;
    }

    if (changed) {
        ++valuesVersion_;
    }
}

void ModulationSystem::FillValues(Array<ModulationValueRecord>& out,
                                  Array<ModulationNameRecord>& names) noexcept {
    out.Clear();
    for (Entry& entry : entries_) {
        if (entry.refs == 0) {
            continue;
        }

        if (!entry.announced && names.TryPushBack(ModulationNameRecord{entry.data})) {
            entry.announced = true;
        }

        // bypass patch는 조회에서 뺀다(UE 스냅숏 — AudioModulationSystem.cpp:612–625).
        if (entry.data->kind == ControlModulatorKind::Patch && entry.data->bypass) {
            continue;
        }

        if (!out.TryPushBack(ModulationValueRecord{entry.key, entry.value})) {
            return;
        }
    }
}

void ModulationSystem::TakeMixEnded(Array<ModulationMixEnded>& out) noexcept {
    for (const ModulationMixEnded& ended : ended_) {
        (void)out.TryPushBack(ended);
    }

    ended_.Clear();
}

void ModulationSystem::TakeMixCaptures(Array<ModulationMixCapture>& out) noexcept {
    for (const ModulationMixCapture& capture : captures_) {
        const bool sent = out.TryPushBack(capture).IsOk();
        ROCKS_ASSERT(sent);
        (void)sent;
    }

    captures_.Clear();
}

void ModulationSystem::FillMixes(Array<AudioControlMixSnapshot>& out) const noexcept {
    out.Clear();
    for (const Mix& mix : mixes_) {
        if (!mix.live) {
            continue;
        }

        AudioControlMixSnapshot snapshot;
        snapshot.mix = mix.data;
        snapshot.stopping = mix.status == MixStatus::Stopping;
        if (mix.durationSeconds >= 0.0f) {
            snapshot.remainingSeconds = math::Max(mix.remainingSeconds, 0.0);
        }

        for (uint32 index = 0; index < mix.stageCount; ++index) {
            const MixStage& stage = mix.stages[index];
            if (stage.bus == InvalidModulatorEntry) {
                continue;
            }

            snapshot.stages[snapshot.stageCount++] = {.bus = entries_[stage.bus].data,
                                                      .value = stage.value.Current(),
                                                      .target = stage.value.target};
        }

        if (!out.TryPushBack(Move(snapshot))) {
            return;
        }
    }
}

uint32 ModulationSystem::AcquireFollower(const ControlModulatorData& data) noexcept {
    if (followerHooks_.acquire == nullptr || !data.follower.bus.IsValid()) {
        return InvalidModulatorEntry;
    }

    return followerHooks_.acquire(followerHooks_.context, data.follower);
}

void ModulationSystem::UpdateFollower(uint32 slot, const ControlModulatorData& data) noexcept {
    if (followerHooks_.update != nullptr) {
        followerHooks_.update(followerHooks_.context, slot, data.follower);
    }
}

void ModulationSystem::ReleaseFollower(uint32 slot) noexcept {
    if (slot != InvalidModulatorEntry && followerHooks_.release != nullptr) {
        followerHooks_.release(followerHooks_.context, slot);
    }
}

uint32 ModulationSystem::LiveModulators() const noexcept {
    return liveEntries_;
}

uint32 ModulationSystem::LiveMixes() const noexcept {
    uint32 live = 0;
    for (const Mix& mix : mixes_) {
        live += mix.live ? 1u : 0u;
    }

    return live;
}

uint32 ModulationSystem::MovingMixes() const noexcept {
    if (!settings_.enabled) {
        return 0;
    }

    uint32 moving = 0;
    for (const Mix& mix : mixes_) {
        if (!mix.live) {
            continue;
        }

        bool moves = mix.status == MixStatus::Stopping || mix.durationSeconds >= 0.0f;
        for (uint32 index = 0; index < mix.stageCount && !moves; ++index) {
            const audio::ControlMixValue& value = mix.stages[index].value;
            moves = math::Abs(value.Current() - value.target) > ModulationStageEpsilon;
        }

        moving += moves ? 1u : 0u;
    }

    return moving;
}

} // namespace rocks::engine_audio_detail
