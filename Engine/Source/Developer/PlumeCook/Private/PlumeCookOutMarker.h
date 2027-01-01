#pragma once

#include <AssetDatabase/AssetIndex.h>
#include <PlumeSchema/PlumeCookOutTags.h>

namespace rocks {

// 색인 항목에 렌더러 쿠킹 제외 표지 PlumeCookOutVersion이 있는가다(Docs/Design/Plume/10-Renderers/
// 10.19-Pu6dMaterialContract.ko.md 10.19.4.2절 — 옛 에셋은 없다). entry가 null이면 거짓이다.
// 렌더러 제외와 static bool 머티리얼 교체가 같은 판정을 쓴다.
inline bool PlumeHasCookOutMarker(const AssetIndexEntry* entry) noexcept {
    if (entry == nullptr) {
        return false;
    }

    for (const PackageTag& tag : entry->tags) {
        if (tag.key.View() == PlumeCookOutVersionTagKey &&
            tag.value.View() == PlumeCookOutVersionValue) {
            return true;
        }
    }

    return false;
}

} // namespace rocks
