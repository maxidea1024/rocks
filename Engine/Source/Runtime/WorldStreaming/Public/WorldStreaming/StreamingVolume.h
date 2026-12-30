#pragma once

#include <Base/Types.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/Vector3.h>
#include <Core/Optional.h>
#include <Core/Text/Name.h>
#include <World/Streaming/StreamingGrid.h>
#include <World/Streaming/StreamingSource.h>
#include <World/Streaming/StreamingSourceShape.h>

namespace rocks {

// 스트리밍 소스의 모양 하나를 격자 하나에 맞춰 푼 월드 공간 범위다(UE FSphericalSector —
// Docs/Design/WorldStreaming 4.4.2절). 구이거나, angle이 360도보다 작으면 axis 둘레의 부채꼴이다.
struct StreamingVolume {
    Vec3d center{};
    double radius = 0.0;
    // 범위의 앞쪽(단위 벡터)이다. 부채꼴의 가운데이고 셀 정렬에도 쓴다.
    Vec3d axis = Vec3d(1.0, 0.0, 0.0);
    // 벌어진 각(도)이다. 0보다 크고 360 이하다.
    double angle = 360.0;
    // 참이면 셀까지의 거리에서 높이를 보지 않는다(2D 격자·StreamingSource::force2D).
    bool ignoresHeight = true;
};

// source가 이름이 gridName인 격자의 셀을 고르는지다(targetBehavior·targetGrids).
ROCKS_WORLDSTREAMING_API bool SelectsStreamingGrid(const StreamingSource& source,
                                                   Name gridName) noexcept;

// source가 가진 범위의 수다(모양이 없으면 격자 로드 범위 구 하나).
ROCKS_WORLDSTREAMING_API uint32 StreamingVolumeCount(const StreamingSource& source) noexcept;

// source의 index번째 범위다. index는 StreamingVolumeCount(source)보다 작아야 하고 source의 위치와
// 회전은 유한해야 한다. 2D 격자에서는 소스와 모양의 yaw만 쓴다. 반지름이나 각이 0 이하이거나
// 유한하지 않은 모양은 아무것도 고르지 않으므로 값이 없다.
//
// 사용 예:
//   for (uint32 index = 0; index < StreamingVolumeCount(source); ++index) {
//       if (auto volume = MakeStreamingVolume(source, grid, index)) {
//           const bool picked = IntersectsStreamingVolume(volume.Value(), cell.contentBounds);
//       }
//   }
ROCKS_WORLDSTREAMING_API Optional<StreamingVolume>
MakeStreamingVolume(const StreamingSource& source, const StreamingGrid& grid,
                    uint32 index) noexcept;

// 위와 같은 계산을 소스와 격자 없이 모양 하나로 한다. loadingRange(cm)는 격자의 로드 범위이고,
// ignoresHeight가 참이면 회전에서 yaw만 쓴다. 자리와 회전은 유한해야 한다. 에디터가 고른 소스의
// 범위를 그릴 때도 쓴다.
//
// 사용 예(격자의 로드 범위가 100 m라면):
//   if (auto volume = MakeStreamingVolume(location, rotation, false, shape, 10'000)) { ... }
ROCKS_WORLDSTREAMING_API Optional<StreamingVolume>
MakeStreamingVolume(const Vec3d& location, const Quatd& rotation, bool ignoresHeight,
                    const StreamingSourceShape& shape, int32 loadingRange) noexcept;

// bounds가 범위와 만나는지다(닿아도 참). 거리는 정확하고, 부채꼴의 각은 XY 평면에서 상자 네
// 모서리로 본다(UE와 같다 — 가장자리에서 실제보다 조금 더 고를 수 있다).
ROCKS_WORLDSTREAMING_API bool IntersectsStreamingVolume(const StreamingVolume& volume,
                                                        const Box<double>& bounds) noexcept;

} // namespace rocks
