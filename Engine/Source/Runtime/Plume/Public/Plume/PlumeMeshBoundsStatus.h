#pragma once

#include <Base/Types.h>

namespace rocks {

// 메시 경계 찾기 결과 종류다(Docs/Design/Plume/10-Renderers/10.14-Pu7RibbonMeshLight.ko.md
// 10.14.6절, PUD220).
enum class PlumeMeshBoundsStatus : uint8 {
    // 경계를 얻었다(StaticMeshExtendedBounds — UE GetBounds).
    Found = 0,
    // 메시가 열렸지만 render data LOD가 없다(편집 패키지 메시).
    NoRenderData = 1,
    // 메시가 로드되지 않았거나 없어졌거나 StaticMesh가 아니다.
    NotFound = 2,
    // 메시를 여는 중 오류가 났다(할당 실패·Busy 등 — PlumeMeshBoundsResult.error). 경계 서술이 그
    // 오류를 돌려준다.
    Failed = 3,
};

} // namespace rocks
