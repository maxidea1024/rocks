#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>

// 천 하나의 출력 공간 결과다(Docs/Design/ClothSimulation 3.2절·9.8.4절 — UE FClothSimulData).
// ClothSolver::GetResult가 채운다. 렌더는 positions·normals와 componentRelativeTransform을 쓴다.
//
// 사용 예:
//   ClothSimResult result(allocator);
//   if (auto written = solver.GetResult(cloth, input, result); written && written.Value()) {
//       // result.positions[i]는 기준 본 공간 위치(cm)다.
//   }
//
// 수명: 배열은 allocator에서 잡는다. allocator는 이 값보다 오래 살아야 한다.
namespace rocks {

struct ClothSimResult {
    explicit ClothSimResult(Allocator& allocator) noexcept
        : positions(allocator), normals(allocator) {
    }

    // 진행한 천 LOD의 입자 위치·법선이다(출력 공간 — 시뮬레이션 때의 기준 본 공간, 1.5절). 법선은
    // UE처럼 뒤집혀 있고 mirrored 컴포넌트면 한 번 더 뒤집혀 있다.
    Array<Vec3> positions;
    Array<Vec3> normals;
    // 지금 pose의 기준 본 → 월드다(scale 1 — UE Transform).
    Transform transform;
    // 지금 pose의 기준 본 → 컴포넌트다(컴포넌트 scale의 역 포함 — UE ComponentRelativeTransform).
    Transform componentRelativeTransform;
    // 이 결과의 메시 LOD 번호다(천 데이터 lodMap에서 진행한 천 LOD와 같은 첫 번호, 없으면 0).
    int32 lod = 0;
};

} // namespace rocks
