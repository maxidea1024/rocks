#pragma once

#include "ExtractBothWays.h"
#include "IgnisExtractFixture.h"

#include <Ignis/IgnisValidityProvider.h>
#include <StaticLighting/Lightmap/LightmapInstanceEntry.h>

// 추출한 지문으로 편집기의 유효성 판정을 보는 시험의 지원이다(Docs/Design/Ignis 14.8.9·14.8.10절).
namespace rocks::ignis_extract_test {

// part의 구운 항목이다. 추출하지 못하면 지문이 0이다.
inline LightmapInstanceEntry BakeEntry(Fixture& fixture, CornellPart part) noexcept {
    LightmapInstanceEntry entry(fixture.env.allocator);
    BakeExtractOptions options = fixture.Options();
    options.evaluateSurfaces = false;
    BakeExtractResult result;
    if (!ExtractBothWays(fixture.GetWorld(), options, result, fixture.cache) ||
        result.status != BakeExtractStatus::Ok) {
        return entry;
    }

    const BakeInstance* instance = FindInstance(result, fixture.PartKey(part));
    if (instance != nullptr) {
        entry.key = instance->key;
        entry.inputFingerprint =
            result
                .instanceFingerprints[static_cast<usize>(instance - result.scene.instances.Data())];
    }

    return entry;
}

// 잠깐의 실패 뒤에 다시 읽을 때까지 Update한다.
inline void WaitForRetry(IgnisValidityProvider& provider) noexcept {
    for (uint32 update = 0; update < IgnisValidityProvider::RetryUpdates; ++update) {
        provider.Update();
    }
}

} // namespace rocks::ignis_extract_test
