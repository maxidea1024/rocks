#include <AudioAssets/Modulation/ControlModulator.generated.h>
#include <AudioAssets/Modulation/ControlModulator.h>
#include <AudioAssets/Modulation/SoundModulationDefaults.h>
#include <AudioAssets/Modulation/SoundModulationDefaults.generated.h>
#include <AudioAssets/Modulation/SoundModulationDestination.generated.h>
#include <AudioAssets/Modulation/SoundModulationSettings.h>
#include <AudioAssets/Modulation/SoundModulationSettings.generated.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Object/ObjectRegistry.h>

// 대상 설정의 평탄화다(Docs/Design/AudioSystem 3.53.2·3.53.4절 AU10b2).
namespace rocks {

namespace {

inline constexpr LogCategory LogSoundModulationAssets{"SoundModulationAssets"};

Result<void> FlattenModulationDestination(const SoundModulationDestination& destination,
                                          ModulationRouting routing,
                                          SoundModulationDestinationValue& out,
                                          Allocator& allocator, ObjectRegistry& registry,
                                          const ObjectAccessContext& access) noexcept {
    if (!math::IsFinite(destination.value) ||
        static_cast<uint32>(routing) > static_cast<uint32>(ModulationRouting::Union)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    out.value = destination.value;
    out.routing = routing;
    return MakeControlModulatorList(destination.modulators, out.modulators, allocator, registry,
                                    access);
}

} // namespace

Result<void> MakeControlModulatorList(const ObjectRefArray<ControlModulator>& modulators,
                                      ControlModulatorList& out, Allocator& allocator,
                                      ObjectRegistry& registry,
                                      const ObjectAccessContext& access) noexcept {
    ControlModulatorList list;
    const Span<const ObjectHandle> handles = modulators.View();
    for (usize index = 0; index < handles.Size(); ++index) {
        const ObjectHandle handle = handles[index];
        auto resolved = handle.IsNull() ? decltype(registry.Resolve<ControlModulator>(
                                              access, handle))::Failure(ErrorCode::InvalidArgument)
                                        : registry.Resolve<ControlModulator>(access, handle);
        if (!resolved || !resolved.Value().Get()) {
            // UE TSet도 null을 쓰지 않는다(에디터에서 막 더한 칸 — 원인을 남긴다).
            Log::Warning(
                LogSoundModulationAssets,
                "Modulation destination entry {Index} is empty or not loaded; it is skipped",
                index);
            continue;
        }

        auto ref = resolved.Value().Get().Value()->MakeRef(allocator, registry, access);
        if (!ref) {
            return Result<void>::Failure(ref.Error());
        }

        if (!list.AddUnique(ref.Value())) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }
    }

    out = Move(list);
    return Result<void>::Success();
}

Result<void> MakeSoundModulationValue(const SoundModulationDefaults& settings,
                                      SoundModulationValue& out, Allocator& allocator,
                                      ObjectRegistry& registry,
                                      const ObjectAccessContext& access) noexcept {
    SoundModulationValue value;
    const SoundModulationDestination* destinations[] = {&settings.volume, &settings.pitch,
                                                        &settings.highPass, &settings.lowPass};
    for (uint32 index = 0; index < audio::ControlDestinationCount; ++index) {
        if (auto flattened = FlattenModulationDestination(
                *destinations[index], ModulationRouting::Inherit, value.destinations[index],
                allocator, registry, access);
            !flattened) {
            return flattened;
        }
    }

    out = Move(value);
    return Result<void>::Success();
}

Result<void> MakeSoundModulationValue(const SoundModulationSettings& settings,
                                      SoundModulationValue& out, Allocator& allocator,
                                      ObjectRegistry& registry,
                                      const ObjectAccessContext& access) noexcept {
    SoundModulationValue value;
    const SoundModulationDestination* destinations[] = {&settings.volume, &settings.pitch,
                                                        &settings.highPass, &settings.lowPass};
    const ModulationRouting routings[] = {settings.volumeRouting, settings.pitchRouting,
                                          settings.highPassRouting, settings.lowPassRouting};
    for (uint32 index = 0; index < audio::ControlDestinationCount; ++index) {
        if (auto flattened = FlattenModulationDestination(*destinations[index], routings[index],
                                                          value.destinations[index], allocator,
                                                          registry, access);
            !flattened) {
            return flattened;
        }
    }

    out = Move(value);
    return Result<void>::Success();
}

} // namespace rocks
