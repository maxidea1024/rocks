#pragma once

#include <Base/Types.h>

// voxel을 4×4×4까지 묶은 것이다(Docs/Design/Polyte 10.2절).
namespace rocks {

// brick의 한 변과 cluster 하나의 상한이다.
inline constexpr uint32 PolyteBrickSide = 4;
inline constexpr uint32 PolyteClusterMaxBricks = 128;
inline constexpr uint32 PolyteClusterMaxVoxels = 1024;

struct PolyteBrick {
    // 채운 칸이다. 칸의 번호는 x + 4·y + 16·z이고 brick의 첫 칸에서 센다. 0이 아니다.
    uint64 mask = 0;
    // 첫 칸이다. 칸 c는 메시 좌표의 [c, c + 1) × voxel 크기를 덮는다.
    int32 x = 0;
    int32 y = 0;
    int32 z = 0;
    // cluster 안에서 센 첫 voxel의 번호다. 나머지는 칸 번호 차례로 이어진다.
    uint32 firstVoxel = 0;
    uint16 section = 0;
    // brick을 움직이는 본이다. 스킨 메시가 아니면 0이다.
    uint16 bone = 0;
};

} // namespace rocks
