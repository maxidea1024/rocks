#pragma once

#include <Core/Math/Transform.h>
#include <Meta/Annotations.h>

namespace rocks {

// 인스턴스 하나의 영속 데이터다(UE FInstancedStaticMeshInstanceData — Docs/Design/EngineRuntime
// 43.2절). transform은 컴포넌트 local 공간 변환이다(scale 포함). UE는 FMatrix로 두지만 Rocks는
// shear 없는 Transform이다(ERD150 — UE도 꺼낼 때 FTransform(Matrix)로 shear를 버린다).
//
// 사용 예:
//   InstancedStaticMeshInstanceData data;
//   data.transform = Transform(Quatd::Identity(), Vec3d(100.0, 0.0, 0.0), Vec3d::One()); // cm
ROCKS_STRUCT()
struct ROCKS_WORLDINTEGRATION_API InstancedStaticMeshInstanceData {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Instance") Transform transform;
};

} // namespace rocks
