#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>

// 장면 VM(편집 보기 모드 — Docs/Design/Renderer 42.5a절 RN6a)이다. 장면 Y의 directional 광원과
// 높이·볼륨 안개 아래 M_LitConstant 상자 하나를 view 셋으로 그린다: Lit(Forward+), Unlit(Forward+),
// Unlit(Deferred). 표시 텍스처는 RGBA8 sRGB다.
namespace sandbox {

// view 순서다.
inline constexpr rocks::uint32 ViewModeSceneLitForward = 0;
inline constexpr rocks::uint32 ViewModeSceneUnlitForward = 1;
inline constexpr rocks::uint32 ViewModeSceneUnlitDeferred = 2;
inline constexpr rocks::uint32 ViewModeSceneViewCount = 3;
// 상자 앞면 가운데에서 대조하는 정사각형의 반 변(픽셀)이다.
inline constexpr rocks::int32 ViewModeSceneProbeHalf = 16;

// run readback이다(view마다 빈틈 없는 RGBA8 sRGB 행). unlitLinear는 Unlit 보기 모드의 기대 선형 색
// (확산 + 0.45·F0 + 발광 — M_LitConstant 원본 값에서 계산)이다.
struct ViewModeSceneReadback {
    explicit ViewModeSceneReadback(rocks::Allocator& allocator) noexcept
        : images{rocks::Array<rocks::uint8>(allocator), rocks::Array<rocks::uint8>(allocator),
                 rocks::Array<rocks::uint8>(allocator)} {
    }

    bool present = false;
    rocks::IntVec2 size;
    double unlitLinear[3] = {};
    rocks::Array<rocks::uint8> images[ViewModeSceneViewCount];
};

using ViewModeSceneCheck = void (*)(bool, const char*) noexcept;

// (a) Unlit view 둘의 상자 앞면 가운데 정사각형이 모두 round(255·(기대 선형 색)^(1/2.2)) ±1이다
// (gamma만 tone map — UE bGammaOnly). (b) Lit view의 같은 픽셀은 그 값과 다르다(조명이 들어감).
void CheckViewModeScene(const ViewModeSceneReadback& run, ViewModeSceneCheck check) noexcept;

} // namespace sandbox
