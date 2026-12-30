// 지형 프로젝트 설정의 값 검사(Docs/Design/Terrain 7.5절 TN2a 세부 — 범위 밖 층은 거부한다).
#include <Terrain/TerrainSettings.h>

#include "TerrainLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <string.h>

namespace rocks {

namespace {

// UE ClampMin·ClampMax(LandscapeSettings.h:97–155)의 범위다.
constexpr int32 TerrainSettingsMinimumLayers = 1;
constexpr int32 TerrainSettingsMaximumLayers = 32;
constexpr uint32 TerrainSettingsMinimumImportCache = 1;
constexpr uint32 TerrainSettingsMaximumImportCache = 1024;
constexpr float TerrainSettingsMinimumGamma = 0.0f;
constexpr float TerrainSettingsMaximumGamma = 10.0f;
constexpr float TerrainSettingsMinimumIconOffset = 0.0f;
constexpr float TerrainSettingsMinimumIconScale = 32.0f;

// 개수·크기 칸의 하한이다(UE는 범위를 두지 않는다 — 0 이하는 쓸 수 없는 값이라 거부한다).
constexpr int32 TerrainSettingsMinimumCount = 1;

Result<void> TerrainSettingsReject(const char* field) noexcept {
    Log::Warning(terrain::LogTerrain, "Terrain settings rejected: {Field} is out of range",
                 StringView(field, strlen(field)));
    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

bool TerrainSettingsFiniteRange(float value, float minimum, float maximum) noexcept {
    return math::IsFinite(value) && value >= minimum && value <= maximum;
}

bool TerrainSettingsFiniteAtLeast(float value, float minimum) noexcept {
    return math::IsFinite(value) && value >= minimum;
}

bool TerrainSettingsFinitePositive(float value) noexcept {
    return math::IsFinite(value) && value > 0.0f;
}

} // namespace

Result<void> TerrainSettings::Validate(const TerrainSettings& settings) noexcept {
    if (settings.maxNumberOfLayers < TerrainSettingsMinimumLayers ||
        settings.maxNumberOfLayers > TerrainSettingsMaximumLayers) {
        return TerrainSettingsReject("maxNumberOfLayers");
    }

    if (settings.maxComponents < TerrainSettingsMinimumCount) {
        return TerrainSettingsReject("maxComponents");
    }

    if (settings.maxImageImportCacheSizeMegaBytes < TerrainSettingsMinimumImportCache ||
        settings.maxImageImportCacheSizeMegaBytes > TerrainSettingsMaximumImportCache) {
        return TerrainSettingsReject("maxImageImportCacheSizeMegaBytes");
    }

    if (!TerrainSettingsFiniteRange(settings.paintStrengthGamma, TerrainSettingsMinimumGamma,
                                    TerrainSettingsMaximumGamma)) {
        return TerrainSettingsReject("paintStrengthGamma");
    }

    if (settings.sideResolutionLimit < TerrainSettingsMinimumCount) {
        return TerrainSettingsReject("sideResolutionLimit");
    }

    if (!TerrainSettingsFinitePositive(settings.brushSizeUiMax)) {
        return TerrainSettingsReject("brushSizeUiMax");
    }

    if (!TerrainSettingsFinitePositive(settings.brushSizeClampMax)) {
        return TerrainSettingsReject("brushSizeClampMax");
    }

    if (!TerrainSettingsFiniteAtLeast(settings.splineIconWorldZOffset,
                                      TerrainSettingsMinimumIconOffset)) {
        return TerrainSettingsReject("splineIconWorldZOffset");
    }

    if (!TerrainSettingsFiniteAtLeast(settings.splineIconScale, TerrainSettingsMinimumIconScale)) {
        return TerrainSettingsReject("splineIconScale");
    }

    if (static_cast<uint8>(settings.targetLayerDefaultBlendMethod) >
        static_cast<uint8>(TerrainLayerBlendMethod::PremultipliedAlphaBlending)) {
        return TerrainSettingsReject("targetLayerDefaultBlendMethod");
    }

    return Result<void>::Success();
}

} // namespace rocks
