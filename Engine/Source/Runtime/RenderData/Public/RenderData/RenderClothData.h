#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <RenderData/RenderSkinBone.h>

// 천 데이터 하나의 시뮬레이션 결과다(Docs/Design/Renderer 38.5e절 RS12e, 천 시뮬레이션 5.2절 —
// UE FClothSimulData의 Positions·Normals·ComponentRelativeTransform). positions·normals는 출력
// 공간(기준 본 공간 — 천 3.2절)이고 길이가 같다. clothToLocal은 기준 본 → 컴포넌트 변환(컴포넌트
// scale의 역 포함)이다. 장면이 복사한다(packet arena 수명).
//
// 스레드: 값 타입이다(동기화 없음).
namespace rocks::render {

struct RenderClothData {
    // 천 데이터 번호다(메시 RenderMeshClothSection::dataIndex).
    uint32 dataIndex = 0;
    Span<const Vec3> positions;
    Span<const Vec3> normals;
    RenderSkinBone clothToLocal;
};

} // namespace rocks::render
