#include <AudioAssets/Modulation/ControlBus.generated.h>
#include <AudioAssets/Modulation/ControlModulator.generated.h>
#include <AudioAssets/Modulation/ControlGenerator.generated.h>
#include <AudioAssets/Modulation/ControlParameter.generated.h>
#include <AudioAssets/AudioObjectKey.h>
#include <AudioAssets/Modulation/ControlBus.h>
#include <AudioAssets/Modulation/ControlMix.h>
#include <AudioAssets/Modulation/ControlMix.generated.h>
#include <AudioAssets/Modulation/ControlMixStage.generated.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Text/String.h>
#include <Object/ObjectRegistry.h>

// 제어 버스 믹스 스냅숏이다(Docs/Design/AudioSystem 3.53.2절 AU10b2).
namespace rocks {

namespace {

inline constexpr LogCategory LogControlMixAssets{"ControlMixAssets"};

} // namespace

uint64 ControlMix::Key() const noexcept {
    return AudioObjectKey(*this);
}

Result<ControlMixRef> ControlMix::MakeRef(Allocator& allocator, ObjectRegistry& registry,
                                          const ObjectAccessContext& access) const noexcept {
    using Made = Result<ControlMixRef>;
    if (stages.Size() > MaxControlMixStages) {
        return Made::Failure(ErrorCode::CapacityExceeded);
    }

    auto made = SharedPtr<ControlMixData>::TryMake(allocator);
    if (!made) {
        return Made::Failure(made.Error());
    }

    ControlMixData& data = *made.Value().Get();
    data.key = Key();
    data.asset = Id();
    data.serial = NextControlModulationSerial();
    data.durationSeconds = duration;
    data.retriggerOnActivation = retriggerOnActivation;
    String name(allocator);
    if (registry.GetName(access, Handle(), name)) {
        const StringView clipped = name.View().LeftBytesAtCodePoint(MaxControlNameBytes);
        for (usize index = 0; index < clipped.ByteCount(); ++index) {
            data.name[index] = clipped.Data()[index];
        }

        data.nameBytes = static_cast<uint32>(clipped.ByteCount());
    }

    for (usize index = 0; index < stages.Size(); ++index) {
        const ControlMixStage& stage = stages[index];
        auto resolved = stage.bus.Handle().IsNull()
                            ? decltype(registry.Resolve<ControlBus>(
                                  access, stage.bus.Handle()))::Failure(ErrorCode::InvalidArgument)
                            : registry.Resolve<ControlBus>(access, stage.bus.Handle());
        if (!resolved || !resolved.Value().Get()) {
            // UE도 버스 없는 단계를 건너뛴다(SoundControlBusMixProxy.cpp:58–60 — 원인을 남긴다).
            Log::Warning(LogControlMixAssets,
                         "Control mix stage {Index} has no bus or it is not loaded; it is skipped",
                         index);
            continue;
        }

        auto bus = resolved.Value().Get().Value()->MakeRef(allocator, registry, access);
        if (!bus) {
            return Made::Failure(bus.Error());
        }

        ControlMixStageValue& value = data.stages[data.stageCount++];
        value.bus = bus.Value();
        value.value = stage.value;
        value.attackSeconds = stage.attackTime;
        value.releaseSeconds = stage.releaseTime;
    }

    if (auto valid = ValidateControlMixData(data); !valid) {
        return Made::Failure(valid.Error());
    }

    return Made::Success(made.Value());
}

} // namespace rocks
