#pragma once

#include <AbilityCues/CueViewer.h>
#include <AbilityCues/CueViewerSource.h>
#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Tags/ResolvedTagRequirements.h>

namespace rocks {

namespace tags {
class TagDictionary;
} // namespace tags

// CueCondition의 실행 값이다(Docs/Design/Abilities 8.4절).
struct CueConditionTemplate {
    CueConditionTemplate(const tags::TagDictionary& dictionary, Allocator& allocator) noexcept
        : targetTags(dictionary, allocator) {
    }

    // 표면 종류 surface(0–62)를 받는지다.
    bool AllowsSurface(uint8 surface) const noexcept {
        const uint64 bit = uint64{1} << surface;
        return (rejectedSurfaces & bit) == 0 &&
               (allowedSurfaces == 0 || (allowedSurfaces & bit) != 0);
    }

    CueViewer viewer = CueViewer::Everyone;
    CueViewerSource viewerSource = CueViewerSource::Instigator;
    float chance = 1.0f;
    // 비트마다 표면 하나다. allowedSurfaces가 0이면 모든 표면이다.
    uint64 allowedSurfaces = 0;
    uint64 rejectedSurfaces = 0;
    tags::ResolvedTagRequirements targetTags;
};

} // namespace rocks
