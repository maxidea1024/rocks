#pragma once

// tile 입력을 Recast heightfield에 넣는다(Docs/Design/Navigation 2.3절 1, 11장): 삼각형,
// 인스턴스 표면에서 tile에 닿는 인스턴스, heightfield의 tile 안 조각, 표면 아래 채우기.
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Core/Math/Vector3.h>

class rcContext;
struct rcConfig;
struct rcHeightfield;

namespace rocks {

struct NavGeometry;
struct NavHeightfield;

namespace navigation {

// 한 tile의 입력이다. 모두 빌리고 읽기만 한다(worker마다 같은 값을 함께 본다).
struct NavTileRasterInput {
    const NavGeometry& geometry;
    const Vec3d& origin;
    // geometry 전체 꼭짓점의 Recast 점(3 float)과 삼각형(Recast 감김, 3 int)이다.
    Span<const float> vertices;
    Span<const int> triangles;
    // 이 tile과 닿는 삼각형·heightfield 번호다.
    Span<const uint32> triangleNumbers;
    Span<const uint32> heightfieldNumbers;
    // 이 tile과 닿는 인스턴스 칸 번호다(오름차순). geometry.instancedSurfaces의 칸을 차례로 이어
    // 센다(13.2절).
    Span<const uint32> cellNumbers;
};

// tile마다 다시 쓰는 작업 buffer다.
struct NavTileRasterBuffers {
    NavTileRasterBuffers() noexcept;

    Array<int> triangles;
    Array<unsigned char> areas;
    Array<float> sliceVertices;
    Array<int> sliceTriangles;
    // 표면 하나에서 이 tile에 닿는 인스턴스 번호다.
    Array<uint32> instances;
    // 채우기를 막은 칸이다(행 우선, 0이 아니면 막음).
    Array<uint8> fillMask;
};

// 입력을 solid(빈 heightfield — config의 크기·범위)에 넣는다. 차례는 채우지 않는 삼각형,
// 인스턴스(번호 차례), heightfield(번호 차례), 채우는 것이다(11.2·13.2절). 오류: OutOfMemory(할당
// 실패 — Recast 안의 실패는 Recast 로그에도 남는다).
ErrorCode RasterizeTileInput(rcContext& context, const rcConfig& config,
                             const NavTileRasterInput& input, NavTileRasterBuffers& buffers,
                             rcHeightfield& solid) noexcept;

// heightfield에서 config 범위(Recast x·z)를 덮는 칸을 Recast 꼭짓점·삼각형으로 만든다. 앞 값은
// 지운다. 구멍 칸은 뺀다. 범위 밖 칸을 조금 더 낼 수 있다(UE와 같이 한 칸 여유). 오류: OutOfMemory.
ErrorCode SliceHeightfield(const NavHeightfield& field, const Vec3d& origin, const rcConfig& config,
                           Array<float>& vertices, Array<int>& triangles) noexcept;

} // namespace navigation

} // namespace rocks
