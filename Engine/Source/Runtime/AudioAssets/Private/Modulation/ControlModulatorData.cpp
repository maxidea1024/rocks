#include <AudioAssets/Modulation/ControlMixData.h>
#include <AudioAssets/Modulation/ControlModulatorData.h>
#include <AudioAssets/Modulation/SoundModulationData.h>
#include <Core/Math/MathUtility.h>
#include <Platform/Atomics.h>

// 모듈레이션 스냅숏 값 검사와 생성 번호다(Docs/Design/AudioSystem 3.53.2·3.53.5절 AU10b2).
namespace rocks {

namespace {

uint64 controlModulationSerial = 0;

bool IsControlModulatorKindWithin(ControlModulatorKind kind) noexcept {
    return static_cast<uint32>(kind) <= static_cast<uint32>(ControlModulatorKind::EnvelopeFollower);
}

bool IsControlGeneratorRef(const ControlModulatorRef& ref) noexcept {
    return ref && (ref->kind == ControlModulatorKind::Lfo ||
                   ref->kind == ControlModulatorKind::AdEnvelope ||
                   ref->kind == ControlModulatorKind::EnvelopeFollower);
}

bool IsControlBusRef(const ControlModulatorRef& ref) noexcept {
    return ref && ref->kind == ControlModulatorKind::Bus;
}

} // namespace

bool ControlModulatorList::AddUnique(const ControlModulatorRef& modulator) noexcept {
    if (!modulator || Contains(modulator->key)) {
        return true;
    }

    if (count >= MaxDestinationModulators) {
        return false;
    }

    items[count++] = modulator;
    return true;
}

bool ControlModulatorList::Contains(uint64 key) const noexcept {
    for (uint32 index = 0; index < count; ++index) {
        if (items[index] && items[index]->key == key) {
            return true;
        }
    }

    return false;
}

bool IsValidControlAddress(StringView address) noexcept {
    if (address.ByteCount() > MaxControlAddressBytes) {
        return false;
    }

    // UE FAudioAddressPattern::IsValidPath: 구분자·공백·'#'·패턴 문자를 쓰지 않는다.
    constexpr StringView forbidden("/ #*?[]{},");
    for (const char c : address) {
        for (const char bad : forbidden) {
            if (c == bad) {
                return false;
            }
        }
    }

    return true;
}

uint64 NextControlModulationSerial() noexcept {
    return platform::AtomicFetchAdd<platform::MemoryOrder::Relaxed>(&controlModulationSerial,
                                                                    uint64{1}) +
           1;
}

Result<void> ValidateControlModulatorData(const ControlModulatorData& data) noexcept {
    const auto fail = [](ErrorCode code = ErrorCode::InvalidArgument) noexcept {
        return Result<void>::Failure(code);
    };
    if (data.key == 0 || !IsControlModulatorKindWithin(data.kind) ||
        data.nameBytes > MaxControlNameBytes || data.addressBytes > MaxControlAddressBytes) {
        return fail();
    }

    if (data.generatorCount > MaxControlBusGenerators || data.inputCount > MaxControlPatchInputs) {
        return fail(ErrorCode::CapacityExceeded);
    }

    switch (data.kind) {
    case ControlModulatorKind::Bus:
        if (!IsValidControlAddress(data.Address()) ||
            !audio::ValidateControlParameter(data.parameter)) {
            return fail();
        }

        for (uint32 index = 0; index < data.generatorCount; ++index) {
            if (!IsControlGeneratorRef(data.generators[index])) {
                return fail();
            }
        }

        break;
    case ControlModulatorKind::Lfo:
        if (!audio::ValidateControlLfo(data.lfo)) {
            return fail();
        }

        break;
    case ControlModulatorKind::AdEnvelope:
        if (!audio::ValidateControlAd(data.ad)) {
            return fail();
        }

        break;
    case ControlModulatorKind::EnvelopeFollower: {
        const ControlEnvelopeFollowerValue& follower = data.follower;
        if ((follower.bus.key != 0 && !IsSignalBusChannelCount(follower.bus.channels)) ||
            !math::IsFinite(follower.gain) || follower.gain < 0.0f ||
            !math::IsFinite(follower.attackSeconds) || !(follower.attackSeconds > 0.0f) ||
            !math::IsFinite(follower.releaseSeconds) || !(follower.releaseSeconds > 0.0f)) {
            return fail();
        }

        break;
    }
    case ControlModulatorKind::Patch:
        if (!audio::ValidateControlParameter(data.parameter)) {
            return fail();
        }

        for (uint32 index = 0; index < data.inputCount; ++index) {
            const ControlPatchInputValue& input = data.inputs[index];
            if (!IsControlBusRef(input.bus) ||
                static_cast<uint32>(input.curve) >
                    static_cast<uint32>(audio::ControlCurveKind::Custom) ||
                !math::IsFinite(input.scalar) || input.scalar < audio::ControlCurveMinScalar ||
                input.scalar > audio::ControlCurveMaxScalar ||
                (input.curve == audio::ControlCurveKind::Custom && !input.custom)) {
                return fail();
            }
        }

        break;
    }

    return Result<void>::Success();
}

Result<void> ValidateControlMixData(const ControlMixData& data) noexcept {
    if (data.stageCount > MaxControlMixStages) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    if (data.key == 0 || data.nameBytes > MaxControlNameBytes ||
        !math::IsFinite(data.durationSeconds)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (uint32 index = 0; index < data.stageCount; ++index) {
        const ControlMixStageValue& stage = data.stages[index];
        if (!IsControlBusRef(stage.bus) || !math::IsFinite(stage.value) ||
            !math::IsFinite(stage.attackSeconds) || !math::IsFinite(stage.releaseSeconds) ||
            stage.attackSeconds < 0.0f || stage.releaseSeconds < 0.0f) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        // 같은 버스 단계 둘은 거부한다(UE는 TMap이라 뒤가 덮는다 — 3.53.2절).
        for (uint32 earlier = 0; earlier < index; ++earlier) {
            if (data.stages[earlier].bus->key == stage.bus->key) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }
        }
    }

    return Result<void>::Success();
}

float DefaultModulationDestinationValue(audio::ControlDestination destination) noexcept {
    switch (destination) {
    case audio::ControlDestination::HighPass:
        return audio::ControlMinFilterFrequency;
    case audio::ControlDestination::LowPass:
        return audio::ControlMaxFilterFrequency;
    case audio::ControlDestination::Volume:
    case audio::ControlDestination::Pitch:
    default:
        return 0.0f;
    }
}

Result<void> ValidateSoundModulationValue(const SoundModulationValue& value) noexcept {
    for (const SoundModulationDestinationValue& destination : value.destinations) {
        if (!math::IsFinite(destination.value) ||
            static_cast<uint32>(destination.routing) >
                static_cast<uint32>(ModulationRouting::Union) ||
            destination.modulators.count > MaxDestinationModulators) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        for (uint32 index = 0; index < destination.modulators.count; ++index) {
            const ControlModulatorRef& modulator = destination.modulators.items[index];
            if (!modulator) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            if (auto valid = ValidateControlModulatorData(*modulator); !valid) {
                return valid;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
