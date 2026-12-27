#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialPlatformCode.h"

#include "../EditorMaterialLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <MaterialCook/MaterialPlatformStatistics.h>

namespace rocks::editor {

void MaterialPlatformCode::Choose(const MaterialPlatform* platform,
                                  material::MaterialQualityLevel quality) noexcept {
    if (platform == platform_ && (platform == nullptr || quality == quality_)) {
        return;
    }

    platform_ = platform;
    quality_ = quality;
    isPending_ = platform != nullptr;
}

void MaterialPlatformCode::Stop() noexcept {
    isStopped_ = true;
}

bool MaterialPlatformCode::NeedsFrames(uint64 materialRevision, bool canRead,
                                       bool isShown) const noexcept {
    return !isStopped_ && platform_ != nullptr && isShown && canRead && materialRevision != 0 &&
           (isPending_ || materialRevision != translatedMaterial_);
}

void MaterialPlatformCode::Update(uint64 materialRevision, bool canRead, bool isShown) noexcept {
    if (!NeedsFrames(materialRevision, canRead, isShown)) {
        return;
    }

    // 실패해도 다음 변경까지 되풀이하지 않는다.
    translatedMaterial_ = materialRevision;
    isPending_ = false;
    ++revision_;
    source_.Clear();
    errors_.Clear();
    MaterialPlatformStatistics statistics(allocator_);
    if (auto translated = TranslateMaterialPlatform(allocator_, sources_, *platform_, quality_,
                                                    statistics, errors_);
        !translated) {
        Log::Error(LogEditorMaterial,
                   "The material could not be translated for a platform ({Error})",
                   ErrorCodeName(translated.Error()));
        return;
    }

    source_ = Move(statistics.source);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
