#include <MaterialRuntime/MaterialArtifactSelection.h>

namespace rocks::material {

const MaterialFormatArtifact*
SelectMaterialArtifact(Span<const MaterialFormatArtifact> formatArtifacts, StringView formatId,
                       MaterialQualityLevel quality) noexcept {
    const MaterialFormatArtifact* fallback = nullptr;
    for (const MaterialFormatArtifact& entry : formatArtifacts) {
        if (entry.formatId.View() != formatId) {
            continue;
        }

        if (entry.quality == quality) {
            return &entry;
        }

        if (fallback == nullptr && entry.quality == MaterialQualityLevel::None) {
            fallback = &entry;
        }
    }

    return fallback;
}

} // namespace rocks::material
