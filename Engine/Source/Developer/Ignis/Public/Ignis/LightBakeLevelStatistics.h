#pragma once

#include <Base/Types.h>
#include <Object/AssetId.h>

namespace rocks {

// 구운 Level 하나의 통계다(Docs/Design/Ignis 14.16.5절 — bake-lighting의 표와 에디터의 완료 보고).
//
// 예: 채운 비율 = usedTexels / atlasTexels, 무효 비율 = invalidTexels / coveredTexels.
struct LightBakeLevelStatistics {
    friend constexpr bool operator==(const LightBakeLevelStatistics&,
                                     const LightBakeLevelStatistics&) noexcept = default;

    AssetId level;
    // 라이트맵을 구운 물체(컴포넌트)의 수다.
    uint32 objects = 0;
    uint32 atlases = 0;
    // 자기 atlas를 가진 스트리밍 셀의 수다(14.17.3절). 셀에 들지 않는 물체의 atlas는 세지 않는다.
    uint32 streamingCells = 0;
    // 가장 큰 atlas의 크기다.
    uint32 largestAtlasWidth = 0;
    uint32 largestAtlasHeight = 0;
    // atlas 전체의 texel 수와, 그 가운데 할당이 차지한 수다(테두리 포함).
    uint64 atlasTexels = 0;
    uint64 usedTexels = 0;
    // 표면이 덮은 texel 수와, 그 가운데 값을 쓸 수 없는 수다(IGN013).
    uint64 coveredTexels = 0;
    uint64 invalidTexels = 0;
    // 이 Level 몫의 볼륨 라이트맵 벽돌 수와 byte다(색인 포함, 압축 전). 배치한 Level 인스턴스의
    // 몫까지 더한다. 주 Level과 맞지 않아 저장하지 않은 몫(IGN043)도 센다.
    uint32 volumeBricks = 0;
    uint64 volumeBytes = 0;
};

} // namespace rocks
