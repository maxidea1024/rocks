#pragma once

#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector3.h>
#include <MaterialSchema/MaterialParameterMetadata.h>

// 공급이 읽는 인스턴스 값이다(Docs/Design/Ignis 14.9.3절). 런타임 GPU Scene 항목
// (GpuSceneExternalEntry)이 받는 값과 같은 출처이고, 원점을 빼기 전 world 좌표(double, cm)다.
namespace rocks::bake_material {

struct BakeSupplyInstance {
    // local → world와 그 역이다(행 벡터 — p · M). localToWorld에 역이 없으면(크기 0 축)
    // worldToLocal은 3 × 3 부분과 이동이 0인 행렬이다(런타임 InverseMatrix3x3과 같다).
    Mat4d localToWorld;
    Mat4d worldToLocal;
    // localToWorld 행렬식의 부호(±1)다.
    float determinantSign = 1.0f;
    // Actor world 위치다.
    Vec3d actorPosition;
    // 메시 에셋의 local 경계다.
    Vec3d boundsCenter;
    Vec3d boundsExtent;
    double sphereRadius = 0.0;
    // 컴포넌트의 custom primitive data다(없는 번호는 0 — Docs/Design/Renderer 58.8절).
    float customPrimitiveData[material::MaxCustomPrimitiveDataFloats] = {};
};

} // namespace rocks::bake_material
