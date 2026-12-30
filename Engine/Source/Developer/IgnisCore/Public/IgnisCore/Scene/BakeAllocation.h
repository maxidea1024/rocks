#pragma once

#include <Base/Types.h>

namespace rocks {

// 인스턴스 하나의 라이트맵 할당이다(Docs/Design/Ignis 14.8.3절). 할당과 인스턴스는 서로 가리킨다:
// instances[instance].allocation이 이 할당의 번호다.
struct BakeAllocation {
    // BakeScene::instances 번호다.
    uint32 instance = 0;
    // 정사각 라이트맵 한 변(texel)이다(UE 정적 메시 라이트맵도 정사각).
    uint32 resolution = 0;
    // 제약을 적용한 라이트맵 좌표 번호다(기록용 — 자료는 BakeMesh::lightmapUvs).
    uint32 lightmapUvChannel = 0;

    friend constexpr bool operator==(const BakeAllocation&,
                                     const BakeAllocation&) noexcept = default;
};

} // namespace rocks
