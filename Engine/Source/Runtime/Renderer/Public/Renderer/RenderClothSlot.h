#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <RenderData/RenderSkinBone.h>

// 장면 행이 가진 천 결과 하나의 보기다(Docs/Design/Renderer 38.5e절 RS12e). RenderScene::ClothSlot·
// PreviousClothSlot이 돌려준다. positions·normals는 장면 안 배열을 가리키므로 다음 적용
// (ApplyInstanceChanges) 전까지만 쓴다.
//
// 사용 예(레코드 기록):
//   const uint32 slot = scene.FindClothSlot(row, cloth.dataIndex);
//   if (slot != RenderNoClothSlot) {
//       const RenderClothSlot current = scene.ClothSlot(row, slot);
//   }
//
// 스레드: 값 타입이다(가리키는 장면은 렌더 lane 전용).
namespace rocks::render {

// FindClothSlot이 찾지 못했을 때의 값이다.
inline constexpr uint32 RenderNoClothSlot = 0xFFFF'FFFFu;

struct RenderClothSlot {
    // 천 데이터 번호다(RenderMeshClothSection::dataIndex).
    uint32 dataIndex = 0;
    // 시뮬레이션 정점 위치·법선이다(출력 공간 — 같은 길이).
    Span<const Vec3> positions;
    Span<const Vec3> normals;
    // 출력 공간 → 컴포넌트 변환이다(행 벡터 4×3 affine의 열 셋).
    RenderSkinBone clothToLocal;
};

} // namespace rocks::render
