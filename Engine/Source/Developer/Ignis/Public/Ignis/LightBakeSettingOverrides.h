#pragma once

#include <Core/Optional.h>
#include <StaticLightingTypes/LightBakeWorldSettings.h>

namespace rocks {

// 이번 굽기에만 바꾸는 설정이다(Docs/Design/Ignis 14.16.4절 — bake-lighting의 옵션과 에디터의 품질
// 메뉴). World와 레벨 파일의 WorldSettings는 바꾸지 않는다. 비운 값은 WorldSettings를 따른다.
struct LightBakeSettingOverrides {
    Optional<LightBakeBackend> backend;
    Optional<LightBakeQuality> quality;
    Optional<uint64> seed;
    Optional<int32> cpuMemoryBudgetMiB;
    // 참이면 denoise하지 않는다.
    bool disableDenoise = false;

    void ApplyTo(LightBakeWorldSettings& settings) const noexcept {
        if (backend.HasValue()) {
            settings.backend = backend.Value();
        }

        if (quality.HasValue()) {
            settings.quality = quality.Value();
        }

        if (seed.HasValue()) {
            settings.seed = seed.Value();
        }

        if (cpuMemoryBudgetMiB.HasValue()) {
            settings.cpuMemoryBudgetMiB = cpuMemoryBudgetMiB.Value();
        }

        if (disableDenoise) {
            settings.denoise = LightBakeDenoiseMode::None;
        }
    }
};

} // namespace rocks
