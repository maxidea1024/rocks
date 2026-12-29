#pragma once

#include "EnginePlumePortVmReference.h"
#include "EnginePlumeStaticMeshScene.h"

#include <Base/Types.h>
#include <Core/Math/Color.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Platform/PlatformMath.h>

// StaticMesh 함수 시험의 기준
// 식이다(Docs/Design/Plume/09-DataPorts/09.20.10-Pu8g3EditorTestsDecisions.ko.md PUD358): 9.20.7절
// 뜻을 double로 따로 옮긴다(포트 구현 코드를 부르지 않는다). 메시 값은 정점 창 (Mesh 모듈 — 그
// 시험이 따로 본다)에서 읽는다. 공용 식·비교는 EnginePlumePortVmReference.h다.
namespace rocks::engine_plume_static_mesh_test {

using namespace rocks::engine_plume_port_vm_test;

// 정점 창 lod의 정점 vertex 기저다.
inline RefBasis RefVertexBasis(const StaticMeshLodVertices& lod, uint32 vertex) noexcept {
    const Vec3d x = ToDouble(lod.Tangent(vertex));
    const Vec3d z = ToDouble(lod.Normal(vertex));
    const double sign = lod.BinormalSign(vertex);
    const Vec3d cross(z.y * x.z - z.z * x.y, z.z * x.x - z.x * x.z, z.x * x.y - z.y * x.x);
    return RefBasis{x, Vec3d(cross.x * sign, cross.y * sign, cross.z * sign), z};
}

// 표면 출력 다섯(위치·속도·법선·bitangent·tangent)의 기대값이다.
struct RefSurface {
    Vec3d position;
    Vec3d velocity;
    RefBasis basis;

    void Fill(double* out) const noexcept {
        const Vec3d values[] = {position, velocity, basis.z, basis.y, basis.x};
        for (uint32 index = 0; index < 5; ++index) {
            out[index * 3] = values[index].x;
            out[index * 3 + 1] = values[index].y;
            out[index * 3 + 2] = values[index].z;
        }
    }
};

inline bool SurfaceNear(const SceneVmResult& result, int32 row, uint32 first,
                        const RefSurface& expected) noexcept {
    double values[15] = {};
    expected.Fill(values);
    return RowNear(result, row, first, values, 15);
}

} // namespace rocks::engine_plume_static_mesh_test
