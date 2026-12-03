#include "AudioModulationRouting.h"

// 재생 모듈레이션 routing 해석이다(Docs/Design/AudioSystem 3.53.4절 AU10b4).
namespace rocks::engine_audio_detail {

namespace {

// 모듈레이터 목록을 합집합에 더한다(넘치면 빼고 센다).
void AddRoutingModulators(ControlModulatorList& out, const ControlModulatorList& source,
                          uint64& dropped) noexcept {
    for (uint32 index = 0; index < source.count; ++index) {
        if (!out.AddUnique(source.items[index])) {
            ++dropped;
        }
    }
}

} // namespace

ModulationRoutingResult
ResolveModulationRouting(const SoundModulationDestinationValue* playbackLayer,
                         const SoundModulationDestinationValue& sound,
                         const SoundModulationDestinationValue* category,
                         audio::ControlDestination destination) noexcept {
    // 층(3.53.4절 표): 재생(없으면 Inherit), 사운드, 분류(없으면 매개변수 기본).
    static const SoundModulationDestinationValue InheritLayer{};
    const SoundModulationDestinationValue& playback =
        playbackLayer != nullptr ? *playbackLayer : InheritLayer;
    const float parameterDefault = DefaultModulationDestinationValue(destination);
    ModulationRoutingResult resolved;
    uint64& dropped = resolved.dropped;
    resolved.baseUnit = parameterDefault;
    // 사운드 routing으로 아래 층을 고른다(재생 Inherit·Union이 함께 쓴다).
    const auto lower = [&](ControlModulatorList& out) noexcept {
        switch (sound.routing) {
        case ModulationRouting::Union:
            AddRoutingModulators(out, sound.modulators, dropped);
            if (category != nullptr) {
                AddRoutingModulators(out, category->modulators, dropped);
            }

            break;
        case ModulationRouting::Inherit:
            if (category != nullptr) {
                AddRoutingModulators(out, category->modulators, dropped);
            }

            break;
        case ModulationRouting::Override:
            AddRoutingModulators(out, sound.modulators, dropped);
            break;
        case ModulationRouting::Disable:
        default:
            break;
        }
    };

    switch (playback.routing) {
    case ModulationRouting::Disable:
        break;
    case ModulationRouting::Override:
        resolved.baseUnit = playback.value;
        AddRoutingModulators(resolved.modulators, playback.modulators, dropped);
        break;
    case ModulationRouting::Union:
        // UE는 섞은 기본값을 계산한 뒤 재생 값으로 덮는다(Audio.cpp:291–318).
        resolved.baseUnit = playback.value;
        AddRoutingModulators(resolved.modulators, playback.modulators, dropped);
        lower(resolved.modulators);
        break;
    case ModulationRouting::Inherit:
    default:
        switch (sound.routing) {
        case ModulationRouting::Union:
        case ModulationRouting::Override:
            resolved.baseUnit = sound.value;
            break;
        case ModulationRouting::Inherit:
            resolved.baseUnit = category != nullptr ? category->value : parameterDefault;
            break;
        case ModulationRouting::Disable:
        default:
            break;
        }

        lower(resolved.modulators);
        break;
    }

    return resolved;
}

} // namespace rocks::engine_audio_detail
