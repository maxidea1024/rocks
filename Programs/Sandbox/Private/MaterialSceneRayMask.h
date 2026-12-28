#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Matrix4.h>
#include <Core/Memory/Allocator.h>

// 장면 RM(광선 추적 장면의 마스크 — Docs/Design/RayScene 8.2절)이다. 구멍이 있는 마스크 사각형 둘을
// 불투명 벽 앞에 비스듬히 놓고 같은 view를 래스터와 광선(법선 시각화)으로 그린다. 두 사각형은
// 메시와 머티리얼이 같아 불투명도 테이블 하나를 함께 쓴다. 장치에 ray query가 없으면 그리지 않는다.
namespace sandbox {

enum : rocks::uint32 {
    // 자원을 준비한다.
    RayMaskSceneWarm = 0,
    // 래스터다. 마스크는 자체발광하고 벽은 검다.
    RayMaskSceneRaster = 1,
    // 광선을 쏘는 첫 프레임이다. 테이블을 그 프레임에 다 구한다.
    RayMaskSceneRays = 2,
    // 불투명도 테이블을 껐다.
    RayMaskSceneSolid = 3,
    // 다시 켰지만 프레임의 몫이 작아 아직 다 구하지 못했다.
    RayMaskScenePartial = 4,
    RayMaskSceneFinished = 5,
    RayMaskSceneFrames = 6
};

// 벽 다음이 사각형 둘이다.
inline constexpr rocks::uint32 RayMaskSceneObjects = 3;
inline constexpr rocks::uint32 RayMaskSceneWall = 0;

rocks::Mat4d RayMaskSceneTransform(rocks::uint32 object) noexcept;

struct RayMaskSceneReadback {
    struct Frame {
        explicit Frame(rocks::Allocator& allocator) noexcept : color(allocator) {
        }

        // 후처리 앞의 장면 색(RGBA16Float)이다.
        rocks::Array<rocks::uint8> color;
        // RaySceneStats의 값이다.
        rocks::uint32 tables = 0;
        rocks::uint32 waiting = 0;
    };

    explicit RayMaskSceneReadback(rocks::Allocator& allocator) noexcept : frames(allocator) {
    }

    bool traces = false;
    bool present = false;
    // 정사각형 화면의 한 변이다(화각 90도, +X를 본다).
    rocks::int32 size = 0;
    rocks::Array<Frame> frames;
};

using RayMaskSceneCheck = void (*)(bool, const char*) noexcept;

// (a) 광선은 래스터가 그린 마스크를 보고 래스터가 비운 구멍으로 벽을 본다. (b) 테이블을 껐거나 다
// 구하지 않은 프레임은 구멍 없는 면이다. (c) 사각형 둘이 테이블 하나를 쓴다.
void CheckRayMaskScene(const RayMaskSceneReadback& run, RayMaskSceneCheck check) noexcept;

} // namespace sandbox
