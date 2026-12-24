#include "../AudioAssetsValidation.h"

#include <AudioAssets/Modulation/ControlParameter.generated.h>
#include <AudioAssets/AudioObjectKey.h>
#include <AudioAssets/Modulation/ControlAdEnvelope.h>
#include <AudioAssets/Modulation/ControlAdEnvelope.generated.h>
#include <AudioAssets/Modulation/ControlBus.h>
#include <AudioAssets/Modulation/ControlBus.generated.h>
#include <AudioAssets/Modulation/ControlGenerator.generated.h>
#include <AudioAssets/Modulation/ControlLfo.h>
#include <AudioAssets/Modulation/ControlLfo.generated.h>
#include <AudioAssets/Modulation/ControlModulator.generated.h>
#include <AudioAssets/Modulation/ControlPatch.h>
#include <AudioAssets/Modulation/ControlPatch.generated.h>
#include <AudioAssets/Modulation/ControlPatchInput.generated.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Text/String.h>
#include <Object/ObjectRegistry.h>

// 모듈레이터 스냅숏이다(Docs/Design/AudioSystem 3.53.2절 AU10b2).
namespace rocks {

namespace {

inline constexpr LogCategory LogControlModulationAssets{"ControlModulationAssets"};

static_assert(static_cast<uint32>(LfoShape::RandomSampleHold) ==
                  static_cast<uint32>(audio::ControlLfoShape::RandomSampleHold),
              "LfoShape must match audio::ControlLfoShape");
static_assert(static_cast<uint32>(ControlCurveType::Custom) ==
                  static_cast<uint32>(audio::ControlCurveKind::Custom),
              "ControlCurveType must match audio::ControlCurveKind");

// 객체 이름을 앞 capacity byte(code point 경계)까지 복사한다. 이름을 얻지 못하면 빈
// 이름이다(진단용).
void CopyModulationName(ObjectRegistry& registry, const ObjectAccessContext& access,
                        ObjectHandle handle, Allocator& allocator, char* out, uint32 capacity,
                        uint32& bytes) noexcept {
    bytes = 0;
    String name(allocator);
    if (!registry.GetName(access, handle, name)) {
        return;
    }

    const StringView clipped = name.View().LeftBytesAtCodePoint(capacity);
    for (usize index = 0; index < clipped.ByteCount(); ++index) {
        out[index] = clipped.Data()[index];
    }

    bytes = static_cast<uint32>(clipped.ByteCount());
}

// 매개변수 참조를 값으로 바꾼다(null이면 기본 매개변수, 키 0).
Result<void> ResolveControlParameter(const ObjectRef<ControlParameter>& ref,
                                     ObjectRegistry& registry, const ObjectAccessContext& access,
                                     audio::ControlParameterValues& out, uint64& key) noexcept {
    if (ref.Handle().IsNull()) {
        out = audio::DefaultControlParameter(audio::ControlParameterKind::Linear);
        key = 0;
        return Result<void>::Success();
    }

    auto resolved = registry.Resolve<ControlParameter>(access, ref.Handle());
    if (!resolved || !resolved.Value().Get()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const ControlParameter& parameter = *resolved.Value().Get().Value();
    out = parameter.Values();
    key = parameter.Key();
    return audio::ValidateControlParameter(out);
}

} // namespace

uint64 ControlModulator::Key() const noexcept {
    return AudioObjectKey(*this);
}

uint64 ControlParameter::Key() const noexcept {
    return AudioObjectKey(*this);
}

Result<ControlModulatorRef>
ControlModulator::MakeRef(Allocator& allocator, ObjectRegistry& registry,
                          const ObjectAccessContext& access) const noexcept {
    using Made = Result<ControlModulatorRef>;
    auto made = SharedPtr<ControlModulatorData>::TryMake(allocator);
    if (!made) {
        return Made::Failure(made.Error());
    }

    ControlModulatorData& data = *made.Value().Get();
    data.key = Key();
    data.asset = Id();
    data.serial = NextControlModulationSerial();
    CopyModulationName(registry, access, Handle(), allocator, data.name, MaxControlNameBytes,
                       data.nameBytes);
    if (auto filled = FillModulator(data, allocator, registry, access); !filled) {
        return Made::Failure(filled.Error());
    }

    if (auto valid = ValidateControlModulatorData(data); !valid) {
        return Made::Failure(valid.Error());
    }

    return Made::Success(made.Value());
}

Result<void> ControlBus::FillModulator(ControlModulatorData& out, Allocator& allocator,
                                       ObjectRegistry& registry,
                                       const ObjectAccessContext& access) const noexcept {
    out.kind = ControlModulatorKind::Bus;
    out.bypass = bypass;
    if (auto resolved =
            ResolveControlParameter(parameter, registry, access, out.parameter, out.parameterKey);
        !resolved) {
        return resolved;
    }

    // address: 비면 객체 이름(규칙에 맞지 않으면 빈 address — 빈 필터 패턴만 맞는다), 직접 준
    // address가 규칙에 맞지 않으면 오류다(3.53.2절).
    if (!address.View().IsEmpty()) {
        if (!IsValidControlAddress(address.View())) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        for (usize index = 0; index < address.View().ByteCount(); ++index) {
            out.address[index] = address.View().Data()[index];
        }

        out.addressBytes = static_cast<uint32>(address.View().ByteCount());
    } else {
        String name(allocator);
        if (registry.GetName(access, Handle(), name) && !name.View().IsEmpty()) {
            if (IsValidControlAddress(name.View())) {
                for (usize index = 0; index < name.View().ByteCount(); ++index) {
                    out.address[index] = name.View().Data()[index];
                }

                out.addressBytes = static_cast<uint32>(name.View().ByteCount());
            } else {
                // 이름이 address 규칙에 맞지 않으면 address는 비고 필터 패턴과 맞지 않는다(원인을
                // 남긴다 — 3.53.2절).
                Log::Warning(
                    LogControlModulationAssets,
                    "Control bus '{Name}' cannot use its name as address (over {Max} bytes or "
                    "a space, '/', '#' or pattern character); set address explicitly to "
                    "filter it",
                    out.Name(), MaxControlAddressBytes);
            }
        }
    }

    const Span<const ObjectHandle> handles = generators.View();
    for (usize index = 0; index < handles.Size(); ++index) {
        const ObjectHandle handle = handles[index];
        auto resolved = handle.IsNull() ? decltype(registry.Resolve<ControlGenerator>(
                                              access, handle))::Failure(ErrorCode::InvalidArgument)
                                        : registry.Resolve<ControlGenerator>(access, handle);
        if (!resolved || !resolved.Value().Get()) {
            // UE처럼 빈 칸은 건너뛴다(에디터에서 막 더한 칸 — 원인을 남긴다).
            Log::Warning(
                LogControlModulationAssets,
                "Control bus generator entry {Index} is empty or not loaded; it is skipped", index);
            continue;
        }

        if (out.generatorCount >= MaxControlBusGenerators) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        auto ref = resolved.Value().Get().Value()->MakeRef(allocator, registry, access);
        if (!ref) {
            return Result<void>::Failure(ref.Error());
        }

        out.generators[out.generatorCount++] = ref.Value();
    }

    return Result<void>::Success();
}

audio::ControlLfoSettings ControlLfo::Values() const noexcept {
    return {.shape = static_cast<audio::ControlLfoShape>(shape),
            .exponentialFactor = exponentialFactor,
            .width = width,
            .amplitude = amplitude,
            .frequency = frequency,
            .offset = offset,
            .phase = phase,
            .looping = looping};
}

Result<void> ControlLfo::FillModulator(ControlModulatorData& out, Allocator& allocator,
                                       ObjectRegistry& registry,
                                       const ObjectAccessContext& access) const noexcept {
    (void)allocator;
    (void)registry;
    (void)access;
    out.kind = ControlModulatorKind::Lfo;
    out.bypass = bypass;
    // 값의 범위는 MakeRef가 검사한다.
    out.lfo = Values();
    return Result<void>::Success();
}

audio::ControlAdSettings ControlAdEnvelope::Values() const noexcept {
    return {.attackSeconds = attackTime,
            .decaySeconds = decayTime,
            .attackCurve = attackCurve,
            .decayCurve = decayCurve,
            .looping = looping};
}

Result<void> ControlAdEnvelope::FillModulator(ControlModulatorData& out, Allocator& allocator,
                                              ObjectRegistry& registry,
                                              const ObjectAccessContext& access) const noexcept {
    (void)allocator;
    (void)registry;
    (void)access;
    out.kind = ControlModulatorKind::AdEnvelope;
    out.bypass = bypass;
    out.ad = Values();
    return Result<void>::Success();
}

Result<void> ControlPatch::FillModulator(ControlModulatorData& out, Allocator& allocator,
                                         ObjectRegistry& registry,
                                         const ObjectAccessContext& access) const noexcept {
    out.kind = ControlModulatorKind::Patch;
    out.bypass = bypass;
    if (auto resolved = ResolveControlParameter(outputParameter, registry, access, out.parameter,
                                                out.parameterKey);
        !resolved) {
        return resolved;
    }

    for (usize index = 0; index < inputs.Size(); ++index) {
        const ControlPatchInput& input = inputs[index];
        auto resolved = input.bus.Handle().IsNull()
                            ? decltype(registry.Resolve<ControlBus>(
                                  access, input.bus.Handle()))::Failure(ErrorCode::InvalidArgument)
                            : registry.Resolve<ControlBus>(access, input.bus.Handle());
        if (!resolved || !resolved.Value().Get()) {
            // UE도 버스 없는 입력을 뺀다(SoundModulationPatchProxy.h:93–104 — 원인을 남긴다).
            Log::Warning(
                LogControlModulationAssets,
                "Control patch input {Index} has no bus or it is not loaded; it is skipped", index);
            continue;
        }

        if (out.inputCount >= MaxControlPatchInputs) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        if (static_cast<uint32>(input.curve) > static_cast<uint32>(ControlCurveType::Custom)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        auto bus = resolved.Value().Get().Value()->MakeRef(allocator, registry, access);
        if (!bus) {
            return Result<void>::Failure(bus.Error());
        }

        ControlPatchInputValue& value = out.inputs[out.inputCount];
        value.bus = bus.Value();
        value.curve = static_cast<audio::ControlCurveKind>(input.curve);
        value.scalar = input.scalar;
        if (input.curve == ControlCurveType::Custom) {
            if (auto flattened = audio_assets_detail::FlattenCurve(input.custom, allocator,
                                                                   registry, access, value.custom);
                !flattened) {
                return flattened;
            }
        }

        ++out.inputCount;
    }

    return Result<void>::Success();
}

} // namespace rocks
