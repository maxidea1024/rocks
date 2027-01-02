#pragma once

// tile 표면이다(Docs/Design/Navigation 14.3절 — NV14a): 침식까지 끝나고 modifier를 칠하기 앞의
// compact heightfield를 누른 것. 같은 표면에서 이어 지은 tile은 형상부터 지은 tile과 byte가 같다.
#include <Base/Types.h>
#include <Compression/Compression.h>
#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Core/Memory/SharedPtr.h>
#include <Navigation/NavigationAllocator.h>

struct rcCompactHeightfield;
struct rcConfig;

namespace rocks::navigation {

// 바뀌지 않는 값이라 공유 소유로 쥔다. packed는 누른 byte다(형식은 NavTileSurface.cpp). 높이 범위는
// 지을 때의 heightfield 바닥과 천장(원점 기준 cm)이다. navmesh의 높이 범위는 붙은 레벨의 합이라
// 대신 쓸 수 없다.
struct NavTileSurface {
    NavTileSurface() noexcept : packed(NavigationAllocator()) {
    }

    Array<uint8> packed;
    float minHeight = 0.0f;
    float maxHeight = 0.0f;
};

// tile마다 다시 쓰는 작업 buffer다. 압축 문맥은 처음 쓸 때 만든다.
struct NavTileSurfaceBuffers {
    NavTileSurfaceBuffers() noexcept : raw(NavigationAllocator()) {
    }

    Array<uint8> raw;
    Compressor compressor;
    Decompressor decompressor;
    bool canCompress = false;
    bool canDecompress = false;
};

// 침식이 끝난 compact의 표면을 surface에 만든다. 어떤 modifier에서도 tile이 생기지 않는
// 표면(가장자리 borderSize칸을 뺀 안쪽에 걸을 수 있는 span이 없음)과 한 칸의 span이 255개를 넘는
// 표면은 null이다. 오류: OutOfMemory.
ErrorCode StoreTileSurface(const rcCompactHeightfield& compact, int borderSize, float minHeight,
                           float maxHeight, NavTileSurfaceBuffers& buffers,
                           SharedPtr<const NavTileSurface>& surface) noexcept;

// 표면을 빈 compact(rcAllocCompactHeightfield의 결과)에 되살린다. 이웃 연결은 다시 셈한다. config의
// 범위(bmin, bmax)는 부른 쪽이 그 tile의 것으로 정한다. 표면의 byte는 믿지 않는다. 오류:
// CorruptData(손상됐거나 config의 크기와 다르다), OutOfMemory. 실패하면 compact를 쓰지 않는다.
ErrorCode LoadTileSurface(const NavTileSurface& surface, const rcConfig& config,
                          NavTileSurfaceBuffers& buffers, rcCompactHeightfield& compact) noexcept;

} // namespace rocks::navigation
