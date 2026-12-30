#pragma once

#include <Core/Math/Vector3.h>

namespace rocks {

// 메시 원소 하나의 프레임 pivot offset이다(PlumeMeshPivotOffset — UE PreparePerMeshData,
// Docs/Design/Plume/10-Renderers/10.17-Pu7dMeshPrep.ko.md 10.17.6절).
// - meshSpace: 참이면 offset이 메시 공간이다(그리는 쪽이 입자 배율·회전을 곱한다).
// - offset: cm 값이다(meshSpace가 거짓이면 세계 공간 — 로컬 공간 이미터는 그 이미터 공간).
//
// 사용 예:
//   const PlumeMeshPivotOffsetResult pivot = PlumeMeshPivotOffset(entry, localSpace, toWorld);
//
// 수명: 값 타입이다.
struct PlumeMeshPivotOffsetResult {
    bool meshSpace = true;
    Vec3 offset = Vec3(0.0f, 0.0f, 0.0f);
};

} // namespace rocks
