#pragma once

#include <AssetDatabase/AssetIndex.h>
#include <PlumeSchema/PlumeCookOutTags.h>

namespace rocks {

// 색인 항목의 렌더러 쿠킹 제외 표지 PlumeCookOutVersion 판이다(Docs/Design/Plume/10-Renderers/
// 10.19-Pu6dMaterialContract.ko.md 10.19.4.2절 — 옛 에셋은 없다, 0). entry가 null이면 0이다. 아는
// 판 가운데 가장 높은 것이다.
inline uint32 PlumeCookOutMarkerVersion(const AssetIndexEntry* entry) noexcept {
    if (entry == nullptr) {
        return 0;
    }

    uint32 version = 0;
    for (const PackageTag& tag : entry->tags) {
        if (tag.key.View() == PlumeCookOutVersionTagKey) {
            const uint32 read = PlumeCookOutTagVersion(tag.value.View());
            version = read > version ? read : version;
        }
    }

    return version;
}

// 표지가 있는가다(판 1 이상). 렌더러 제외와 static bool 머티리얼 교체가 같은 판정을 쓴다.
inline bool PlumeHasCookOutMarker(const AssetIndexEntry* entry) noexcept {
    return PlumeCookOutMarkerVersion(entry) != 0;
}

} // namespace rocks
