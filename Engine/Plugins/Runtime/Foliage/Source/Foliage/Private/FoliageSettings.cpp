// 식생 프로젝트 설정의 값 검사(Docs/Design/Foliage 2.2절 — 범위 밖 층은 거부한다).
#include <Foliage/FoliageSettings.h>

#include "FoliageLog.h"

#include <Core/Diagnostics/Log.h>

namespace rocks {

Result<void> FoliageSettings::Validate(const FoliageSettings& settings) noexcept {
    if (settings.gridSize < MinGridSize || settings.gridSize > MaxGridSize) {
        Log::Warning(foliage::LogFoliage,
                     "Foliage settings rejected: gridSize {Size} is not between {Min} and {Max}",
                     settings.gridSize, MinGridSize, MaxGridSize);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

} // namespace rocks
