#include "AudioModulationState.h"
#include "ControlBatch.h"

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>

// 모듈레이션 게임 쪽 API다(Docs/Design/AudioSystem 3.53.6절 AU10b3, UE UAudioModulationStatics).
// 명령을 다음 묶음에 싣고, 켜진 믹스·전역 값·살려 둔 모듈레이터 표로 상한과 IsControlMixActive를
// 답한다. 조회 값은 묶음 반환에서 받는다.
namespace rocks {

namespace {

const char* ModulatorKindLabel(ControlModulatorKind kind) noexcept {
    switch (kind) {
    case ControlModulatorKind::Bus:
        return "bus";
    case ControlModulatorKind::Lfo:
        return "lfo";
    case ControlModulatorKind::AdEnvelope:
        return "adenvelope";
    case ControlModulatorKind::EnvelopeFollower:
        return "envelopefollower";
    case ControlModulatorKind::Patch:
    default:
        return "patch";
    }
}

} // namespace

Result<void> AudioEngineSubsystem::StartModulationState() noexcept {
    if (modulation_ != nullptr) {
        return Result<void>::Success();
    }

    auto made = UniquePtr<ModulationState>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    if (!made.Value()->values.TryReserve(engine_audio_detail::MaxControlModulators) ||
        !made.Value()->names.TryReserve(engine_audio_detail::MaxControlModulators)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    modulation_ = Move(made.Value());
    return Result<void>::Success();
}

Result<void> AudioEngineSubsystem::PushModulationCommand(
    const engine_audio_detail::ModulationCommand& command) noexcept {
    if (!accepting_) {
        return Result<void>::Failure(ErrorCode::ShuttingDown);
    }

    if (control_ == nullptr || drained_ || current_ == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (auto started = StartModulationState(); !started) {
        return started;
    }

    if (current_->modulationCommands.Size() >= engine_audio_detail::MaxModulationCommandsPerBatch) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    if (auto pushed = current_->modulationCommands.TryPushBack(command); !pushed) {
        return pushed;
    }

    ++modulation_->pushedCommands;
    return Result<void>::Success();
}

Result<void> AudioEngineSubsystem::ActivateControlMix(const ControlMixRef& mix) noexcept {
    if (!mix) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto started = StartModulationState(); !started) {
        return started;
    }

    ModulationState::ActiveMix* slot = nullptr;
    for (ModulationState::ActiveMix& active : modulation_->mixes) {
        if (active.live && active.key == mix->key) {
            slot = &active;
            break;
        }

        if (!active.live && slot == nullptr) {
            slot = &active;
        }
    }

    if (slot == nullptr) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    engine_audio_detail::ModulationCommand command;
    command.type = engine_audio_detail::ModulationCommandType::ActivateMix;
    command.mix = mix;
    command.activation = modulation_->nextActivation;
    if (auto pushed = PushModulationCommand(command); !pushed) {
        return pushed;
    }

    ++modulation_->nextActivation;
    slot->live = true;
    slot->key = mix->key;
    slot->activation = command.activation;
    slot->data = mix;
    return Result<void>::Success();
}

Result<void> AudioEngineSubsystem::DeactivateControlMix(uint64 mixKey) noexcept {
    engine_audio_detail::ModulationCommand command;
    command.type = engine_audio_detail::ModulationCommandType::DeactivateMix;
    command.key = mixKey;
    if (auto pushed = PushModulationCommand(command); !pushed) {
        return pushed;
    }

    for (ModulationState::ActiveMix& active : modulation_->mixes) {
        if (active.live && active.key == mixKey) {
            active = ModulationState::ActiveMix{};
        }
    }

    return Result<void>::Success();
}

Result<void> AudioEngineSubsystem::DeactivateAllControlMixes() noexcept {
    engine_audio_detail::ModulationCommand command;
    command.type = engine_audio_detail::ModulationCommandType::DeactivateAllMixes;
    if (auto pushed = PushModulationCommand(command); !pushed) {
        return pushed;
    }

    for (ModulationState::ActiveMix& active : modulation_->mixes) {
        active = ModulationState::ActiveMix{};
    }

    for (ModulationState::GlobalValue& global : modulation_->globals) {
        global = ModulationState::GlobalValue{};
    }

    return Result<void>::Success();
}

Result<void> AudioEngineSubsystem::SoloControlMix(const ControlMixRef& mix) noexcept {
    if (!mix) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    engine_audio_detail::ModulationCommand command;
    command.type = engine_audio_detail::ModulationCommandType::SoloMix;
    command.mix = mix;
    if (auto started = StartModulationState(); !started) {
        return started;
    }

    command.activation = modulation_->nextActivation;
    if (auto pushed = PushModulationCommand(command); !pushed) {
        return pushed;
    }

    ++modulation_->nextActivation;
    // 나머지와 전역 값은 꺼진다. 이미 켜져 있으면 활성화 번호를 두고(제어 쪽도 다시 켜지 않는다),
    // 아니면 새로 든다.
    bool kept = false;
    for (ModulationState::ActiveMix& active : modulation_->mixes) {
        if (active.live && active.key == mix->key) {
            // 제어 쪽이 해제 중인 믹스를 새 번호로 되살리므로 번호를 맞춘다(끝 통지가 이 번호로
            // 온다).
            active.activation = command.activation;
            active.data = mix;
            kept = true;
            continue;
        }

        active = ModulationState::ActiveMix{};
    }

    for (ModulationState::GlobalValue& global : modulation_->globals) {
        global = ModulationState::GlobalValue{};
    }

    if (!kept) {
        ModulationState::ActiveMix& slot = modulation_->mixes[0];
        slot.live = true;
        slot.key = mix->key;
        slot.activation = command.activation;
        slot.data = mix;
    }

    return Result<void>::Success();
}

Result<void> AudioEngineSubsystem::UpdateControlMix(const ControlMixRef& mix,
                                                    float fadeSeconds) noexcept {
    if (!mix || !math::IsFinite(fadeSeconds)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    engine_audio_detail::ModulationCommand command;
    command.type = engine_audio_detail::ModulationCommandType::UpdateMix;
    command.mix = mix;
    command.fadeSeconds = fadeSeconds;
    return PushModulationCommand(command);
}

Result<void> AudioEngineSubsystem::SetControlMixStages(uint64 mixKey,
                                                       Span<const ControlMixStageValue> stages,
                                                       float fadeSeconds,
                                                       Optional<float> duration) noexcept {
    if (stages.Size() > MaxControlMixStages) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    if (!math::IsFinite(fadeSeconds) || (duration && !math::IsFinite(duration.Value()))) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    engine_audio_detail::ModulationCommand command;
    command.type = engine_audio_detail::ModulationCommandType::SetMixStages;
    command.key = mixKey;
    command.fadeSeconds = fadeSeconds;
    command.hasDuration = duration.HasValue();
    command.durationSeconds = duration ? duration.Value() : -1.0f;
    for (const ControlMixStageValue& stage : stages) {
        if (!stage.bus || stage.bus->kind != ControlModulatorKind::Bus ||
            !math::IsFinite(stage.value) || !math::IsFinite(stage.attackSeconds) ||
            !math::IsFinite(stage.releaseSeconds) || stage.attackSeconds < 0.0f ||
            stage.releaseSeconds < 0.0f) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        engine_audio_detail::ModulationStageUpdate& update = command.stages[command.stageCount++];
        update.busKey = stage.bus->key;
        update.value = stage.value;
        update.attackSeconds = stage.attackSeconds;
        update.releaseSeconds = stage.releaseSeconds;
    }

    return PushModulationCommand(command);
}

Result<void> AudioEngineSubsystem::SetControlMixByFilter(uint64 mixKey,
                                                         const ControlMixFilter& filter,
                                                         float value, float fadeSeconds) noexcept {
    if (!math::IsFinite(value) || !math::IsFinite(fadeSeconds) ||
        filter.address.ByteCount() > MaxControlAddressBytes ||
        !audio::IsValidControlAddressPattern(filter.address)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    engine_audio_detail::ModulationCommand command;
    command.type = engine_audio_detail::ModulationCommandType::SetMixByFilter;
    command.key = mixKey;
    command.value = value;
    command.fadeSeconds = fadeSeconds;
    command.parameterKey = filter.parameterKey;
    command.hasParameterKind = filter.parameterKind.HasValue();
    if (filter.parameterKind) {
        command.parameterKind = filter.parameterKind.Value();
    }

    for (usize index = 0; index < filter.address.ByteCount(); ++index) {
        command.address[index] = filter.address.Data()[index];
    }

    command.addressBytes = static_cast<uint32>(filter.address.ByteCount());
    return PushModulationCommand(command);
}

Result<void> AudioEngineSubsystem::SetGlobalControlBusValue(const ControlModulatorRef& bus,
                                                            float value,
                                                            float fadeSeconds) noexcept {
    if (!bus || bus->kind != ControlModulatorKind::Bus || !math::IsFinite(value) ||
        !math::IsFinite(fadeSeconds)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto started = StartModulationState(); !started) {
        return started;
    }

    ModulationState::GlobalValue* slot = nullptr;
    for (ModulationState::GlobalValue& global : modulation_->globals) {
        if (global.live && global.busKey == bus->key) {
            slot = &global;
            break;
        }

        if (!global.live && slot == nullptr) {
            slot = &global;
        }
    }

    if (slot == nullptr) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    engine_audio_detail::ModulationCommand command;
    command.type = engine_audio_detail::ModulationCommandType::SetGlobalBusValue;
    command.modulator = bus;
    command.value = value;
    command.fadeSeconds = fadeSeconds;
    if (auto pushed = PushModulationCommand(command); !pushed) {
        return pushed;
    }

    slot->live = true;
    slot->busKey = bus->key;
    return Result<void>::Success();
}

Result<void> AudioEngineSubsystem::ClearGlobalControlBusValue(uint64 busKey,
                                                              float fadeSeconds) noexcept {
    if (!math::IsFinite(fadeSeconds)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    engine_audio_detail::ModulationCommand command;
    command.type = engine_audio_detail::ModulationCommandType::ClearGlobalBusValue;
    command.key = busKey;
    command.fadeSeconds = fadeSeconds;
    if (auto pushed = PushModulationCommand(command); !pushed) {
        return pushed;
    }

    for (ModulationState::GlobalValue& global : modulation_->globals) {
        if (global.live && global.busKey == busKey) {
            global = ModulationState::GlobalValue{};
        }
    }

    return Result<void>::Success();
}

Result<void> AudioEngineSubsystem::ClearAllGlobalControlBusValues(float fadeSeconds) noexcept {
    if (!math::IsFinite(fadeSeconds)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    engine_audio_detail::ModulationCommand command;
    command.type = engine_audio_detail::ModulationCommandType::ClearAllGlobalBusValues;
    command.fadeSeconds = fadeSeconds;
    if (auto pushed = PushModulationCommand(command); !pushed) {
        return pushed;
    }

    for (ModulationState::GlobalValue& global : modulation_->globals) {
        global = ModulationState::GlobalValue{};
    }

    return Result<void>::Success();
}

bool AudioEngineSubsystem::IsControlMixActive(uint64 mixKey) const noexcept {
    if (modulation_ == nullptr) {
        return false;
    }

    for (const ModulationState::ActiveMix& active : modulation_->mixes) {
        if (active.live && active.key == mixKey) {
            return true;
        }
    }

    return false;
}

bool AudioEngineSubsystem::AreControlMixesSettled() const noexcept {
    // 끝난 엔진의 묶음은 돌아오지 않는다.
    if (modulation_ == nullptr || control_ == nullptr || drained_) {
        return true;
    }

    return modulation_->appliedCommands == modulation_->pushedCommands &&
           lastControlStats_.movingControlMixes == 0;
}

Optional<float> AudioEngineSubsystem::ControlValue(uint64 modulatorKey) const noexcept {
    if (modulation_ == nullptr) {
        return {};
    }

    for (const engine_audio_detail::ModulationValueRecord& record : modulation_->values) {
        if (record.key == modulatorKey) {
            return record.value;
        }
    }

    return {};
}

Result<void>
AudioEngineSubsystem::RetainControlModulator(const ControlModulatorRef& modulator) noexcept {
    if (!modulator) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto started = StartModulationState(); !started) {
        return started;
    }

    ModulationState::Retained* slot = nullptr;
    for (ModulationState::Retained& retained : modulation_->retained) {
        if (retained.count != 0 && retained.key == modulator->key) {
            slot = &retained;
            break;
        }

        if (retained.count == 0 && slot == nullptr) {
            slot = &retained;
        }
    }

    if (slot == nullptr) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    engine_audio_detail::ModulationCommand command;
    command.type = engine_audio_detail::ModulationCommandType::Retain;
    command.modulator = modulator;
    if (auto pushed = PushModulationCommand(command); !pushed) {
        return pushed;
    }

    slot->key = modulator->key;
    ++slot->count;
    return Result<void>::Success();
}

Result<void> AudioEngineSubsystem::ReleaseControlModulator(uint64 modulatorKey) noexcept {
    if (modulation_ == nullptr) {
        return Result<void>::Success();
    }

    for (ModulationState::Retained& retained : modulation_->retained) {
        if (retained.count == 0 || retained.key != modulatorKey) {
            continue;
        }

        engine_audio_detail::ModulationCommand command;
        command.type = engine_audio_detail::ModulationCommandType::Release;
        command.key = modulatorKey;
        if (auto pushed = PushModulationCommand(command); !pushed) {
            return pushed;
        }

        if (--retained.count == 0) {
            retained = ModulationState::Retained{};
        }

        return Result<void>::Success();
    }

    return Result<void>::Success();
}

Result<void>
AudioEngineSubsystem::UpdateControlModulator(const ControlModulatorRef& modulator) noexcept {
    if (!modulator) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto valid = ValidateControlModulatorData(*modulator); !valid) {
        return valid;
    }

    engine_audio_detail::ModulationCommand command;
    command.type = engine_audio_detail::ModulationCommandType::UpdateModulator;
    command.modulator = modulator;
    return PushModulationCommand(command);
}

Result<void>
AudioEngineSubsystem::OverrideControlModulator(const ControlModulatorRef& modulator) noexcept {
    if (!modulator) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto valid = ValidateControlModulatorData(*modulator); !valid) {
        return valid;
    }

    if (auto started = StartModulationState(); !started) {
        return started;
    }

    uint64* slot = nullptr;
    for (uint64& key : modulation_->overrides) {
        if (key == modulator->key) {
            slot = &key;
            break;
        }

        if (key == 0 && slot == nullptr) {
            slot = &key;
        }
    }

    if (slot == nullptr) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    engine_audio_detail::ModulationCommand command;
    command.type = engine_audio_detail::ModulationCommandType::OverrideModulator;
    command.modulator = modulator;
    if (auto pushed = PushModulationCommand(command); !pushed) {
        return pushed;
    }

    *slot = modulator->key;
    return Result<void>::Success();
}

Result<void> AudioEngineSubsystem::ClearControlModulatorOverride(uint64 modulatorKey) noexcept {
    if (modulation_ == nullptr || modulatorKey == 0) {
        return Result<void>::Success();
    }

    for (uint64& key : modulation_->overrides) {
        if (key != modulatorKey) {
            continue;
        }

        engine_audio_detail::ModulationCommand command;
        command.type = engine_audio_detail::ModulationCommandType::ClearModulatorOverride;
        command.key = modulatorKey;
        if (auto pushed = PushModulationCommand(command); !pushed) {
            return pushed;
        }

        key = 0;
        break;
    }

    return Result<void>::Success();
}

Result<void> AudioEngineSubsystem::PushModulationRouting(PlaybackHandle handle,
                                                         audio::ControlDestination destination,
                                                         Span<const ControlModulatorRef> modulators,
                                                         ModulationRouting routing,
                                                         uint8 edit) noexcept {
    if (!handle.IsValid() || static_cast<uint32>(destination) >= audio::ControlDestinationCount ||
        static_cast<uint32>(routing) > static_cast<uint32>(ModulationRouting::Union)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (modulators.Size() > MaxDestinationModulators) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    ControlModulatorList list;
    for (const ControlModulatorRef& modulator : modulators) {
        if (!modulator) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (auto valid = ValidateControlModulatorData(*modulator); !valid) {
            return valid;
        }

        (void)list.AddUnique(modulator);
    }

    if (!accepting_) {
        return Result<void>::Failure(ErrorCode::ShuttingDown);
    }

    // 끝난 재생·장치 없는 실행은 할 일이 없다(SetBusSend와 같다).
    GamePlayback* playback = FindLive(handle);
    if (playback == nullptr || playback->status == PlaybackStatus::Ignored ||
        playback->status == PlaybackStatus::Finished || drained_ || current_ == nullptr) {
        return Result<void>::Success();
    }

    ControlCommand command;
    command.type = ControlCommandType::SetModulationRouting;
    command.handle = handle;
    command.modulationDestination = destination;
    command.modulationEdit = static_cast<ModulationRoutingEdit>(edit);
    command.modulation[destination].modulators = list;
    command.modulation[destination].routing = routing;
    if (!current_->commands.TryPushBack(Move(command))) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<void>::Success();
}

Result<void> AudioEngineSubsystem::SetModulationRouting(PlaybackHandle handle,
                                                        audio::ControlDestination destination,
                                                        Span<const ControlModulatorRef> modulators,
                                                        ModulationRouting routing) noexcept {
    return PushModulationRouting(handle, destination, modulators, routing,
                                 static_cast<uint8>(ModulationRoutingEdit::Set));
}

Result<void>
AudioEngineSubsystem::AddModulationRouting(PlaybackHandle handle,
                                           audio::ControlDestination destination,
                                           Span<const ControlModulatorRef> modulators) noexcept {
    return PushModulationRouting(handle, destination, modulators, ModulationRouting::Union,
                                 static_cast<uint8>(ModulationRoutingEdit::Add));
}

Result<void>
AudioEngineSubsystem::RemoveModulationRouting(PlaybackHandle handle,
                                              audio::ControlDestination destination,
                                              Span<const ControlModulatorRef> modulators) noexcept {
    return PushModulationRouting(handle, destination, modulators, ModulationRouting::Inherit,
                                 static_cast<uint8>(ModulationRoutingEdit::Remove));
}

void AudioEngineSubsystem::CollectModulation(ControlBatch& batch) noexcept {
    if (modulation_ == nullptr) {
        return;
    }

    modulation_->appliedCommands += batch.modulationCommands.Size();
    // 조회 값은 최신 묶음으로 바꾼다(묶음이 채운 것만 — 채우지 않은 묶음은 없다).
    modulation_->values.Clear();
    for (const engine_audio_detail::ModulationValueRecord& record : batch.modulationValues) {
        (void)modulation_->values.TryPushBack(record);
    }

    // 이름 스냅숏: 새로 온 것은 키로 바꾸거나 더하고, 조회 값에 없는 키는 뺀다.
    for (const engine_audio_detail::ModulationNameRecord& name : batch.modulationNames) {
        bool replaced = false;
        for (ControlModulatorRef& known : modulation_->names) {
            if (known->key == name.modulator->key) {
                known = name.modulator;
                replaced = true;
                break;
            }
        }

        if (!replaced) {
            (void)modulation_->names.TryPushBack(name.modulator);
        }
    }

    for (usize index = modulation_->names.Size(); index > 0; --index) {
        const uint64 key = modulation_->names[index - 1]->key;
        bool present = false;
        for (const engine_audio_detail::ModulationValueRecord& record : modulation_->values) {
            present = present || record.key == key;
        }

        if (!present) {
            (void)modulation_->names.TryRemoveAt(index - 1, 1);
        }
    }

    CollectMixCaptures(batch);
    // 스스로 끝난 믹스는 같은 활성화일 때만 표에서 뺀다(그 뒤 다시 켠 것은 남는다).
    for (const engine_audio_detail::ModulationMixEnded& ended : batch.modulationMixEnded) {
        for (ModulationState::ActiveMix& active : modulation_->mixes) {
            if (active.live && active.key == ended.key && active.activation == ended.activation) {
                active = ModulationState::ActiveMix{};
            }
        }
    }
}

uint32 AudioEngineSubsystem::ModulatorCount() const noexcept {
    return modulation_ != nullptr ? static_cast<uint32>(modulation_->values.Size()) : 0;
}

AudioModulatorSnapshot AudioEngineSubsystem::ModulatorAt(uint32 index) const noexcept {
    AudioModulatorSnapshot snapshot;
    if (index >= ModulatorCount()) {
        return snapshot;
    }

    const engine_audio_detail::ModulationValueRecord& record = modulation_->values[index];
    snapshot.key = record.key;
    snapshot.value = record.value;
    for (const ControlModulatorRef& known : modulation_->names) {
        if (known->key == record.key) {
            snapshot.modulator = known;
            break;
        }
    }

    return snapshot;
}

Result<void> AudioEngineSubsystem::DescribeModulation(StringBuilderBase& out) const noexcept {
    uint32 mixes = 0;
    uint32 globals = 0;
    if (modulation_ != nullptr) {
        for (const engine_audio_detail::ModulationValueRecord& record : modulation_->values) {
            const ControlModulatorData* found = nullptr;
            for (const ControlModulatorRef& known : modulation_->names) {
                if (known->key == record.key) {
                    found = known.Get();
                    break;
                }
            }

            if (found == nullptr) {
                (void)out.TryAppendFormat("modulator {} value={}\n", record.key, record.value);
                continue;
            }

            const ControlModulatorData& data = *found;
            (void)out.TryAppendFormat(
                "modulator {} name={} kind={} value={} bypass={} address={}\n", data.key,
                data.Name(), StringView(ModulatorKindLabel(data.kind)), record.value,
                data.bypass ? 1 : 0, data.Address());
        }

        for (const ModulationState::ActiveMix& active : modulation_->mixes) {
            if (!active.live) {
                continue;
            }

            ++mixes;
            (void)out.TryAppendFormat("mix {} name={} stages={}\n", active.key, active.data->Name(),
                                      active.data->stageCount);
        }

        for (const ModulationState::GlobalValue& global : modulation_->globals) {
            globals += global.live ? 1u : 0u;
        }
    }

    const usize modulators = modulation_ != nullptr ? modulation_->values.Size() : 0;
    return out.TryAppendFormat("{} modulators, {} active mixes, {} global bus values\n", modulators,
                               mixes, globals);
}

} // namespace rocks
