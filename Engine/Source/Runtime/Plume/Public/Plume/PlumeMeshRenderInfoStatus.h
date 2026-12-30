#pragma once

#include <Base/Types.h>

namespace rocks {

// 메시 그리기 정보 찾기 결과 종류다(PlumeMeshRenderInfoLookup::Find — Docs/Design/Plume/
// 10-Renderers/10.17-Pu7dMeshPrep.ko.md 10.17.6절, PUD220과 같은 나눔).
enum class PlumeMeshRenderInfoStatus : uint8 {
    // 정보를 얻었다.
    Found = 0,
    // 메시가 열렸지만 render LOD가 없다(편집 패키지 메시).
    NoRenderData = 1,
    // 빈 handle이거나 메시가 없거나 없어졌거나 StaticMesh가 아니다.
    NotFound = 2,
};

} // namespace rocks
