#pragma once

#include <Base/Types.h>

// voxel을 만드는 설정이다(Docs/Design/Polyte 10장, UE FMeshNaniteSettings).
namespace rocks {

struct PolyteVoxelSettings {
    // 거짓이면 voxel을 만들지 않고 나머지 값은 보지 않는다.
    bool enabled = false;
    // 이 단계부터는 늘 voxel이다. 0이면 모든 단계에서 삼각형과 견줘 나은 쪽을 쓴다.
    uint32 level = 0;
    // 칸마다 쏘는 광선 수다(1 이상). 1이면 가림을 재지 않고 맞은 칸만 남긴다.
    uint32 rayCount = 64;
    // 세 축의 광선만 쏜다. 축에 나란한 벽이 많은 메시에 맞다.
    bool separable = false;
    // 광선이 칸보다 이만큼(칸 크기의 배수) 뒤에서 시작하고, 칸에 들기 전에 맞으면 세지 않는다.
    float rayBackUp = 0.0f;
    // 법선이 흩어진 모양을 voxel마다 둔다.
    bool normalDistribution = true;
    // 가려진 양을 voxel 수로 맞추는 대신 voxel마다 둔다.
    bool opacity = false;
};

} // namespace rocks
