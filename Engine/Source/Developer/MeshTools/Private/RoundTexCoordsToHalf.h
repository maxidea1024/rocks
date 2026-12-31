#pragma once

#include <Core/Math/Float16.h>
#include <MeshTools/StaticMeshBuilder.h>

namespace rocks::mesh_cook {

// 모든 UV를 float → half → float로 반올림한다. 쿠킹이 UV를 half로 저장하므로(useFullPrecisionUVs가
// 거짓) 굽기와 런타임이 같은 UV를 본다.
inline void RoundTexCoordsToHalf(StaticMeshBuildResult& built) noexcept {
    for (Vec2& uv : built.texCoords) {
        uv.x = Float16::FromFloat(uv.x).ToFloat();
        uv.y = Float16::FromFloat(uv.y).ToFloat();
    }
}

} // namespace rocks::mesh_cook
