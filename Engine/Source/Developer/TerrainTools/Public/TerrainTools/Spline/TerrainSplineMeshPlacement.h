#pragma once

#include <Base/Types.h>
#include <Core/Math/Transform.h>
#include <WorldIntegration/Components/SplineMeshAxis.h>
#include <WorldIntegration/Components/SplineMeshParams.h>

namespace rocks {

// 놓을 메시 하나다(Docs/Design/Terrain 8.13.4절). 메시, 머티리얼과 설정은 여기에 복사하지 않고
// 계산에 쓴 network에서 읽는다: 점이면 points[source].mesh, segment면
// segments[source].meshes의 meshes[entry]와 rendering이다.
struct TerrainSplineMeshPlacement {
    // 점에 놓는 메시(StaticMeshComponent)인지, segment를 따라 휜 메시(SplineMeshComponent)인지다.
    bool isPoint = false;
    // network의 점이나 segment 번호다.
    uint32 source = 0;
    // 그 segment 안에서 몇 번째 메시인지다. 점이면 0이다.
    uint32 number = 0;
    // segment의 메시 목록에서 고른 번호다. 점이면 0이다.
    uint32 entry = 0;
    // 컴포넌트의 자리다(spline component의 좌표).
    Transform transform = Transform::Identity();
    // 휜 메시의 곡선이다(컴포넌트의 좌표). 점이면 뜻이 없다.
    SplineMeshParams curve;
    SplineMeshAxis forwardAxis = SplineMeshAxis::X;
};

} // namespace rocks
