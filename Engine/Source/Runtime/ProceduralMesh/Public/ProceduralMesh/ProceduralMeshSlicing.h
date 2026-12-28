#pragma once

#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <Object/SoftObjectRef.h>
#include <ProceduralMesh/ProceduralMeshCapOption.h>

namespace rocks {

class MaterialBase;
class World;

// SliceProceduralMesh의 선택이다.
struct ProceduralMeshSliceOptions {
    // 빠지는 조각을 새 컴포넌트로 만든다. 거짓이면 버린다.
    bool createOtherHalf = false;
    ProceduralMeshCapOption cap = ProceduralMeshCapOption::NoCap;
    // CreateNewSection으로 만든 자른 면의 머티리얼이다. null이면 엔진 기본 머티리얼이다. 머티리얼을
    // 넣을 수 있는 구간 번호는 ComponentMaterialSlotCount(64)보다 작아야 한다.
    const SoftObjectRef<MaterialBase>* capMaterial = nullptr;
};

// 절차 메시 컴포넌트를 월드 평면으로 잘라 둘로 나눈다(UE SliceProceduralMesh —
// Docs/Design/DynamicMesh 4.5절). planeNormal이 가리키는 쪽이 component에 남는다. 구간과 볼록체를
// 함께 자른다.
//
// 빠지는 조각은 같은 Actor에 새 ProceduralMeshComponent로 만든다. 월드 변환·머티리얼·충돌 설정을
// 옮기고 부모에는 붙이지 않는다. 물리 시뮬레이션은 옮기지 않는다. 떨어뜨리려면 켠다. 비동기 충돌을
// 켠 컴포넌트라도 새 조각의 충돌은 바로 만든다.
//
// 결과: 새 컴포넌트다. 빠지는 조각이 비었거나 createOtherHalf가 거짓이면 null handle이다. 평면이
// 메시를 비껴가거나 남는 쪽에 닿기만 하면 아무것도 바뀌지 않는다.
// 오류: 유한하지 않은 위치·길이가 0인 법선·component의 월드 변환에서 0이 되는 법선은
// InvalidArgument, 자른 면을 더할 구간 번호가 없거나 그 번호에 capMaterial을 넣을 수 없으면
// CapacityExceeded, 새 컴포넌트가 낸 겹침 이벤트에서 component를 바꾸면 Busy, 새 컴포넌트를 만들
// 월드 변환을 TRS로 나눌 수 없으면(shear) Unsupported, component가 없거나 다른 형식이면
// World::With의 오류, 할당 실패 OutOfMemory. 실패하면 component는 그대로이고 새 컴포넌트는 없다.
// 메시가 닫혀 있지 않아 자른 면을 다 메우지 못한 것은 오류가 아니다. Warning을 남긴다.
//
// 되풀이해 자르기: CreateNewSection은 자를 때마다 구간을 하나 더한다. 통째로 빠진 구간은 빈 채로
// 번호를 지키므로 줄지 않는다. 같은 메시를 수십 번 자르면 UseLastSection을 쓰거나 ReplaceContents로
// 빈 구간을 치운다.
//
// 스레드: World의 게임 스레드 전용이다. component를 빌린 채로 부르지 않는다.
//
// 사용 예(칼이 지나간 자리에서 통나무를 자르고 잘린 토막을 떨어뜨린다):
//   ProceduralMeshSliceOptions options;
//   options.createOtherHalf = true;
//   options.cap = ProceduralMeshCapOption::CreateNewSection;
//   options.capMaterial = &woodRings;
//   auto piece = SliceProceduralMesh(world, log, bladePoint, bladeNormal, options);
//   if (piece && !piece.Value().IsNull()) {
//       (void)world.With<ProceduralMeshComponent>(piece.Value(), [](auto& mesh) noexcept {
//           mesh.SetSimulatePhysics(true);
//       });
//   }
ROCKS_PROCEDURALMESH_API Result<ObjectHandle>
SliceProceduralMesh(World& world, ObjectHandle component, const Vec3d& planePosition,
                    const Vec3d& planeNormal,
                    const ProceduralMeshSliceOptions& options = {}) noexcept;

} // namespace rocks
