#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>

// 장면 RT(광선 추적 장면의 지형 — Docs/Design/RayScene 4.8절)다. 장면 TR과 같은 절차 지형 2×2
// component를 법선 시각화 view 하나로 그린다: (1) heightmap은 예약만 했다, (2) 텍스처를
// 이었고 강제 LOD 1, (3) 그대로, (4) 강제 LOD 0, (5) 강제 LOD 0에 광선 추적의 LOD bias 1. 그 뒤 두
// 프레임은 강제 LOD 0의 GBuffer와, 히트에서 평가한 셰이딩 법선이다. 마지막 네 프레임은 구멍이 있는
// 마스크 머티리얼(8.2.5절)을 강제 LOD 0과 1에서 래스터와 광선으로 그린다. 장치에 ray query가 없으면
// 그리지 않는다.
namespace sandbox {

enum : rocks::uint32 {
    TerrainRayScenePending = 0,
    TerrainRaySceneBuilt = 1,
    TerrainRaySceneUnchanged = 2,
    TerrainRaySceneFiner = 3,
    TerrainRaySceneBiased = 4,
    TerrainRaySceneRaster = 5,
    TerrainRaySceneSurface = 6,
    TerrainRaySceneHolesRaster = 7,
    TerrainRaySceneHoles = 8,
    TerrainRaySceneCoarseHolesRaster = 9,
    TerrainRaySceneCoarseHoles = 10,
    TerrainRaySceneFrames = 11
};

// 광선을 쏘지 않는 프레임인가다.
constexpr bool IsTerrainRasterFrame(rocks::uint32 frame) noexcept {
    return frame == TerrainRaySceneRaster || frame == TerrainRaySceneHolesRaster ||
           frame == TerrainRaySceneCoarseHolesRaster;
}

struct TerrainRaySceneReadback {
    struct Frame {
        explicit Frame(rocks::Allocator& allocator) noexcept : color(allocator) {
        }

        // 후처리 앞의 장면 색(RGBA16Float)이다.
        rocks::Array<rocks::uint8> color;
        // RaySceneStats의 값이다.
        rocks::uint32 instances = 0;
        rocks::uint32 built = 0;
        rocks::uint32 updated = 0;
        rocks::uint32 opacityTables = 0;
        rocks::uint32 waitingOpacityTables = 0;
    };

    explicit TerrainRaySceneReadback(rocks::Allocator& allocator) noexcept
        : gbufferA(allocator), frames(allocator) {
    }

    // 장치가 광선을 추적하는가, 쿠킹에 히트의 셰이더가 있는가, 프레임을 모두 그렸는가다.
    bool traces = false;
    bool shadesHits = false;
    bool present = false;
    // 정사각형 화면의 한 변과 카메라 자리다(화각 90도, +X를 본다).
    rocks::int32 size = 0;
    rocks::Vec3d camera;
    // TerrainRaySceneRaster 프레임의 GBuffer A(RGB10A2Unorm)다.
    rocks::Array<rocks::uint8> gbufferA;
    rocks::Array<Frame> frames;
};

// 픽셀 중심을 지나는 광선의 방향이다(길이는 1이 아니다).
inline rocks::Vec3d TerrainRayDirection(const TerrainRaySceneReadback& run, rocks::int32 x,
                                        rocks::int32 y) noexcept {
    return rocks::Vec3d(1.0, (x + 0.5) / run.size * 2.0 - 1.0, 1.0 - (y + 0.5) / run.size * 2.0);
}

using TerrainRaySceneCheck = void (*)(bool, const char*) noexcept;

// (a) heightmap을 기다리는 동안 지형은 광선에 없다. (b) 바뀐 것이 없는 프레임은 BLAS를 빌드하지도
// 고치지도 않는다. (c) 픽셀마다 법선이 heightmap의 그 LOD로 편 삼각형을 CPU가 추적한 값과 같다.
// (d) 히트에서 평가한 셰이딩 법선이 heightmap에서 구한 값, 그리고 GBuffer와 같다. (e) 광선은
// 래스터가 비운 구멍을 지나간다. LOD가 바뀐 첫 프레임부터 그렇다.
void CheckTerrainRayScene(const TerrainRaySceneReadback& run, TerrainRaySceneCheck check) noexcept;

} // namespace sandbox
